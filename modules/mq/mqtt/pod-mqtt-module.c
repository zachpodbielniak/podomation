/*
 * pod-mqtt-module.c - MQTT message queue module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Concrete MQ module that uses MQTT as the transport. Overrides
 * create_broker() to return a PodMqttBroker, and configure() to
 * read PodMqttConfig settings.
 */

#include <podomation.h>

#include "pod-mqtt-module.h"
#include "pod-mqtt-broker.h"

/**
 * SECTION:pod-mqtt-module
 * @title: PodMqttModule
 * @short_description: MQTT message queue module
 *
 * #PodMqttModule is the concrete MQ module backed by MQTT 3.1.1.
 * It creates a #PodMqttBroker and configures it with settings from
 * #PodMqttConfig (broker URI, client ID, keepalive interval).
 */

struct _PodMqttModule
{
    PodMqModule  parent_instance;

    gchar       *broker_uri;
    gchar       *client_id;
    guint        keepalive_seconds;
};

enum
{
    PROP_MQTT_0,
    PROP_BROKER_URI,
    PROP_CLIENT_ID,
    PROP_KEEPALIVE_SECONDS,
    N_MQTT_PROPERTIES
};

static GParamSpec *mqtt_properties[N_MQTT_PROPERTIES] = { NULL, };

/*
 * The client ids connected from this process. The module itself is one
 * client as soon as something publishes through it, and each pod another,
 * all of them configured with one id -- and a server drops the older of
 * two connections with the same.
 */
#define DEFAULT_CLIENT_ID "podomation"

G_LOCK_DEFINE_STATIC(client_ids);
static GHashTable *client_ids = NULL;

G_DEFINE_FINAL_TYPE(PodMqttModule, pod_mqtt_module, POD_TYPE_MQ_MODULE)

/* --- Client ids --- */

/* Takes @wanted, or the first of @wanted-2, @wanted-3... that is free. */
static gchar *
client_id_take(const gchar *wanted)
{
    gchar *id = g_strdup(wanted);
    guint  n;

    G_LOCK(client_ids);
    if (client_ids == NULL)
        client_ids = g_hash_table_new_full(g_str_hash, g_str_equal,
                                           g_free, NULL);

    for (n = 2; g_hash_table_contains(client_ids, id); n++)
    {
        g_free(id);
        id = g_strdup_printf("%s-%u", wanted, n);
    }

    g_hash_table_add(client_ids, g_strdup(id));
    G_UNLOCK(client_ids);

    return id;
}

static void
client_id_release(gpointer id)
{
    G_LOCK(client_ids);
    g_hash_table_remove(client_ids, id);
    if (g_hash_table_size(client_ids) == 0)
        g_clear_pointer(&client_ids, g_hash_table_unref);
    G_UNLOCK(client_ids);

    g_free(id);
}

/* --- PodMqModule::create_broker --- */

static PodMessageBroker *
pod_mqtt_module_create_broker(PodMqModule *mq_module)
{
    PodMqttModule *self = POD_MQTT_MODULE(mq_module);
    PodMqttBroker *broker;
    gchar         *id;

    broker = pod_mqtt_broker_new();

    /* The broker's own default is one id too, so a pod configured with
     * none has to take it like any other. */
    id = client_id_take(self->client_id != NULL && self->client_id[0] != '\0'
                        ? self->client_id : DEFAULT_CLIENT_ID);
    pod_mqtt_broker_set_client_id(broker, id);
    /* Free again when the broker, and its connection, are gone. */
    g_object_set_data_full(G_OBJECT(broker), "pod-client-id", id,
                           client_id_release);

    if (self->keepalive_seconds > 0)
        pod_mqtt_broker_set_keepalive(broker, self->keepalive_seconds);

    return POD_MESSAGE_BROKER(broker);
}

static const gchar *
pod_mqtt_module_get_broker_uri(PodMqModule *mq_module)
{
    return POD_MQTT_MODULE(mq_module)->broker_uri;
}

/* --- PodModule::create_instance --- */

