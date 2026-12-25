/*
 * pod-mq-module.c - Abstract base class for message queue modules
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include "pod-mq-module.h"
#include "pod-enums.h"
#include "pod-error.h"

#include "core/pod-params.h"
#include "core/pod-source.h"
#include "core/pod-util.h"

/**
 * SECTION:pod-mq-module
 * @title: PodMqModule
 * @short_description: Abstract base class for message queue modules
 *
 * #PodMqModule provides the common plumbing for message-queue-backed
 * modules. It implements #PodEventSource (emitting "on_message" when a
 * message arrives on a subscribed topic) and #PodEventHandler (handling
 * "publish" events by forwarding them to the broker).
 *
 * Concrete subclasses override the @create_broker virtual method to
 * supply the protocol-specific #PodMessageBroker implementation.
 */

/* --- Forward declarations for interface init --- */

static void pod_mq_module_event_source_init  (PodEventSourceInterface  *iface);
static void pod_mq_module_event_handler_init (PodEventHandlerInterface *iface);

/* --- Private data --- */

typedef struct _PodMqModulePrivate PodMqModulePrivate;

struct _PodMqModulePrivate
{
    PodMessageBroker *broker;
    gchar            *topics;            /* comma separated, or NULL */
    GMainContext     *context;           /* the broker's, and ours */
    GMutex            context_lock;      /* a publish may come from another
                                          * thread while a stop clears it */
    gulong            message_handler_id;
    gulong            connection_handler_id;
    gboolean          started;
    GSource          *retry_source;
    guint             retry_seconds;
    gboolean          connecting;
    GQueue            waiting;           /* MqPublish, for the connection */
    gsize             waiting_bytes;
};

/* A message that is to go out as soon as there is a connection. */
typedef struct
{
    gchar *topic;
    gchar *payload;
    GTask *task;       /* NULL when nobody is waiting to hear */
} MqPublish;

/* How much may wait for a connection. */
#define MQ_MAX_WAITING       1000
#define MQ_MAX_WAITING_BYTES (16 * 1024 * 1024)

/* How long a caller on another thread waits for the broker's. */
#define MQ_FOREIGN_WAIT_SECONDS 30

/* How long to wait before connecting again: the first time, and at most. */
#define MQ_RETRY_FIRST_SECONDS 5
#define MQ_RETRY_MAX_SECONDS   300

enum
{
    PROP_0,
    PROP_TOPICS,
    N_PROPERTIES
};

static GParamSpec *mq_properties[N_PROPERTIES] = { NULL, };

G_DEFINE_ABSTRACT_TYPE_WITH_CODE(PodMqModule, pod_mq_module, POD_TYPE_MODULE,
    G_ADD_PRIVATE(PodMqModule)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,  pod_mq_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_mq_module_event_handler_init))

/* --- Supported event names --- */

static const gchar *source_events[] = { "on_message", NULL };
static const gchar *handler_events[] = { "publish", NULL };

/* --- Broker signal handler --- */

static void
on_broker_message_received(PodMessageBroker *broker,
                           const gchar      *topic,
                           const gchar      *payload,
                           gpointer          user_data)
{
    PodMqModule *self = POD_MQ_MODULE(user_data);
    GVariantBuilder builder;
    GVariant *event_data;

    (void)broker;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "topic",
                          pod_variant_new_string_lossy(topic));
    g_variant_builder_add(&builder, "{sv}", "payload",
                          pod_variant_new_string_lossy(payload != NULL ? payload : ""));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

    g_signal_emit_by_name(self, "event-fired", "on_message", event_data);
    g_variant_unref(event_data);
}

/* --- Connecting and subscribing --- */

/* The broker's context is set and cleared on its own thread, which reads it
 * as it is. Any other goes through these. */
static void
mq_set_context(PodMqModule  *self,
               GMainContext *context)
{
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);
    GMainContext       *old;

    if (context != NULL)
        g_main_context_ref(context);

    g_mutex_lock(&priv->context_lock);
    old = priv->context;
    priv->context = context;
    g_mutex_unlock(&priv->context_lock);

    if (old != NULL)
        g_main_context_unref(old);
}

