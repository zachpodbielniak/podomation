/*
 * pod-mqueue-broker.c - POSIX mqueue message broker
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Implements #PodMessageBroker using POSIX message queues (mqueue.h).
 * Each "topic" maps to a queue named "/{prefix}_{topic}"; the exact rule
 * mq_open() imposes on that name, and what is done to a prefix or topic
 * that breaks it, is in queue_name_for_topic(). On Linux,
 * mqd_t is a file descriptor, so we use g_unix_fd_add() for async
 * notification when messages arrive.
 */

#include "pod-mqueue-broker.h"
#include "pod-error.h"
#include "core/pod-source.h"

#include <gio/gio.h>
#include <glib-unix.h>
#include <mqueue.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>

#define MQ_DEFAULT_MAX_MSG_SIZE 4096
#define MQ_DEFAULT_MAX_MSGS     10

/*
 * mq_overview(7): a queue name is "a null-terminated string of up to
 * NAME_MAX (i.e., 255) characters consisting of an initial slash,
 * followed by one or more characters, none of which are slashes".
 *
 * Linux is a character looser than that sentence -- measured on 6.x,
 * mq_open() took NAME_MAX characters *after* the slash and returned
 * ENAMETOOLONG only at 256 -- so this bound is the documented one, one
 * inside what the kernel here would have allowed.
 */
#define MQ_NAME_MAX_LEN         255

/* --- Per-topic subscription --- */

typedef struct _MqueueSubscription MqueueSubscription;

struct _MqueueSubscription
{
    gchar            *topic;
    gchar            *queue_name;
    mqd_t             mqd;
    GSource          *watch_source;
    guint             max_msg_size;
    PodMqueueBroker  *broker;   /* back-pointer (unowned) */
};

static void
mqueue_subscription_free(MqueueSubscription *sub)
{
    pod_source_clear(&sub->watch_source);

    if (sub->mqd != (mqd_t)-1)
        mq_close(sub->mqd);

    g_free(sub->topic);
    g_free(sub->queue_name);
    g_free(sub);
}

/* --- Private data --- */

struct _PodMqueueBroker
{
    PodMessageBroker  parent_instance;

    gchar            *prefix;
    gboolean          connected;
    guint             max_msg_size;
    guint             max_msgs;
    gboolean          create_on_subscribe;

    GHashTable       *subscriptions;  /* topic -> MqueueSubscription* */
};

G_DEFINE_FINAL_TYPE(PodMqueueBroker, pod_mqueue_broker, POD_TYPE_MESSAGE_BROKER)

/* --- Build queue name from topic --- */

/*
 * Build the name mq_open() is handed for @topic.
 *
 * This was g_strdup_printf("%s_%s", prefix, topic), which left every
 * part of the rule above to whoever supplied the prefix -- and the
 * prefix is `queue_prefix:` from the config or, ahead of it, the
 * module's first constructor argument, which is free text.  A prefix
 * that did not itself begin with '/' produced a name mq_open() refuses
 * with EINVAL, so every publish and every subscribe failed and the
 * broker was unusable; an empty prefix is that same case.  A slash
 * anywhere but the front is refused too, and a topic is free text as
 * well, so it can carry one.
 *
 * The name is therefore built rather than formatted: exactly one leading
 * slash, every other slash folded to '_', and the result cut to the
 * bound.  Folding rather than refusing keeps the mapping total and
 * deterministic, which is what lets a publisher and a subscriber land on
 * the same queue without consulting each other.
 *
 * Returns: (transfer full): a name that satisfies mq_overview(7)
 */
