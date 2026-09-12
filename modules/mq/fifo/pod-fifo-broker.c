/*
 * pod-fifo-broker.c - Unix FIFO (named pipe) message broker
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Implements #PodMessageBroker using Unix named pipes (FIFOs).
 * Each "topic" maps to a FIFO file at {base_dir}/{topic}. Subscribing
 * opens the FIFO for reading with a GIOChannel watch, and publishing
 * opens the FIFO for writing and sends the payload.
 */

#include "pod-fifo-broker.h"
#include "pod-error.h"
#include "core/pod-source.h"

#include <gio/gio.h>
#include <glib/gstdio.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>

#define FIFO_READ_BUFSIZE 4096

/* --- Per-topic subscription --- */

typedef struct _FifoSubscription FifoSubscription;

struct _FifoSubscription
{
    gchar       *topic;
    gchar       *path;
    gint         fd;
    GIOChannel  *channel;
    GSource     *watch_source;
    GString     *line_buf;    /* accumulator for partial lines */
    PodFifoBroker *broker;     /* back-pointer (unowned) */
};

static void
fifo_subscription_free(FifoSubscription *sub)
{
    pod_source_clear(&sub->watch_source);

    if (sub->channel != NULL)
    {
        g_io_channel_shutdown(sub->channel, FALSE, NULL);
        g_io_channel_unref(sub->channel);
    }

    if (sub->fd >= 0)
        close(sub->fd);

    if (sub->line_buf != NULL)
        g_string_free(sub->line_buf, TRUE);

    g_free(sub->topic);
    g_free(sub->path);
    g_free(sub);
}

/* --- Private data --- */

struct _PodFifoBroker
{
    PodMessageBroker  parent_instance;

    gchar            *base_dir;
    gboolean          connected;
    gboolean          line_delimited;
    gboolean          create_on_subscribe;

    GHashTable       *subscriptions;  /* topic -> FifoSubscription* */
};

G_DEFINE_FINAL_TYPE(PodFifoBroker, pod_fifo_broker, POD_TYPE_MESSAGE_BROKER)

/* --- Build FIFO path from topic --- */

static gchar *
fifo_path_for_topic(PodFifoBroker *self, const gchar *topic)
{
    return g_build_filename(self->base_dir, topic, NULL);
}

/* --- GIOChannel watch callback --- */

static gboolean
on_fifo_readable(GIOChannel   *channel,
                 GIOCondition  condition,
                 gpointer      user_data)
{
    FifoSubscription *sub = user_data;
    PodFifoBroker    *self = sub->broker;
    gchar             buf[FIFO_READ_BUFSIZE];
    gsize             bytes_read;
    GIOStatus         status;

    (void)condition;

    status = g_io_channel_read_chars(channel, buf, sizeof(buf) - 1,
                                     &bytes_read, NULL);

    if (status == G_IO_STATUS_EOF || bytes_read == 0)
    {
        /*
         * Writer closed. Reopen the FIFO (O_RDWR keeps it alive).
         * Do NOT remove the source — just wait for next writer.
         */
        return G_SOURCE_CONTINUE;
    }

    if (status == G_IO_STATUS_ERROR)
        return G_SOURCE_CONTINUE;

    buf[bytes_read] = '\0';

    if (self->line_delimited)
    {
        /* Buffer partial lines, emit complete lines */
        g_string_append_len(sub->line_buf, buf, (gssize)bytes_read);

        for (;;)
        {
            gchar *nl = strchr(sub->line_buf->str, '\n');

            if (nl == NULL)
                break;

            *nl = '\0';

            if (sub->line_buf->str[0] != '\0')
            {
                g_signal_emit_by_name(self, "message-received",
                                      sub->topic, sub->line_buf->str);
            }

            g_string_erase(sub->line_buf, 0,
                           (gssize)(nl - sub->line_buf->str + 1));
        }
    }
    else
    {
        /* Emit the entire read as a single message */
        g_signal_emit_by_name(self, "message-received",
                              sub->topic, buf);
    }

    return G_SOURCE_CONTINUE;
}

/* --- PodMessageBroker virtual methods --- */