/* Returns: (transfer full): the broker's context, or the default one */
static GMainContext *
mq_ref_context(PodMqModule *self)
{
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);
    GMainContext       *context;

    g_mutex_lock(&priv->context_lock);
    context = g_main_context_ref(priv->context != NULL
                                 ? priv->context : g_main_context_default());
    g_mutex_unlock(&priv->context_lock);
    return context;
}

/* Subscribes to every topic asked for. */
static void
mq_subscribe_topics(PodMqModule *self)
{
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);
    g_auto(GStrv)       topics = NULL;
    guint               i;

    if (priv->topics == NULL)
        return;

    topics = g_strsplit(priv->topics, ",", -1);
    for (i = 0; topics[i] != NULL; i++)
    {
        g_autoptr(GError) error = NULL;

        g_strstrip(topics[i]);
        if (topics[i][0] == '\0')
            continue;

        if (!pod_message_broker_subscribe(priv->broker, topics[i], &error))
            g_warning("%s: cannot subscribe to '%s': %s",
                      pod_module_get_name(POD_MODULE(self)), topics[i],
                      error != NULL ? error->message : "unknown error");
    }
}

static gboolean
mq_has_topics(PodMqModule *self)
{
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);

    return priv->topics != NULL && priv->topics[0] != '\0';
}

static void
mq_publish_free(MqPublish *publish)
{
    g_free(publish->topic);
    g_free(publish->payload);
    g_clear_object(&publish->task);
    g_free(publish);
}

/* What a handler answers with for a message that was published. */
static GVariant *
mq_publish_result(const gchar *topic,
                  gboolean     queued,
                  const gchar *problem)
{
    GVariantBuilder builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "success",
                          g_variant_new_boolean(problem == NULL));
    g_variant_builder_add(&builder, "{sv}", "topic",
                          pod_variant_new_string_lossy(topic));
    if (queued)
        g_variant_builder_add(&builder, "{sv}", "queued",
                              g_variant_new_boolean(TRUE));
    if (problem != NULL)
        g_variant_builder_add(&builder, "{sv}", "error",
                              pod_variant_new_string_lossy(problem));
    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * mq_waiting_settle:
 * @why: (nullable): why there is no connection after all
 *
 * Publishes everything that was waiting for a connection or, with @why,
 * gives it up and says so.
 */
static void
mq_waiting_settle(PodMqModule  *self,
                  const GError *why)
{
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);
    GQueue              waiting = priv->waiting;
    MqPublish          *publish;

    /* Taken as a whole: publishing may lose the connection again. */
    g_queue_init(&priv->waiting);
    priv->waiting_bytes = 0;

    while ((publish = g_queue_pop_head(&waiting)) != NULL)
    {
        GCancellable *cancellable = publish->task != NULL
            ? g_task_get_cancellable(publish->task) : NULL;
        GError       *error = NULL;

        if (why != NULL)
            error = g_error_copy(why);
        else if (!g_cancellable_set_error_if_cancelled(cancellable, &error))
            pod_message_broker_publish(priv->broker, publish->topic,
                                       publish->payload, &error);

        if (publish->task == NULL)
        {
            if (error != NULL)
                g_warning("PodMqModule: publish to '%s': %s",
                          publish->topic, error->message);
            g_clear_error(&error);
        }
        else if (error != NULL)
            g_task_return_error(publish->task, error);
        else
            g_task_return_pointer(publish->task,
                                  mq_publish_result(publish->topic, FALSE,
                                                    NULL),
                                  (GDestroyNotify)g_variant_unref);
        mq_publish_free(publish);
    }
}

static void mq_schedule_retry(PodMqModule *self);

static void
on_broker_connected(GObject      *source,
                    GAsyncResult *result,
                    gpointer      user_data)
{
    g_autoptr(PodMqModule)  self = POD_MQ_MODULE(user_data);
    PodMqModulePrivate     *priv = pod_mq_module_get_instance_private(self);
    g_autoptr(GError)       error = NULL;
    gboolean                ok;

    ok = pod_message_broker_connect_finish(POD_MESSAGE_BROKER(source),
                                           result, &error);

    /* Called off, by a stop: another attempt may be under way already. */
    if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED) ||
        priv->broker != POD_MESSAGE_BROKER(source))
        return;

    priv->connecting = FALSE;

    if (!ok || !pod_message_broker_is_connected(priv->broker))
    {
        if (error == NULL)
            error = g_error_new_literal(POD_ERROR, POD_ERROR_MQ_CONNECTION,
                                        "the connection was lost at once");
        if (priv->started && mq_has_topics(self))
        {
            g_warning("%s: cannot connect: %s; trying again later",
                      pod_module_get_name(POD_MODULE(self)), error->message);
            mq_schedule_retry(self);
        }
        mq_waiting_settle(self, error);
        return;
    }

    if (priv->retry_seconds != 0)
        g_message("%s: connected again",
                  pod_module_get_name(POD_MODULE(self)));
    priv->retry_seconds = 0;
    pod_source_clear(&priv->retry_source);

    if (priv->started)
        mq_subscribe_topics(self);
    mq_waiting_settle(self, NULL);
}