static gchar *
queue_name_for_topic(PodMqueueBroker *self, const gchar *topic)
{
    const gchar *prefix;
    GString     *name;
    gsize        i;

    prefix = (self->prefix != NULL) ? self->prefix : "";

    /*
     * Leading slashes are dropped rather than folded, so a prefix that
     * was already spelled correctly -- "/podomation", the configured
     * default -- still names the queue it has always named.
     */
    while (*prefix == '/')
        prefix++;

    name = g_string_new("/");
    g_string_append(name, prefix);

    /*
     * The separator belongs between two non-empty parts only.  With no
     * prefix, "/_topic" and "/topic" are two different queues, and the
     * one nobody meant is the one carrying a separator with nothing on
     * its left.
     */
    if (name->len > 1 && topic != NULL && topic[0] != '\0')
        g_string_append_c(name, '_');

    if (topic != NULL)
        g_string_append(name, topic);

    /* only the first character may be a slash */
    for (i = 1; i < name->len; i++)
    {
        if (name->str[i] == '/')
            name->str[i] = '_';
    }

    /*
     * "followed by one or more characters" -- a bare "/" is not a queue
     * name, and it is exactly what an empty prefix and an empty topic
     * produce between them.
     */
    if (name->len == 1)
        g_string_append(name, "pod");

    if (name->len > MQ_NAME_MAX_LEN)
        g_string_truncate(name, MQ_NAME_MAX_LEN);

    return g_string_free(name, FALSE);
}

/* --- fd watch callback (Linux: mqd_t is an fd) --- */

static gboolean
on_mqueue_readable(gint          fd,
                   GIOCondition  condition,
                   gpointer      user_data)
{
    MqueueSubscription *sub = user_data;
    PodMqueueBroker    *self = sub->broker;
    gchar              *buf;
    ssize_t             n;
    unsigned int        prio;

    (void)fd;
    (void)condition;

    buf = g_malloc(sub->max_msg_size + 1);

    n = mq_receive(sub->mqd, buf, sub->max_msg_size, &prio);
    if (n < 0)
    {
        if (errno != EAGAIN)
        {
            g_warning("PodMqueueBroker: mq_receive '%s' failed: %s",
                      sub->queue_name, g_strerror(errno));
        }
        g_free(buf);
        return G_SOURCE_CONTINUE;
    }

    buf[n] = '\0';

    g_signal_emit_by_name(self, "message-received", sub->topic, buf);

    g_free(buf);
    return G_SOURCE_CONTINUE;
}

/* --- PodMessageBroker virtual methods --- */

static gboolean
pod_mqueue_broker_connect_impl(PodMessageBroker  *broker,
                                const gchar       *uri,
                                GError           **error)
{
    PodMqueueBroker *self = POD_MQUEUE_BROKER(broker);

    if (self->connected)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                    "mqueue broker: already connected");
        return FALSE;
    }

    g_free(self->prefix);
    self->prefix = g_strdup(uri);

    self->connected = TRUE;
    g_signal_emit_by_name(self, "connection-changed", TRUE);

    g_debug("mqueue broker: connected with prefix '%s'", self->prefix);
    return TRUE;
}

static void
pod_mqueue_broker_disconnect_impl(PodMessageBroker *broker)
{
    PodMqueueBroker *self = POD_MQUEUE_BROKER(broker);

    if (!self->connected)
        return;

    g_hash_table_remove_all(self->subscriptions);

    self->connected = FALSE;
    g_signal_emit_by_name(self, "connection-changed", FALSE);

    g_debug("mqueue broker: disconnected");
}

static gboolean
pod_mqueue_broker_is_connected_impl(PodMessageBroker *broker)
{
    return POD_MQUEUE_BROKER(broker)->connected;
}