static PodModule *
pod_mqtt_module_create_instance(PodModule   *self,
                                const gchar *constructor_name,
                                GPtrArray   *constructor_args)
{
    PodModule *instance;

    (void)constructor_name;

    /* The module's configuration first, this pod's arguments on top. */
    instance = pod_module_new_instance(self);
    pod_module_apply_constructor_arg(instance, "topics",
                                     constructor_args, 0);
    pod_module_apply_constructor_arg(instance, "broker-uri",
                                     constructor_args, 1);
    pod_module_apply_constructor_arg(instance, "client-id",
                                     constructor_args, 2);

    return instance;
}

static const PodConstructorParamInfo mqtt_constructor_params[] = {
    { "topics",     "string", "Topics to subscribe to, separated by commas",
      FALSE },
    { "broker_uri", "string", "Server to connect to", FALSE },
    { "client_id",  "string", "Client identifier", FALSE }
};

static const PodConstructorParamInfo *
pod_mqtt_module_get_constructor_params(PodModule *self,
                                       guint     *n_params)
{
    (void)self;

    *n_params = G_N_ELEMENTS(mqtt_constructor_params);
    return mqtt_constructor_params;
}

/* --- PodModule::configure --- */

static void
pod_mqtt_module_configure(PodModule *module, gpointer config)
{
    PodMqttModule *self = POD_MQTT_MODULE(module);
    PodConfig     *cfg;
    PodMqttConfig *mqtt_config;

    if (config == NULL)
        return;

    cfg         = POD_CONFIG(config);
    mqtt_config = &cfg->modules.mq_mqtt;

    g_free(self->broker_uri);
    self->broker_uri = g_strdup(mqtt_config->broker_uri);

    g_free(self->client_id);
    self->client_id = g_strdup(mqtt_config->client_id);

    self->keepalive_seconds = mqtt_config->keepalive_seconds;
}

/* --- PodModule::get_name / get_description --- */

static const gchar *
pod_mqtt_module_get_name(PodModule *module)
{
    (void)module;
    return "mq_mqtt";
}

static const gchar *
pod_mqtt_module_get_description(PodModule *module)
{
    (void)module;
    return "MQTT 3.1.1 message queue module";
}

static const gchar *
pod_mqtt_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  mq_mqtt:\n"
        "    enabled: false\n"
        "    broker_uri: \"mqtt://localhost:1883\"\n"
        "    client_id: \"podomation\"\n"
        "    keepalive_seconds: 60\n"
        "    topics: \"sensors/#\"\n";
}

static const gchar *
pod_mqtt_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  mq_mqtt:\n"
        "    enabled: false\n"
        "    broker_uri: \"mqtt://localhost:1883\"   # MQTT broker URI\n"
        "    client_id: \"podomation\"               # MQTT client identifier\n"
        "    keepalive_seconds: 60                  # Keepalive interval\n"
        "    topics: \"sensors/#, alerts/+\"         # Topics to listen to\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([topics[, broker_uri[, client_id]]])\n"
        "\n"
        "EVENTS (source, inherited from PodMqModule)\n"
        "  on_message        MQTT message received\n"
        "    Data: topic (string), payload (string)\n"
        "\n"
        "HANDLERS (inherited from PodMqModule)\n"
        "  publish           Publish an MQTT message\n"
        "    Params: topic (string, required), payload (string, required)\n"
        "\n"
        "EXAMPLES\n"
        "  # Subscribe to sensor data and log it\n"
        "  pod sensors = mq_mqtt->new(\"sensors/#\");\n"
        "  sensors->on_message => log->write_info(\"{payload}\");\n"
        "\n"
        "  # Forward MQTT messages to a database\n"
        "  sensors->on_message\n"
        "    => db_postgres->execute(\"INSERT INTO telemetry (data) VALUES ($1)\");\n"
        "\n"
        "  # Publish a notification on container events\n"
        "  pod containers = container_event->new();\n"
        "  containers->on_die\n"
        "    => mq_mqtt->publish(\"alerts/container\", \"{container_name}\");\n"
        "\n"
        "NOTES\n"
        "  - A pod with no topics only publishes: on_message never fires.\n"
        "  - Topics may hold the wildcards + and #.\n"
        "  - broker_uri is mqtt://host[:port] or tcp://host[:port]. TLS and\n"
        "    a user name are not supported, and are refused.\n"
        "  - A lost connection is tried again after 5 seconds, then at\n"
        "    longer and longer intervals up to 5 minutes.\n"
        "  - A publish with no connection is sent once there is one.\n"
        "  - A server that does not answer a ping within keepalive_seconds,\n"
        "    or takes nothing that is sent for 10 seconds, is let go of.\n"
        "  - Two pods of one client_id, or of none, connect as client_id\n"
        "    and client_id-2: a server allows one connection to each.\n"
        "  - A packet larger than 16 MB ends the connection.\n";
}