/*
 * mq_connect:
 *
 * Starts connecting a module that has a server to connect to. That is left
 * until there is something to do: every module type is activated once as
 * itself, whether or not a pod is made of it, and a server allows one
 * connection to each client id.
 *
 * Runs on the module's context, and so does everything that comes of it.
 * Nothing waits here: the engine's loop, which this is, may be the only
 * one of a whole daemon.
 */
static gboolean
mq_connect(PodMqModule  *self,
           GError      **error)
{
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);
    PodMqModuleClass   *klass = POD_MQ_MODULE_GET_CLASS(self);
    const gchar        *uri = NULL;

    if (priv->connecting)
        return TRUE;

    if (klass->get_broker_uri != NULL)
        uri = klass->get_broker_uri(self);

    if (uri == NULL || uri[0] == '\0')
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                            "no connected broker");
        return FALSE;
    }

    priv->connecting = TRUE;
    g_main_context_push_thread_default(priv->context);
    pod_message_broker_connect_async(priv->broker, uri, on_broker_connected,
                                     g_object_ref(self));
    g_main_context_pop_thread_default(priv->context);
    return TRUE;
}

/* Lets go of an attempt to connect and of everything waiting for it. */
static void
mq_call_off(PodMqModule *self)
{
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);
    g_autoptr(GError)   why = NULL;

    if (priv->connecting)
    {
        priv->connecting = FALSE;
        pod_message_broker_disconnect(priv->broker);
    }

    why = g_error_new_literal(POD_ERROR, POD_ERROR_MQ_CONNECTION,
                              "the module stopped before it was connected");
    mq_waiting_settle(self, why);
}

static gboolean
mq_retry_cb(gpointer user_data)
{
    PodMqModule        *self = POD_MQ_MODULE(user_data);
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);
    g_autoptr(GError)   error = NULL;

    pod_source_clear(&priv->retry_source);

    if (!pod_message_broker_is_connected(priv->broker) &&
        !mq_connect(self, &error))
        g_warning("%s: cannot connect: %s",
                  pod_module_get_name(POD_MODULE(self)), error->message);

    return G_SOURCE_REMOVE;
}

static void
mq_schedule_retry(PodMqModule *self)
{
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);

    if (!priv->started || priv->retry_source != NULL)
        return;

    /* A server that is gone for the day is asked less and less often. */
    priv->retry_seconds = priv->retry_seconds == 0
        ? MQ_RETRY_FIRST_SECONDS
        : MIN(priv->retry_seconds * 2, MQ_RETRY_MAX_SECONDS);
    priv->retry_source = pod_timeout_source_attach_seconds(
        priv->context, priv->retry_seconds, mq_retry_cb, self);
}

static void
on_broker_connection_changed(PodMessageBroker *broker,
                             gboolean          connected,
                             gpointer          user_data)
{
    PodMqModule      *self = POD_MQ_MODULE(user_data);
    PodMqModuleClass *klass = POD_MQ_MODULE_GET_CLASS(self);

    (void)broker;

    /* With nothing to listen to, the next publish connects again. */
    if (!connected && klass->get_broker_uri != NULL && mq_has_topics(self))
        mq_schedule_retry(self);
}

/* --- PodEventSource interface --- */

