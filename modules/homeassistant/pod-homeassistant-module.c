/*
 * pod-homeassistant-module.c - GObject boilerplate, properties, registration
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

#include "pod-homeassistant-private.h"

/* --- Properties --- */

enum
{
    PROP_0,
    PROP_URL,
    PROP_ACCESS_TOKEN,
    PROP_AUTO_RECONNECT,
    PROP_RECONNECT_INTERVAL,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

/* --- GObject type definition --- */

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodHomeassistantModule, pod_homeassistant_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_homeassistant_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_homeassistant_module_event_handler_init))

/* --- Shared helpers --- */

guint
ha_next_msg_id(PodHomeassistantModule *self)
{
    return ++self->msg_id;
}

void
ha_ws_send_json(PodHomeassistantModule *self,
                JsonNode               *root)
{
    JsonGenerator *gen;
    gchar         *text;

    if (self->ws == NULL)
        return;

    gen = json_generator_new();
    json_generator_set_root(gen, root);
    text = json_generator_to_data(gen, NULL);
    g_object_unref(gen);

    soup_websocket_connection_send_text(self->ws, text);
    g_free(text);
}

void
ha_subscribe_event(PodHomeassistantModule *self,
                   const gchar            *event_type)
{
    JsonBuilder *b;
    JsonNode    *root;
    guint        id;

    id = ha_next_msg_id(self);

    b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "id");
    json_builder_add_int_value(b, (gint64)id);
    json_builder_set_member_name(b, "type");
    json_builder_add_string_value(b, "subscribe_events");

    if (event_type != NULL && *event_type != '\0')
    {
        json_builder_set_member_name(b, "event_type");
        json_builder_add_string_value(b, event_type);
    }

    json_builder_end_object(b);
    root = json_builder_get_root(b);

    ha_ws_send_json(self, root);

    /* Track the subscription */
    g_hash_table_insert(self->subscriptions,
                        GUINT_TO_POINTER(id),
                        g_strdup(event_type != NULL ? event_type : "*"));

    json_node_unref(root);
    g_object_unref(b);

    g_debug("homeassistant: subscribed to event '%s' (id=%u)",
            event_type != NULL ? event_type : "*", id);
}

/* --- PodModule virtual methods --- */

static const gchar *
pod_homeassistant_module_get_name(PodModule *module)
{
    (void)module;
    return "homeassistant";
}

static const gchar *
pod_homeassistant_module_get_description(PodModule *module)
{
    (void)module;
    return "Home Assistant event source and handler via WebSocket/REST API";
}

static const gchar *
pod_homeassistant_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  homeassistant:\n"
        "    enabled: true\n"
        "    url: \"ws://localhost:8123/api/websocket\"\n"
        "    access_token: \"\"     # Long-lived access token\n"
        "    auto_reconnect: true\n"
        "    reconnect_interval_s: 10\n"
        "    event_filters:        # Leave empty to subscribe to all events\n"
        "      - state_changed\n"
        "      - automation_triggered\n";
}