/* --- GObject lifecycle --- */

static void
pod_mqtt_module_finalize(GObject *object)
{
    PodMqttModule *self = POD_MQTT_MODULE(object);

    g_free(self->broker_uri);
    g_free(self->client_id);

    G_OBJECT_CLASS(pod_mqtt_module_parent_class)->finalize(object);
}

static void
pod_mqtt_module_get_property(GObject    *object,
                             guint       prop_id,
                             GValue     *value,
                             GParamSpec *pspec)
{
    PodMqttModule *self = POD_MQTT_MODULE(object);

    switch (prop_id)
    {
    case PROP_BROKER_URI:
        g_value_set_string(value, self->broker_uri);
        break;
    case PROP_CLIENT_ID:
        g_value_set_string(value, self->client_id);
        break;
    case PROP_KEEPALIVE_SECONDS:
        g_value_set_uint(value, self->keepalive_seconds);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_mqtt_module_set_property(GObject      *object,
                             guint         prop_id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
    PodMqttModule *self = POD_MQTT_MODULE(object);

    switch (prop_id)
    {
    case PROP_BROKER_URI:
        g_free(self->broker_uri);
        self->broker_uri = g_value_dup_string(value);
        break;
    case PROP_CLIENT_ID:
        g_free(self->client_id);
        self->client_id = g_value_dup_string(value);
        break;
    case PROP_KEEPALIVE_SECONDS:
        self->keepalive_seconds = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

/* --- Class and instance init --- */

static void
pod_mqtt_module_class_init(PodMqttModuleClass *klass)
{
    GObjectClass    *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass  *module_class = POD_MODULE_CLASS(klass);
    PodMqModuleClass *mq_class   = POD_MQ_MODULE_CLASS(klass);

    object_class->finalize     = pod_mqtt_module_finalize;
    object_class->get_property = pod_mqtt_module_get_property;
    object_class->set_property = pod_mqtt_module_set_property;

    module_class->configure       = pod_mqtt_module_configure;
    module_class->get_name        = pod_mqtt_module_get_name;
    module_class->get_description    = pod_mqtt_module_get_description;
    module_class->get_config_example = pod_mqtt_module_get_config_example;
    module_class->get_help           = pod_mqtt_module_get_help;

    module_class->create_instance    = pod_mqtt_module_create_instance;
    module_class->get_constructor_params =
        pod_mqtt_module_get_constructor_params;

    mq_class->create_broker  = pod_mqtt_module_create_broker;
    mq_class->get_broker_uri = pod_mqtt_module_get_broker_uri;

    /**
     * PodMqttModule:broker-uri:
     *
     * The server, as mqtt://host[:port].
     */
    mqtt_properties[PROP_BROKER_URI] =
        g_param_spec_string("broker-uri", "Broker URI", "Server to connect to",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    /**
     * PodMqttModule:client-id:
     *
     * The client identifier to connect with.
     */
    mqtt_properties[PROP_CLIENT_ID] =
        g_param_spec_string("client-id", "Client ID", "MQTT client identifier",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    /**
     * PodMqttModule:keepalive-seconds:
     *
     * How often to tell the server the connection is alive.
     */
    mqtt_properties[PROP_KEEPALIVE_SECONDS] =
        g_param_spec_uint("keepalive-seconds", "Keepalive",
                          "Seconds between pings",
                          0, 65535, 60,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_MQTT_PROPERTIES,
                                      mqtt_properties);
}

static void
pod_mqtt_module_init(PodMqttModule *self)
{
    self->broker_uri        = NULL;
    self->client_id         = NULL;
    self->keepalive_seconds = 60;
}

/* --- Module entry point --- */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_MQTT_MODULE;
}