static gboolean
pod_mq_module_source_start(PodEventSource  *source,
                           GMainContext    *context,
                           GError         **error)
{
    PodMqModule        *self = POD_MQ_MODULE(source);
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);
    g_autoptr(GError)   local_error = NULL;

    if (priv->started)
        return TRUE;

    if (priv->broker == NULL)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                            "the module is not active");
        return FALSE;
    }

    mq_set_context(self, context != NULL ? context
                                         : g_main_context_default());

    if (!mq_has_topics(self))
    {
        /* A pod that only publishes needs nothing more. */
        priv->started = TRUE;
        g_message("%s: no topics are configured, so on_message will not "
                  "fire", pod_module_get_name(POD_MODULE(self)));
        return TRUE;
    }

    if (pod_message_broker_is_connected(priv->broker))
    {
        priv->started = TRUE;
        g_main_context_push_thread_default(priv->context);
        mq_subscribe_topics(self);
        g_main_context_pop_thread_default(priv->context);
        return TRUE;
    }

    /* Not having a server to connect to is not something to try again. */
    priv->started = TRUE;
    if (!mq_connect(self, &local_error))
        g_warning("%s: cannot connect: %s",
                  pod_module_get_name(POD_MODULE(self)),
                  local_error->message);

    return TRUE;
}

static void
pod_mq_module_source_stop(PodEventSource *source)
{
    PodMqModule        *self = POD_MQ_MODULE(source);
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);

    if (priv->broker != NULL)
        mq_call_off(self);

    if (!priv->started)
        return;

    priv->started = FALSE;
    priv->retry_seconds = 0;
    pod_source_clear(&priv->retry_source);

    if (priv->broker != NULL && priv->topics != NULL &&
        pod_message_broker_is_connected(priv->broker))
    {
        g_auto(GStrv) topics = g_strsplit(priv->topics, ",", -1);
        guint         i;

        for (i = 0; topics[i] != NULL; i++)
        {
            g_strstrip(topics[i]);
            if (topics[i][0] != '\0')
                pod_message_broker_unsubscribe(priv->broker, topics[i],
                                               NULL);
        }
    }
}

static PodEventKind
pod_mq_module_source_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_MESSAGE;
}

static const gchar *const *
pod_mq_module_source_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

static void
pod_mq_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_mq_module_source_start;
    iface->stop                 = pod_mq_module_source_stop;
    iface->get_event_kind       = pod_mq_module_source_get_event_kind;
    iface->get_supported_events = pod_mq_module_source_get_supported_events;
}

/* --- PodEventHandler interface --- */

/*
 * mq_publish:
 * @task: (nullable): told what became of the message
 * @queued: (out): whether the message waits for a connection
 *
 * Publishes, connecting first when that has to be. Runs on the module's
 * context. When it returns %FALSE, or %TRUE with @queued unset, @task is
 * still the caller's to answer.
 */
static gboolean
mq_publish(PodMqModule  *self,
           const gchar  *topic,
           const gchar  *payload,
           GTask        *task,
           gboolean     *queued,
           GError      **error)
{
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);
    MqPublish          *publish;
    gsize               size = strlen(topic) + strlen(payload);

    *queued = FALSE;

    if (priv->broker == NULL)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                            "no broker: the module is not active");
        return FALSE;
    }

    if (pod_message_broker_is_connected(priv->broker))
        return pod_message_broker_publish(priv->broker, topic, payload,
                                          error);

    if (g_queue_get_length(&priv->waiting) >= MQ_MAX_WAITING ||
        (priv->waiting_bytes > 0 &&
         priv->waiting_bytes + size > MQ_MAX_WAITING_BYTES))
    {
        g_set_error(error, POD_ERROR, POD_ERROR_MQ_PUBLISH,
                    "not connected, and %u messages are waiting already",
                    g_queue_get_length(&priv->waiting));
        return FALSE;
    }

    if (!mq_connect(self, error))
        return FALSE;

    publish = g_new0(MqPublish, 1);
    publish->topic   = g_strdup(topic);
    publish->payload = g_strdup(payload);
    publish->task    = task != NULL ? g_object_ref(task) : NULL;
    g_queue_push_tail(&priv->waiting, publish);
    priv->waiting_bytes += size;
    *queued = TRUE;
    return TRUE;
}

/*
 * mq_publish_params:
 *
 * The arguments of a publish. Reading them needs no connection, and doing
 * it first is what lets the two marshallings -- the DSL's tuple and a
 * dictionary -- be compared without one.
 */
static gboolean
mq_publish_params(PodEventHandler  *handler,
                  GVariant         *params,
                  const gchar     **topic,
                  const gchar     **payload)
{
    *topic   = pod_params_lookup_string(handler, "publish", params, "topic");
    *payload = pod_params_lookup_string(handler, "publish", params,
                                        "payload");
    if (*payload == NULL)
        *payload = "";
    return *topic != NULL;
}