static const gchar *
pod_homeassistant_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  homeassistant:\n"
        "    enabled: true\n"
        "    url: \"ws://localhost:8123/api/websocket\"   # HA WebSocket URL\n"
        "    access_token: \"\"     # Long-lived access token from HA\n"
        "    auto_reconnect: true\n"
        "    reconnect_interval_s: 10\n"
        "    event_filters:        # Leave empty to subscribe to all events\n"
        "      - state_changed\n"
        "      - automation_triggered\n"
        "\n"
        "  DSL:\n"
        "    homeassistant->config(url: \"ws://localhost:8123/api/websocket\", access_token: \"your_token\");\n"
        "    homeassistant->config_from_file(\"/etc/podomation/homeassistant.yaml\");\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([url[, access_token]])\n"
        "    url (string): Home Assistant instance for THIS pod\n"
        "    access_token (string): long-lived access token\n"
        "\n"
        "  One pod per target -- each connects to its own:\n"
        "    pod house = homeassistant->new(\"https://ha.example.com\", \"tok1\");\n"
        "    pod cabin = homeassistant->new(\"https://cabin.example.com\", \"tok2\");\n"
        "\n"
        "  Every argument is optional and falls back to the module-level\n"
        "  homeassistant: config, so an existing setup that configures everything\n"
        "  in YAML and writes homeassistant->new() keeps working unchanged.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_state_changed          Entity state changed\n"
        "    Data: entity_id (string), old_state (string), new_state (string),\n"
        "          attributes (dict)\n"
        "\n"
        "  on_call_service           Service call event\n"
        "    Data: domain (string), service (string), entity_id (string)\n"
        "\n"
        "  on_automation_triggered   Automation was triggered\n"
        "    Data: entity_id (string), name (string), source (string)\n"
        "\n"
        "  on_script_started         Script execution started\n"
        "    Data: entity_id (string), name (string)\n"
        "\n"
        "  on_timer_finished         Timer completed\n"
        "    Data: entity_id (string)\n"
        "\n"
        "  on_device_tracker         Device tracker update\n"
        "    Data: entity_id (string), old_state (string), new_state (string)\n"
        "\n"
        "  on_scene_activated        Scene was activated\n"
        "    Data: entity_id (string)\n"
        "\n"
        "  on_tag_scanned            NFC/RFID tag scanned\n"
        "    Data: tag_id (string)\n"
        "\n"
        "  on_event                  Catch-all for any HA event type\n"
        "    Data: event_type (string), data (dict)\n"
        "\n"
        "  on_connected              WebSocket connection established\n"
        "    Data: event_type = \"connected\"\n"
        "\n"
        "  on_disconnected           WebSocket connection lost\n"
        "    Data: event_type = \"disconnected\"\n"
        "\n"
        "HANDLERS\n"
        "  call_service     Call a Home Assistant service\n"
        "    Params: domain (string, required), service (string, required),\n"
        "            entity_id (string, optional)\n"
        "\n"
        "  turn_on          Turn on an entity\n"
        "    Params: entity_id (string, required)\n"
        "\n"
        "  turn_off         Turn off an entity\n"
        "    Params: entity_id (string, required)\n"
        "\n"
        "  toggle           Toggle an entity\n"
        "    Params: entity_id (string, required)\n"
        "\n"
        "  set_state        Set an entity's state\n"
        "    Params: entity_id (string, required), state (string, required)\n"
        "\n"
        "  fire_event       Fire a custom event on the HA event bus\n"
        "    Params: event_type (string, required)\n"
        "\n"
        "  get_state        Get current state of an entity\n"
        "    Params: entity_id (string, required)\n"
        "\n"
        "  notify           Send a notification via HA\n"
        "    Params: message (string, required), title (string, optional),\n"
        "            target (string, optional)\n"
        "\n"
        "EXAMPLES\n"
        "  # Turn on hallway light when motion is detected\n"
        "  pod motion = homeassistant->new();\n"
        "  motion->on_state_changed\n"
        "    => homeassistant->turn_on(\"light.hallway\", \"brightness: 255\");\n"
        "\n"
        "  # Send notification on high temperature\n"
        "  pod temp = homeassistant->new();\n"
        "  temp->on_state_changed\n"
        "    => homeassistant->notify(\"High temperature alert\");\n"
        "\n"
        "  # Toggle a switch via HTTP endpoint\n"
        "  pod toggle = http_event->new(8080);\n"
        "  toggle->on_post(\"/toggle/garage\")\n"
        "    => homeassistant->toggle(\"switch.garage_door\");\n"
        "\n"
        "NOTES\n"
        "  - Connects to Home Assistant via WebSocket API.\n"
        "  - Requires a long-lived access token from HA settings.\n"
        "  - event_filters restricts which HA event types are subscribed.\n"
        "  - An empty event_filters list subscribes to all events.\n"
        "  - Auto-reconnect with configurable interval on disconnect.\n";
}