static gboolean
pod_fifo_broker_connect_impl(PodMessageBroker  *broker,
                              const gchar       *uri,
                              GError           **error)
{
    PodFifoBroker *self = POD_FIFO_BROKER(broker);

    if (self->connected)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                    "FIFO broker: already connected");
        return FALSE;
    }

    g_free(self->base_dir);
    self->base_dir = g_strdup(uri);

    /* Create the directory if it does not exist */
    if (g_mkdir_with_parents(self->base_dir, 0755) != 0)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                    "FIFO broker: cannot create directory '%s': %s",
                    self->base_dir, g_strerror(errno));
        return FALSE;
    }

    self->connected = TRUE;
    g_signal_emit_by_name(self, "connection-changed", TRUE);

    g_debug("FIFO broker: connected to directory '%s'", self->base_dir);
    return TRUE;
}

static void
pod_fifo_broker_disconnect_impl(PodMessageBroker *broker)
{
    PodFifoBroker *self = POD_FIFO_BROKER(broker);

    if (!self->connected)
        return;

    g_hash_table_remove_all(self->subscriptions);

    self->connected = FALSE;
    g_signal_emit_by_name(self, "connection-changed", FALSE);

    g_debug("FIFO broker: disconnected");
}

static gboolean
pod_fifo_broker_is_connected_impl(PodMessageBroker *broker)
{
    return POD_FIFO_BROKER(broker)->connected;
}

static gboolean
pod_fifo_broker_publish_impl(PodMessageBroker  *broker,
                              const gchar       *topic,
                              const gchar       *payload,
                              GError           **error)
{
    PodFifoBroker *self = POD_FIFO_BROKER(broker);
    g_autofree gchar *path = NULL;
    gint fd;
    const gchar *msg;
    gsize msg_len;
    g_autofree gchar *with_newline = NULL;

    if (!self->connected)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_PUBLISH,
                    "FIFO broker: not connected");
        return FALSE;
    }

    path = fifo_path_for_topic(self, topic);

    /* Open for writing (non-blocking to avoid hanging if no reader) */
    fd = open(path, O_WRONLY | O_NONBLOCK);
    if (fd < 0)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_PUBLISH,
                    "FIFO broker: cannot open '%s' for writing: %s",
                    path, g_strerror(errno));
        return FALSE;
    }

    msg = (payload != NULL) ? payload : "";
    if (self->line_delimited)
    {
        with_newline = g_strconcat(msg, "\n", NULL);
        msg = with_newline;
    }

    msg_len = strlen(msg);

    if (write(fd, msg, msg_len) < 0)
    {
        gint saved_errno = errno;
        close(fd);
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_PUBLISH,
                    "FIFO broker: write to '%s' failed: %s",
                    path, g_strerror(saved_errno));
        return FALSE;
    }

    close(fd);
    return TRUE;
}

static gboolean
pod_fifo_broker_subscribe_impl(PodMessageBroker  *broker,
                                const gchar       *topic,
                                GError           **error)
{
    PodFifoBroker    *self = POD_FIFO_BROKER(broker);
    FifoSubscription *sub;
    g_autofree gchar *path = NULL;
    struct stat       st;
    gint              fd;
    GIOChannel       *channel;

    if (!self->connected)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                    "FIFO broker: not connected");
        return FALSE;
    }

    if (g_hash_table_contains(self->subscriptions, topic))
    {
        g_debug("FIFO broker: already subscribed to '%s'", topic);
        return TRUE;
    }

    path = fifo_path_for_topic(self, topic);

    /* Create FIFO if it does not exist */
    if (stat(path, &st) != 0)
    {
        if (!self->create_on_subscribe)
        {
            g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                        "FIFO broker: '%s' does not exist", path);
            return FALSE;
        }

        if (mkfifo(path, 0666) != 0 && errno != EEXIST)
        {
            g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                        "FIFO broker: mkfifo '%s' failed: %s",
                        path, g_strerror(errno));
            return FALSE;
        }
    }
    else if (!S_ISFIFO(st.st_mode))
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                    "FIFO broker: '%s' exists but is not a FIFO", path);
        return FALSE;
    }

    /*
     * Open with O_RDWR so the FIFO stays open even when no writer
     * is connected (avoids EOF / POLLHUP cycling).
     */
    fd = open(path, O_RDWR | O_NONBLOCK);
    if (fd < 0)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                    "FIFO broker: open '%s' failed: %s",
                    path, g_strerror(errno));
        return FALSE;
    }

    channel = g_io_channel_unix_new(fd);
    g_io_channel_set_encoding(channel, NULL, NULL);
    g_io_channel_set_flags(channel, G_IO_FLAG_NONBLOCK, NULL);

    sub = g_new0(FifoSubscription, 1);
    sub->topic    = g_strdup(topic);
    sub->path     = g_strdup(path);
    sub->fd       = fd;
    sub->channel  = channel;
    sub->broker   = self;
    sub->line_buf = g_string_new(NULL);

    /*
     * The thread-default, asked for by name, and the GSource rather than
     * its id. g_io_add_watch() attaches to the *global default* context
     * however the thread-default is set, so under an embedded engine
     * this FIFO was read by a loop nobody runs and no message ever
     * arrived -- and passing NULL here would be the same bug spelled
     * differently, since g_source_attach(src, NULL) is the global
     * default too. A broker is handed no context of its own; the
     * PodMessageBroker interface has no place for one, so this is as
     * close as it can get. The paired g_source_remove() searched the
     * global default, so unsubscribing could not have cancelled the
     * watch either.
     */
    sub->watch_source = pod_io_watch_source_attach(
        g_main_context_get_thread_default(), channel, G_IO_IN | G_IO_HUP,
        on_fifo_readable, sub);

    g_hash_table_insert(self->subscriptions, g_strdup(topic), sub);

    g_debug("FIFO broker: subscribed to '%s' (%s)", topic, path);
    return TRUE;
}