/* Runs on the module's context, with a task that carries the message. */
static gboolean
mq_publish_task_cb(gpointer user_data)
{
    GTask       *task = user_data;
    PodMqModule *self = POD_MQ_MODULE(g_task_get_source_object(task));
    MqPublish   *publish = g_task_get_task_data(task);
    GError      *error = NULL;
    gboolean     queued = FALSE;

    if (!mq_publish(self, publish->topic, publish->payload, task, &queued,
                    &error))
        g_task_return_error(task, error);
    else if (!queued)
        g_task_return_pointer(task,
                              mq_publish_result(publish->topic, FALSE, NULL),
                              (GDestroyNotify)g_variant_unref);
    return G_SOURCE_REMOVE;
}

/*
 * pod_mq_module_handler_handle_event_async:
 *
 * The engine calls a handler that has no path of its own like this one on
 * a worker thread. A broker belongs to one context, and connecting on a
 * worker put its sources on another: messages were handled there, and
 * stopping the engine waited for a thread that was waiting for it.
 */
static void
pod_mq_module_handler_handle_event_async(PodEventHandler     *handler,
                                         const gchar         *event_name,
                                         GVariant            *event_data,
                                         GVariant            *params,
                                         GCancellable        *cancellable,
                                         GAsyncReadyCallback  callback,
                                         gpointer             user_data)
{
    PodMqModule        *self = POD_MQ_MODULE(handler);
    g_autoptr(GMainContext) context = NULL;
    g_autoptr(GTask)    task = NULL;
    const gchar        *topic = NULL;
    const gchar        *payload = NULL;
    MqPublish          *publish;

    (void)event_data;

    task = g_task_new(self, cancellable, callback, user_data);
    g_task_set_source_tag(task, pod_mq_module_handler_handle_event_async);

    /* A message that went out went out, whatever was cancelled since. */
    g_task_set_check_cancellable(task, FALSE);

    if (g_strcmp0(event_name, "publish") != 0)
    {
        g_task_return_new_error(task, POD_ERROR,
                                POD_ERROR_HANDLER_ASYNC_FAILED,
                                "no handler '%s'", event_name);
        return;
    }

    if (!mq_publish_params(handler, params, &topic, &payload))
    {
        g_task_return_new_error(task, POD_ERROR,
                                POD_ERROR_HANDLER_ASYNC_FAILED,
                                "publish: missing 'topic' parameter");
        return;
    }

    publish = g_new0(MqPublish, 1);
    publish->topic   = g_strdup(topic);
    publish->payload = g_strdup(payload);
    g_task_set_task_data(task, publish, (GDestroyNotify)mq_publish_free);

    /* At once when this is that context's thread, which it nearly always
     * is, and over there otherwise. */
    context = mq_ref_context(self);
    g_main_context_invoke_full(context, G_PRIORITY_DEFAULT,
                               mq_publish_task_cb, g_object_ref(task),
                               g_object_unref);
}

/* --- Calling from a thread that is not the broker's --- */

typedef struct
{
    gint      ref_count;
    gboolean  done;
    GVariant *result;
    GError   *error;
} MqForeignCall;

static void
mq_foreign_call_unref(MqForeignCall *call)
{
    if (!g_atomic_int_dec_and_test(&call->ref_count))
        return;
    g_clear_pointer(&call->result, g_variant_unref);
    g_clear_error(&call->error);
    g_free(call);
}

static void
on_foreign_call_done(GObject      *source,
                     GAsyncResult *result,
                     gpointer      user_data)
{
    MqForeignCall *call = user_data;

    pod_event_handler_handle_event_finish(POD_EVENT_HANDLER(source), result,
                                          &call->result, &call->error);
    call->done = TRUE;
    mq_foreign_call_unref(call);
}

static gboolean
on_foreign_call_timeout(gpointer user_data)
{
    *(gboolean *)user_data = TRUE;
    return G_SOURCE_REMOVE;
}

/*
 * mq_publish_foreign:
 *
 * Publishes from a thread that may wait, while another runs the broker's
 * context.
 */
