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

G_DEFINE_FINAL_TYPE(PodMqttModule, pod_mqtt_module, POD_TYPE_MQ_MODULE)

/* --- PodMqModule::create_broker --- */

static PodMessageBroker *
pod_mqtt_module_create_broker(PodMqModule *mq_module)
{
    PodMqttModule *self = POD_MQTT_MODULE(mq_module);
    PodMqttBroker *broker;

    broker = pod_mqtt_broker_new();

    if (self->client_id != NULL)
        pod_mqtt_broker_set_client_id(broker, self->client_id);

    if (self->keepalive_seconds > 0)
        pod_mqtt_broker_set_keepalive(broker, self->keepalive_seconds);

    return POD_MESSAGE_BROKER(broker);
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
        "    keepalive_seconds: 60\n";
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
        "  pod sensors = mq_mqtt->new();\n"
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
        "  - Uses Eclipse Mosquitto client library.\n"
        "  - Supports MQTT wildcard subscriptions (+ and #).\n"
        "  - broker_uri supports mqtt:// and mqtts:// schemes.\n"
        "  - Client auto-reconnects on broker disconnect.\n";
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

/* --- Class and instance init --- */

static void
pod_mqtt_module_class_init(PodMqttModuleClass *klass)
{
    GObjectClass    *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass  *module_class = POD_MODULE_CLASS(klass);
    PodMqModuleClass *mq_class   = POD_MQ_MODULE_CLASS(klass);

    object_class->finalize = pod_mqtt_module_finalize;

    module_class->configure       = pod_mqtt_module_configure;
    module_class->get_name        = pod_mqtt_module_get_name;
    module_class->get_description    = pod_mqtt_module_get_description;
    module_class->get_config_example = pod_mqtt_module_get_config_example;
    module_class->get_help           = pod_mqtt_module_get_help;

    mq_class->create_broker = pod_mqtt_module_create_broker;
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