static gboolean
pod_mqueue_broker_publish_impl(PodMessageBroker  *broker,
                                const gchar       *topic,
                                const gchar       *payload,
                                GError           **error)
{
    PodMqueueBroker *self = POD_MQUEUE_BROKER(broker);
    g_autofree gchar *qname = NULL;
    mqd_t             mqd;
    const gchar      *msg;
    gsize             msg_len;
    struct mq_attr    attr;

    if (!self->connected)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_PUBLISH,
                    "mqueue broker: not connected");
        return FALSE;
    }

    qname = queue_name_for_topic(self, topic);

    memset(&attr, 0, sizeof(attr));
    attr.mq_maxmsg  = (long)self->max_msgs;
    attr.mq_msgsize = (long)self->max_msg_size;

    /* Open for writing, create if needed */
    mqd = mq_open(qname, O_WRONLY | O_CREAT | O_NONBLOCK, 0666, &attr);
    if (mqd == (mqd_t)-1)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_PUBLISH,
                    "mqueue broker: mq_open '%s' failed: %s",
                    qname, g_strerror(errno));
        return FALSE;
    }

    msg = (payload != NULL) ? payload : "";
    msg_len = strlen(msg);

    if (mq_send(mqd, msg, msg_len, 0) != 0)
    {
        gint saved_errno = errno;
        mq_close(mqd);
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_PUBLISH,
                    "mqueue broker: mq_send '%s' failed: %s",
                    qname, g_strerror(saved_errno));
        return FALSE;
    }

    mq_close(mqd);
    return TRUE;
}

static gboolean
pod_mqueue_broker_subscribe_impl(PodMessageBroker  *broker,
                                  const gchar       *topic,
                                  GError           **error)
{
    PodMqueueBroker    *self = POD_MQUEUE_BROKER(broker);
    MqueueSubscription *sub;
    g_autofree gchar   *qname = NULL;
    mqd_t               mqd;
    struct mq_attr      attr;
    gint                oflags;

    if (!self->connected)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                    "mqueue broker: not connected");
        return FALSE;
    }

    if (g_hash_table_contains(self->subscriptions, topic))
    {
        g_debug("mqueue broker: already subscribed to '%s'", topic);
        return TRUE;
    }

    qname = queue_name_for_topic(self, topic);

    memset(&attr, 0, sizeof(attr));
    attr.mq_maxmsg  = (long)self->max_msgs;
    attr.mq_msgsize = (long)self->max_msg_size;

    oflags = O_RDONLY | O_NONBLOCK;
    if (self->create_on_subscribe)
        oflags |= O_CREAT;

    mqd = mq_open(qname, oflags, 0666, &attr);
    if (mqd == (mqd_t)-1)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                    "mqueue broker: mq_open '%s' failed: %s",
                    qname, g_strerror(errno));
        return FALSE;
    }

    sub = g_new0(MqueueSubscription, 1);
    sub->topic        = g_strdup(topic);
    sub->queue_name   = g_strdup(qname);
    sub->mqd          = mqd;
    sub->max_msg_size = self->max_msg_size;
    sub->broker       = self;

    /*
     * On Linux, mqd_t is a file descriptor, so it is watched for
     * readability in the GLib main loop.
     *
     * Built and attached by hand rather than with g_unix_fd_add(), which
     * attaches to the *global default* context however the thread-default
     * is set: under an embedded engine this queue was polled by a loop
     * nobody runs and no message ever arrived. The thread-default is
     * asked for by name because passing NULL is the same bug spelled
     * differently -- g_source_attach(src, NULL) is the global default
     * too. A broker is handed no context of its own; the
     * PodMessageBroker interface has no place for one, so this is as
     * close as it can get.
     *
     * The GSource is held rather than its id for the other half:
     * g_source_remove() searches the global default, so unsubscribing
     * could not have cancelled the watch.
     */
    {
        GSource *watch;
        gint     mq_fd;

        /* On Linux an mqd_t is a file descriptor. On FreeBSD it is a
         * pointer, and mq_getfd_np(3) gives the descriptor to poll. */
#if defined(__FreeBSD__)
        mq_fd = mq_getfd_np(mqd);
#else
        mq_fd = (gint)mqd;
#endif
        watch = g_unix_fd_source_new(mq_fd, G_IO_IN);
        g_source_set_callback(watch, G_SOURCE_FUNC(on_mqueue_readable),
                              sub, NULL);
        sub->watch_source = pod_source_attach(
            watch, g_main_context_get_thread_default());
    }

    g_hash_table_insert(self->subscriptions, g_strdup(topic), sub);

    g_debug("mqueue broker: subscribed to '%s' (%s)", topic, qname);
    return TRUE;
}