static gboolean
mq_publish_foreign(PodEventHandler  *handler,
                   GVariant         *params,
                   GVariant        **result,
                   GError          **error)
{
    g_autoptr(GMainContext) context = g_main_context_new();
    MqForeignCall          *call = g_new0(MqForeignCall, 1);
    GSource                *timeout;
    gboolean                timed_out = FALSE;
    gboolean                ok;

    call->ref_count = 2;
    timeout = pod_timeout_source_attach_seconds(
        context, MQ_FOREIGN_WAIT_SECONDS, on_foreign_call_timeout,
        &timed_out);

    g_main_context_push_thread_default(context);
    pod_mq_module_handler_handle_event_async(handler, "publish", NULL, params,
                                             NULL, on_foreign_call_done,
                                             call);
    while (!call->done && !timed_out)
        g_main_context_iteration(context, TRUE);
    g_main_context_pop_thread_default(context);
    pod_source_clear(&timeout);

    ok = call->done && call->error == NULL;
    if (ok && result != NULL)
        *result = g_steal_pointer(&call->result);
    if (call->error != NULL)
        g_propagate_error(error, g_steal_pointer(&call->error));
    else if (!ok)
        g_set_error_literal(error, POD_ERROR, POD_ERROR_MQ_PUBLISH,
                            "the engine's loop is not running");
    mq_foreign_call_unref(call);
    return ok;
}

/*
 * pod_mq_module_handler_handle_event:
 *
 * The way in that cannot wait on the module's own thread: with no
 * connection yet, the message is kept until there is one, and the answer
 * says that it is only queued.
 */
static gboolean
pod_mq_module_handler_handle_event(PodEventHandler  *handler,
                                   const gchar      *event_name,
                                   GVariant         *event_data,
                                   GVariant         *params,
                                   GVariant        **result)
{
    PodMqModule            *self = POD_MQ_MODULE(handler);
    g_autoptr(GMainContext) context = NULL;
    g_autoptr(GError)       error = NULL;
    const gchar            *topic = NULL;
    const gchar            *payload = NULL;
    gboolean                queued = FALSE;
    gboolean                ok;

    (void)event_data;

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "publish") != 0)
        return FALSE;

    if (!mq_publish_params(handler, params, &topic, &payload))
    {
        g_warning("PodMqModule: publish event missing 'topic' parameter");
        return FALSE;
    }

    context = mq_ref_context(self);
    if (g_main_context_acquire(context))
    {
        ok = mq_publish(self, topic, payload, NULL, &queued, &error);
        g_main_context_release(context);
    }
    else
        ok = mq_publish_foreign(handler, params, result, &error);

    /* A publish that goes nowhere and says nothing is indistinguishable
     * from one that worked, from anywhere but the broker. */
    if (!ok)
        g_warning("PodMqModule: publish to '%s': %s", topic,
                  error->message);

    if (result != NULL && *result == NULL)
        *result = mq_publish_result(topic, queued,
                                    ok ? NULL : error->message);

    return ok;
}

static const gchar *const *
pod_mq_module_handler_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

static const PodHandlerParamInfo *
pod_mq_module_get_handler_params(PodEventHandler *self,
                                 const gchar     *handler_name,
                                 guint           *n_params)
{
	static const PodHandlerParamInfo publish_params[] = {
		{ "topic",   "string", "Topic or routing key to publish to", TRUE  },
		{ "payload", "string", "Message payload string",             FALSE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "publish") == 0)
	{
		*n_params = G_N_ELEMENTS(publish_params);
		return publish_params;
	}

	*n_params = 0;
	return NULL;
}

static void
pod_mq_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_mq_module_handler_handle_event;
    iface->handle_event_async     = pod_mq_module_handler_handle_event_async;
    iface->get_supported_handlers = pod_mq_module_handler_get_supported_handlers;
    iface->get_handler_params     = pod_mq_module_get_handler_params;
}

/* --- PodModule virtual method overrides --- */