static gboolean
pod_fifo_broker_unsubscribe_impl(PodMessageBroker  *broker,
                                  const gchar       *topic,
                                  GError           **error)
{
    PodFifoBroker *self = POD_FIFO_BROKER(broker);

    (void)error;

    if (!self->connected)
        return FALSE;

    if (!g_hash_table_remove(self->subscriptions, topic))
    {
        g_debug("FIFO broker: not subscribed to '%s'", topic);
        return FALSE;
    }

    g_debug("FIFO broker: unsubscribed from '%s'", topic);
    return TRUE;
}

/* --- GObject lifecycle --- */

static void
pod_fifo_broker_dispose(GObject *object)
{
    PodFifoBroker *self = POD_FIFO_BROKER(object);

    if (self->connected)
        pod_fifo_broker_disconnect_impl(POD_MESSAGE_BROKER(self));

    G_OBJECT_CLASS(pod_fifo_broker_parent_class)->dispose(object);
}

static void
pod_fifo_broker_finalize(GObject *object)
{
    PodFifoBroker *self = POD_FIFO_BROKER(object);

    g_free(self->base_dir);
    g_hash_table_destroy(self->subscriptions);

    G_OBJECT_CLASS(pod_fifo_broker_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_fifo_broker_class_init(PodFifoBrokerClass *klass)
{
    GObjectClass          *object_class = G_OBJECT_CLASS(klass);
    PodMessageBrokerClass *broker_class = POD_MESSAGE_BROKER_CLASS(klass);

    object_class->dispose  = pod_fifo_broker_dispose;
    object_class->finalize = pod_fifo_broker_finalize;

    broker_class->connect      = pod_fifo_broker_connect_impl;
    broker_class->disconnect   = pod_fifo_broker_disconnect_impl;
    broker_class->is_connected = pod_fifo_broker_is_connected_impl;
    broker_class->publish      = pod_fifo_broker_publish_impl;
    broker_class->subscribe    = pod_fifo_broker_subscribe_impl;
    broker_class->unsubscribe  = pod_fifo_broker_unsubscribe_impl;
}

static void
pod_fifo_broker_init(PodFifoBroker *self)
{
    self->base_dir            = NULL;
    self->connected           = FALSE;
    self->line_delimited      = TRUE;
    self->create_on_subscribe = TRUE;
    self->subscriptions       = g_hash_table_new_full(
                                    g_str_hash, g_str_equal,
                                    g_free,
                                    (GDestroyNotify)fifo_subscription_free);
}

/* --- Public API --- */

PodFifoBroker *
pod_fifo_broker_new(void)
{
    return g_object_new(POD_TYPE_FIFO_BROKER, NULL);
}

void
pod_fifo_broker_set_line_delimited(PodFifoBroker *self,
                                    gboolean       line_delimited)
{
    g_return_if_fail(POD_IS_FIFO_BROKER(self));
    self->line_delimited = line_delimited;
}

void
pod_fifo_broker_set_create_on_subscribe(PodFifoBroker *self,
                                         gboolean       create)
{
    g_return_if_fail(POD_IS_FIFO_BROKER(self));
    self->create_on_subscribe = create;
}