static gboolean
pod_homeassistant_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_homeassistant_module_deactivate(PodModule *module)
{
    PodHomeassistantModule *self = POD_HOMEASSISTANT_MODULE(module);

    if (self->listening)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

static void
pod_homeassistant_module_configure_impl(PodModule *module,
                                        gpointer   config)
{
    PodHomeassistantModule *self;
    PodConfig              *cfg;

    if (config == NULL)
        return;

    self = POD_HOMEASSISTANT_MODULE(module);
    cfg = POD_CONFIG(config);

    if (cfg->modules.homeassistant.url != NULL)
    {
        g_free(self->url);
        self->url = g_strdup(cfg->modules.homeassistant.url);
    }

    if (cfg->modules.homeassistant.access_token != NULL)
    {
        g_free(self->access_token);
        self->access_token = g_strdup(
            cfg->modules.homeassistant.access_token);
    }

    self->auto_reconnect = cfg->modules.homeassistant.auto_reconnect;
    self->reconnect_interval_s =
        cfg->modules.homeassistant.reconnect_interval_s;

    /* Event filters */
    if (cfg->modules.homeassistant.event_filters != NULL)
    {
        g_strfreev(self->event_filters);
        self->event_filters = g_strdupv(
            cfg->modules.homeassistant.event_filters);
    }
}

/* --- GObject lifecycle --- */

static void
pod_homeassistant_module_get_property(GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
    PodHomeassistantModule *self = POD_HOMEASSISTANT_MODULE(object);

    switch (prop_id)
    {
    case PROP_URL:
        g_value_set_string(value, self->url);
        break;
    case PROP_ACCESS_TOKEN:
        g_value_set_string(value, self->access_token);
        break;
    case PROP_AUTO_RECONNECT:
        g_value_set_boolean(value, self->auto_reconnect);
        break;
    case PROP_RECONNECT_INTERVAL:
        g_value_set_uint(value, self->reconnect_interval_s);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_homeassistant_module_set_property(GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
    PodHomeassistantModule *self = POD_HOMEASSISTANT_MODULE(object);

    switch (prop_id)
    {
    case PROP_URL:
        g_free(self->url);
        self->url = g_value_dup_string(value);
        break;
    case PROP_ACCESS_TOKEN:
        g_free(self->access_token);
        self->access_token = g_value_dup_string(value);
        break;
    case PROP_AUTO_RECONNECT:
        self->auto_reconnect = g_value_get_boolean(value);
        break;
    case PROP_RECONNECT_INTERVAL:
        self->reconnect_interval_s = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_homeassistant_module_dispose(GObject *object)
{
    PodHomeassistantModule *self = POD_HOMEASSISTANT_MODULE(object);

    pod_source_clear(&self->reconnect_source);

    if (self->ws != NULL)
    {
        if (soup_websocket_connection_get_state(self->ws) ==
            SOUP_WEBSOCKET_STATE_OPEN)
        {
            soup_websocket_connection_close(self->ws,
                SOUP_WEBSOCKET_CLOSE_GOING_AWAY, "shutdown");
        }
        g_clear_object(&self->ws);
    }

    g_clear_object(&self->session);

    if (self->subscriptions != NULL)
    {
        g_hash_table_unref(self->subscriptions);
        self->subscriptions = NULL;
    }

    if (self->entity_cache != NULL)
    {
        g_hash_table_unref(self->entity_cache);
        self->entity_cache = NULL;
    }

    G_OBJECT_CLASS(pod_homeassistant_module_parent_class)->dispose(object);
}

static void
pod_homeassistant_module_finalize(GObject *object)
{
    PodHomeassistantModule *self = POD_HOMEASSISTANT_MODULE(object);

    g_free(self->url);
    g_free(self->access_token);
    g_strfreev(self->event_filters);

    G_OBJECT_CLASS(pod_homeassistant_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

/* --- Constructor instance creation --- */

/*
 * Per-pod connection settings.
 *
 * Every parameter is optional and falls back to the module-level
 * `homeassistant:` config, so an existing configuration that sets everything in
 * YAML and writes homeassistant->new() keeps working unchanged. Naming a target
 * here is what lets one engine talk to more than one.
 */
static const PodConstructorParamInfo homeassistant_constructor_params[] = {
    {
        "url",
        "string",
        "Home Assistant URL for THIS pod. Defaults to the module-level homeassistant: config.",
        FALSE
    },
    {
        "access_token",
        "string",
        "Long-lived access token. Defaults to the module-level homeassistant: config.",
        FALSE
    }
};

static const PodConstructorParamInfo *
pod_homeassistant_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(homeassistant_constructor_params);
    return homeassistant_constructor_params;
}

/* Unset optional arguments arrive as empty strings when the engine pads
 * a kwargs call, so treat "" as absent. */
static const gchar *
ctor_arg(GPtrArray *args, guint index)
{
    const gchar *value;

    if (args == NULL || index >= args->len)
        return NULL;

    value = g_ptr_array_index(args, index);
    if (value == NULL || value[0] == '\0')
        return NULL;

    return value;
}

/*
 * Without this the base class default discarded the constructor
 * arguments, so every pod shared the single target named in the
 * module-level config -- one server for the whole runtime.
 */
static PodModule *
pod_homeassistant_module_create_instance(PodModule   *self,
                                 const gchar *constructor_name,
                                 GPtrArray   *constructor_args)
{
    PodHomeassistantModule *instance;
    const gchar *arg;

    (void)constructor_name;

    instance = pod_homeassistant_module_new();

    /* YAML config first, constructor arguments on top. */
    pod_module_inherit_config(POD_MODULE(instance), self);

    arg = ctor_arg(constructor_args, 0);
    if (arg != NULL)
        g_object_set(instance, "url", arg, NULL);
    arg = ctor_arg(constructor_args, 1);
    if (arg != NULL)
        g_object_set(instance, "access-token", arg, NULL);
    return POD_MODULE(instance);
}

static void
pod_homeassistant_module_class_init(PodHomeassistantModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_homeassistant_module_get_property;
    obj_class->set_property = pod_homeassistant_module_set_property;
    obj_class->dispose      = pod_homeassistant_module_dispose;
    obj_class->finalize     = pod_homeassistant_module_finalize;

    mod_class->get_name           = pod_homeassistant_module_get_name;
    mod_class->get_description    = pod_homeassistant_module_get_description;
    mod_class->get_config_example = pod_homeassistant_module_get_config_example;
    mod_class->get_help           = pod_homeassistant_module_get_help;
    mod_class->activate           = pod_homeassistant_module_activate;
    mod_class->deactivate      = pod_homeassistant_module_deactivate;
    mod_class->configure       = pod_homeassistant_module_configure_impl;
    mod_class->create_instance = pod_homeassistant_module_create_instance;
    mod_class->get_constructor_params =
        pod_homeassistant_module_get_constructor_params;

    props[PROP_URL] =
        g_param_spec_string("url", "URL",
                            "Home Assistant WebSocket URL",
                            "ws://localhost:8123/api/websocket",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_ACCESS_TOKEN] =
        g_param_spec_string("access-token", "Access Token",
                            "Long-lived access token",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_AUTO_RECONNECT] =
        g_param_spec_boolean("auto-reconnect", "Auto Reconnect",
                             "Reconnect on connection loss",
                             TRUE,
                             G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_RECONNECT_INTERVAL] =
        g_param_spec_uint("reconnect-interval", "Reconnect Interval",
                          "Seconds between reconnect attempts",
                          1, 3600, 10,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    g_object_class_install_properties(obj_class, N_PROPS, props);
}

static void
pod_homeassistant_module_init(PodHomeassistantModule *self)
{
    self->url                  = g_strdup("ws://localhost:8123/api/websocket");
    self->access_token         = NULL;
    self->auto_reconnect       = TRUE;
    self->reconnect_interval_s = 10;
    self->msg_id               = 0;
    self->authenticated        = FALSE;
    self->listening            = FALSE;
    self->context              = NULL;
    self->reconnect_source     = NULL;
    self->event_filters        = NULL;
    self->ws                   = NULL;
    self->session              = NULL;

    self->subscriptions = g_hash_table_new_full(
        g_direct_hash, g_direct_equal, NULL, g_free);

    self->entity_cache = g_hash_table_new_full(
        g_str_hash, g_str_equal, g_free,
        (GDestroyNotify)g_variant_unref);
}

/* --- Public API --- */

PodHomeassistantModule *
pod_homeassistant_module_new(void)
{
    return g_object_new(POD_TYPE_HOMEASSISTANT_MODULE, NULL);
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
    return POD_TYPE_HOMEASSISTANT_MODULE;
}