static gboolean
pod_mq_module_activate(PodModule *module)
{
    PodMqModule        *self  = POD_MQ_MODULE(module);
    PodMqModulePrivate *priv  = pod_mq_module_get_instance_private(self);
    PodMqModuleClass   *klass = POD_MQ_MODULE_GET_CLASS(self);
    g_autoptr(GMainContext) context = NULL;

    if (klass->create_broker == NULL)
    {
        g_warning("PodMqModule: subclass does not implement create_broker");
        return FALSE;
    }

    priv->broker = klass->create_broker(self);
    if (priv->broker == NULL)
    {
        g_warning("PodMqModule: create_broker returned NULL");
        return FALSE;
    }

    /* Connect to broker message-received signal */
    priv->message_handler_id =
        g_signal_connect(priv->broker, "message-received",
                         G_CALLBACK(on_broker_message_received), self);

    priv->connection_handler_id =
        g_signal_connect(priv->broker, "connection-changed",
                         G_CALLBACK(on_broker_connection_changed), self);

    /* What is only published through is never started, so this is all it
     * is told of its context. The engine pushes its own. */
    context = g_main_context_ref_thread_default();
    mq_set_context(self, context);

    /* The connection itself waits: see mq_connect(). */
    return TRUE;
}

static void
pod_mq_module_deactivate(PodModule *module)
{
    PodMqModule        *self = POD_MQ_MODULE(module);
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);

    pod_mq_module_source_stop(POD_EVENT_SOURCE(self));

    if (priv->broker != NULL)
    {
        g_clear_signal_handler(&priv->message_handler_id, priv->broker);
        g_clear_signal_handler(&priv->connection_handler_id, priv->broker);
        pod_message_broker_disconnect(priv->broker);
        g_clear_object(&priv->broker);
    }

    mq_set_context(self, NULL);
}

static const gchar *
pod_mq_module_get_name(PodModule *module)
{
    (void)module;
    return "mq";
}

static const gchar *
pod_mq_module_get_description(PodModule *module)
{
    (void)module;
    return "Abstract message queue module";
}

/* --- GObject lifecycle --- */

static void
pod_mq_module_dispose(GObject *object)
{
    pod_mq_module_deactivate(POD_MODULE(object));

    G_OBJECT_CLASS(pod_mq_module_parent_class)->dispose(object);
}

static void
pod_mq_module_finalize(GObject *object)
{
    PodMqModule        *self = POD_MQ_MODULE(object);
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);

    g_free(priv->topics);
    g_mutex_clear(&priv->context_lock);

    G_OBJECT_CLASS(pod_mq_module_parent_class)->finalize(object);
}

static void
pod_mq_module_get_property(GObject    *object,
                           guint       prop_id,
                           GValue     *value,
                           GParamSpec *pspec)
{
    PodMqModulePrivate *priv =
        pod_mq_module_get_instance_private(POD_MQ_MODULE(object));

    switch (prop_id)
    {
    case PROP_TOPICS:
        g_value_set_string(value, priv->topics);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_mq_module_set_property(GObject      *object,
                           guint         prop_id,
                           const GValue *value,
                           GParamSpec   *pspec)
{
    PodMqModulePrivate *priv =
        pod_mq_module_get_instance_private(POD_MQ_MODULE(object));

    switch (prop_id)
    {
    case PROP_TOPICS:
        g_free(priv->topics);
        priv->topics = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

/* --- Class and instance init --- */

static void
pod_mq_module_class_init(PodMqModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->dispose  = pod_mq_module_dispose;
    object_class->finalize = pod_mq_module_finalize;
    object_class->get_property = pod_mq_module_get_property;
    object_class->set_property = pod_mq_module_set_property;

    module_class->activate        = pod_mq_module_activate;
    module_class->deactivate      = pod_mq_module_deactivate;
    module_class->get_name        = pod_mq_module_get_name;
    module_class->get_description = pod_mq_module_get_description;

    klass->create_broker  = NULL;
    klass->get_broker_uri = NULL;

    /**
     * PodMqModule:topics:
     *
     * The topics a pod of this module listens to, separated by commas.
     */
    mq_properties[PROP_TOPICS] =
        g_param_spec_string("topics", "Topics",
                            "Topics to subscribe to, separated by commas",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      mq_properties);
}

static void
pod_mq_module_init(PodMqModule *self)
{
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);

    priv->broker = NULL;
    g_queue_init(&priv->waiting);
    g_mutex_init(&priv->context_lock);
}

/* --- Public API --- */

PodMessageBroker *
pod_mq_module_get_broker(PodMqModule *self)
{
    PodMqModulePrivate *priv;

    g_return_val_if_fail(POD_IS_MQ_MODULE(self), NULL);

    priv = pod_mq_module_get_instance_private(self);
    return priv->broker;
}
