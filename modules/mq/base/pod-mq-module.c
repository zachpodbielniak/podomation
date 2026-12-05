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

#include "core/pod-params.h"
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
    gchar            *broker_uri;
    GMainContext     *context;
    gulong            message_handler_id;
};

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

/* --- PodEventSource interface --- */

static gboolean
pod_mq_module_source_start(PodEventSource  *source,
                           GMainContext    *context,
                           GError         **error)
{
    PodMqModule        *self = POD_MQ_MODULE(source);
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);

    (void)error;

    priv->context = context;

    return TRUE;
}

static void
pod_mq_module_source_stop(PodEventSource *source)
{
    PodMqModule        *self = POD_MQ_MODULE(source);
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);

    priv->context = NULL;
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

    if (priv->broker == NULL || !pod_message_broker_is_connected(priv->broker))
    {
        /*
         * This used to be a bare `return FALSE`. A publish that goes
         * nowhere and says nothing is indistinguishable from one that
         * worked, from anywhere but the broker.
         */
        g_warning("PodMqModule: publish to '%s' with no connected broker",
                  topic);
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
    GError             *error = NULL;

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

    /* Connect to the broker */
    if (priv->broker_uri != NULL)
    {
        if (!pod_message_broker_connect(priv->broker, priv->broker_uri, &error))
        {
            g_warning("PodMqModule: failed to connect to '%s': %s",
                      priv->broker_uri,
                      error != NULL ? error->message : "unknown error");
            g_clear_error(&error);
            return FALSE;
        }
    }

    return TRUE;
}

static void
pod_mq_module_deactivate(PodModule *module)
{
    PodMqModule        *self = POD_MQ_MODULE(module);
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);

    if (priv->broker != NULL)
    {
        if (priv->message_handler_id != 0)
        {
            g_signal_handler_disconnect(priv->broker, priv->message_handler_id);
            priv->message_handler_id = 0;
        }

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
    PodMqModule        *self = POD_MQ_MODULE(object);
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);

    if (priv->broker != NULL)
    {
        if (priv->message_handler_id != 0)
        {
            g_signal_handler_disconnect(priv->broker, priv->message_handler_id);
            priv->message_handler_id = 0;
        }
        g_clear_object(&priv->broker);
    }

    G_OBJECT_CLASS(pod_mq_module_parent_class)->dispose(object);
}

static void
pod_mq_module_finalize(GObject *object)
{
    PodMqModule        *self = POD_MQ_MODULE(object);
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);

    g_free(priv->broker_uri);

    G_OBJECT_CLASS(pod_mq_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_mq_module_class_init(PodMqModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->dispose  = pod_mq_module_dispose;
    object_class->finalize = pod_mq_module_finalize;

    module_class->activate        = pod_mq_module_activate;
    module_class->deactivate      = pod_mq_module_deactivate;
    module_class->get_name        = pod_mq_module_get_name;
    module_class->get_description = pod_mq_module_get_description;

    klass->create_broker = NULL;
}

static void
pod_mq_module_init(PodMqModule *self)
{
    PodMqModulePrivate *priv = pod_mq_module_get_instance_private(self);

    priv->broker             = NULL;
    priv->broker_uri         = NULL;
    priv->context            = NULL;
    priv->message_handler_id = 0;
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