static gboolean
pod_mqueue_broker_unsubscribe_impl(PodMessageBroker  *broker,
                                    const gchar       *topic,
                                    GError           **error)
{
    PodMqueueBroker *self = POD_MQUEUE_BROKER(broker);

    (void)error;

    if (!self->connected)
        return FALSE;

    if (!g_hash_table_remove(self->subscriptions, topic))
    {
        g_debug("mqueue broker: not subscribed to '%s'", topic);
        return FALSE;
    }

    g_debug("mqueue broker: unsubscribed from '%s'", topic);
    return TRUE;
}

/* --- GObject lifecycle --- */

static void
pod_mqueue_broker_dispose(GObject *object)
{
    PodMqueueBroker *self = POD_MQUEUE_BROKER(object);

    if (self->connected)
        pod_mqueue_broker_disconnect_impl(POD_MESSAGE_BROKER(self));

    G_OBJECT_CLASS(pod_mqueue_broker_parent_class)->dispose(object);
}

static void
pod_mqueue_broker_finalize(GObject *object)
{
    PodMqueueBroker *self = POD_MQUEUE_BROKER(object);

    g_free(self->prefix);
    g_hash_table_destroy(self->subscriptions);

    G_OBJECT_CLASS(pod_mqueue_broker_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_mqueue_broker_class_init(PodMqueueBrokerClass *klass)
{
    GObjectClass          *object_class = G_OBJECT_CLASS(klass);
    PodMessageBrokerClass *broker_class = POD_MESSAGE_BROKER_CLASS(klass);

    object_class->dispose  = pod_mqueue_broker_dispose;
    object_class->finalize = pod_mqueue_broker_finalize;

    broker_class->connect      = pod_mqueue_broker_connect_impl;
    broker_class->disconnect   = pod_mqueue_broker_disconnect_impl;
    broker_class->is_connected = pod_mqueue_broker_is_connected_impl;
    broker_class->publish      = pod_mqueue_broker_publish_impl;
    broker_class->subscribe    = pod_mqueue_broker_subscribe_impl;
    broker_class->unsubscribe  = pod_mqueue_broker_unsubscribe_impl;
}

static void
pod_mqueue_broker_init(PodMqueueBroker *self)
{
    self->prefix              = NULL;
    self->connected           = FALSE;
    self->max_msg_size        = MQ_DEFAULT_MAX_MSG_SIZE;
    self->max_msgs            = MQ_DEFAULT_MAX_MSGS;
    self->create_on_subscribe = TRUE;
    self->subscriptions       = g_hash_table_new_full(
                                    g_str_hash, g_str_equal,
                                    g_free,
                                    (GDestroyNotify)mqueue_subscription_free);
}

/* --- Public API --- */

PodMqueueBroker *
pod_mqueue_broker_new(void)
{
    return g_object_new(POD_TYPE_MQUEUE_BROKER, NULL);
}

void
pod_mqueue_broker_set_max_msg_size(PodMqueueBroker *self,
                                    guint            size)
{
    g_return_if_fail(POD_IS_MQUEUE_BROKER(self));
    self->max_msg_size = size;
}

void
pod_mqueue_broker_set_max_msgs(PodMqueueBroker *self,
                                guint            count)
{
    g_return_if_fail(POD_IS_MQUEUE_BROKER(self));
    self->max_msgs = count;
}

void
pod_mqueue_broker_set_create_on_subscribe(PodMqueueBroker *self,
                                           gboolean         create)
{
    g_return_if_fail(POD_IS_MQUEUE_BROKER(self));
    self->create_on_subscribe = create;
}
