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
    GMainContext     *context;
    gulong            message_handler_id;
    gulong            connection_handler_id;
    gboolean          started;
    GSource          *retry_source;
    guint             retry_seconds;
};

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

/*
 * mq_ensure_connected:
 *
 * Connects a module that has a server to connect to and is not connected
 * to it. That is left until there is something to do: every module type
 * is activated once as itself, whether or not a pod is made of it, and a
 * server allows one connection to each client id.
 *
 * The broker's sources go to the context that is the thread's default,
 * which is the engine's while this runs.
 */
static gboolean
mq_ensure_connected(PodMqModule  *self,
                    GError      **error)
{
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);
    PodMqModuleClass   *klass = POD_MQ_MODULE_GET_CLASS(self);
    const gchar        *uri = NULL;
    GMainContext       *context;
    gboolean            ok;

    if (priv->broker == NULL)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                            "no broker: the module is not active");
        return FALSE;
    }

    if (pod_message_broker_is_connected(priv->broker))
        return TRUE;

    if (klass->get_broker_uri != NULL)
        uri = klass->get_broker_uri(self);

    if (uri == NULL || uri[0] == '\0')
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_MQ_CONNECTION,
                            "no connected broker");
        return FALSE;
    }

    context = priv->context != NULL ? priv->context
                                    : g_main_context_get_thread_default();
    g_main_context_push_thread_default(context);
    ok = pod_message_broker_connect(priv->broker, uri, error);
    if (ok && priv->started)
        mq_subscribe_topics(self);
    g_main_context_pop_thread_default(context);

    return ok;
}

static void mq_schedule_retry(PodMqModule *self);

static gboolean
mq_retry_cb(gpointer user_data)
{
    PodMqModule        *self = POD_MQ_MODULE(user_data);
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);
    g_autoptr(GError)   error = NULL;

    pod_source_clear(&priv->retry_source);

    if (mq_ensure_connected(self, &error))
    {
        priv->retry_seconds = 0;
        g_message("%s: connected again",
                  pod_module_get_name(POD_MODULE(self)));
    }
    else
    {
        g_warning("%s: cannot connect: %s",
                  pod_module_get_name(POD_MODULE(self)),
                  error != NULL ? error->message : "unknown error");
        mq_schedule_retry(self);
    }

    return G_SOURCE_REMOVE;
}

static void
mq_schedule_retry(PodMqModule *self)
{
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);

    if (!priv->started || priv->retry_source != NULL)
        return;

    /* Connecting is waited for on the engine's loop, so a server that is
     * gone for the day is asked less and less often. */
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

    if (!connected && klass->get_broker_uri != NULL)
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

    priv->context = g_main_context_ref(
        context != NULL ? context : g_main_context_default());

    if (priv->topics == NULL || priv->topics[0] == '\0')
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

    priv->started = TRUE;
    if (!mq_ensure_connected(self, &local_error))
    {
        g_warning("%s: cannot connect: %s; trying again later",
                  pod_module_get_name(POD_MODULE(self)),
                  local_error->message);
        mq_schedule_retry(self);
    }

    return TRUE;
}

static void
pod_mq_module_source_stop(PodEventSource *source)
{
    PodMqModule        *self = POD_MQ_MODULE(source);
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);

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

    g_clear_pointer(&priv->context, g_main_context_unref);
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

static gboolean
pod_mq_module_handler_handle_event(PodEventHandler  *handler,
                                   const gchar      *event_name,
                                   GVariant         *event_data,
                                   GVariant         *params,
                                   GVariant        **result)
{
    PodMqModule        *self = POD_MQ_MODULE(handler);
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);
    const gchar        *topic = NULL;
    const gchar        *payload = NULL;
    GError             *error = NULL;
    gboolean            ok;

    (void)event_data;

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "publish") != 0)
        return FALSE;

    /*
     * Arguments first, broker second. Reading them needs no connection,
     * and doing it in this order is what lets the two marshallings be
     * compared without one -- the a{sv}-only read this replaced could
     * only be reached on a connected broker, so nothing hermetic could
     * see that the DSL's tuple was being dropped.
     */
    topic   = pod_params_lookup_string(handler, event_name, params, "topic");
    payload = pod_params_lookup_string(handler, event_name, params,
                                       "payload");

    if (topic == NULL)
    {
        g_warning("PodMqModule: publish event missing 'topic' parameter");
        return FALSE;
    }

    if (!mq_ensure_connected(self, &error))
    {
        /*
         * This used to be a bare `return FALSE`. A publish that goes
         * nowhere and says nothing is indistinguishable from one that
         * worked, from anywhere but the broker.
         */
        g_warning("PodMqModule: publish to '%s': %s", topic, error->message);
        g_clear_error(&error);
        return FALSE;
    }

    ok = pod_message_broker_publish(priv->broker, topic,
                                    payload != NULL ? payload : "",
                                    &error);
    if (!ok)
    {
        g_warning("PodMqModule: publish failed: %s",
                  error != NULL ? error->message : "unknown error");
        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "topic",
                                  pod_variant_new_string_lossy(topic));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  pod_variant_new_string_lossy(
                                      error != NULL ? error->message : "unknown error"));
            *result = g_variant_builder_end(&rb);
        }
        g_clear_error(&error);
    }
    else if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "topic",
                              pod_variant_new_string_lossy(topic));
        *result = g_variant_builder_end(&rb);
    }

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

    /* The connection itself waits: see mq_ensure_connected(). */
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
