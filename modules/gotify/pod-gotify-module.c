/*
 * pod-gotify-module.c - GObject boilerplate, properties, registration
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

#include "pod-gotify-private.h"

/* --- Properties --- */

enum
{
    PROP_0,
    PROP_URL,
    PROP_CLIENT_TOKEN,
    PROP_APP_TOKEN,
    PROP_AUTO_RECONNECT,
    PROP_RECONNECT_INTERVAL,
    PROP_DEFAULT_PRIORITY,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

/* --- GObject type definition --- */

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodGotifyModule, pod_gotify_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_gotify_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_gotify_module_event_handler_init))

/* --- Shared helpers --- */

/*
 * The stream URL, ws(s)://host/stream.  The client token is no longer
 * part of it: it goes in an X-Gotify-Key header on the handshake (see
 * gotify_connect()), which Gotify accepts on every route.  A token in a
 * query string lands in the server's access log, in any proxy's, and in
 * every warning that quotes the URL.
 */
gchar *
gotify_build_ws_url(PodGotifyModule *self)
{
    const gchar *base;
    const gchar *scheme;
    const gchar *rest;

    base = self->url;
    if (base == NULL)
        return NULL;

    /* Convert http(s):// to ws(s):// */
    if (g_str_has_prefix(base, "https://"))
    {
        scheme = "wss://";
        rest = base + 8;
    }
    else if (g_str_has_prefix(base, "http://"))
    {
        scheme = "ws://";
        rest = base + 7;
    }
    else if (g_str_has_prefix(base, "ws://") ||
             g_str_has_prefix(base, "wss://"))
    {
        /* Already a WebSocket URL */
        return g_strdup_printf("%s/stream", base);
    }
    else
    {
        scheme = "ws://";
        rest = base;
    }

    return g_strdup_printf("%s%s/stream", scheme, rest);
}

gchar *
gotify_build_rest_url(PodGotifyModule *self,
                      const gchar     *path)
{
    const gchar *base;
    gsize        len;

    base = self->url;
    if (base == NULL)
        return NULL;

    /* Strip trailing slash if present */
    len = strlen(base);
    if (len > 0 && base[len - 1] == '/')
        return g_strdup_printf("%.*s/%s", (int)(len - 1), base, path);

    return g_strdup_printf("%s/%s", base, path);
}

/* --- PodModule virtual methods --- */

static const gchar *
pod_gotify_module_get_name(PodModule *module)
{
    (void)module;
    return "gotify";
}

static const gchar *
pod_gotify_module_get_description(PodModule *module)
{
    (void)module;
    return "Gotify push notification source and handler via WebSocket/REST";
}

static const gchar *
pod_gotify_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  gotify:\n"
        "    enabled: true\n"
        "    url: \"http://localhost:8080\"\n"
        "    client_token: \"\"       # Client token for WebSocket streaming (receiving)\n"
        "    app_token: \"\"          # Application token for REST API (sending)\n"
        "    auto_reconnect: true\n"
        "    reconnect_interval_s: 10\n"
        "    default_priority: 5    # 0-10, higher = more urgent\n";
}

static const gchar *
pod_gotify_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  gotify:\n"
        "    enabled: true\n"
        "    url: \"http://localhost:8080\"    # Gotify server URL\n"
        "    client_token: \"Cxxxxxxxxxx\"     # Client token (for receiving via WebSocket)\n"
        "    app_token: \"Axxxxxxxxxx\"        # Application token (for sending via REST)\n"
        "    auto_reconnect: true             # Reconnect on WebSocket disconnect\n"
        "    reconnect_interval_s: 10         # Seconds between reconnect attempts\n"
        "    default_priority: 5              # Default message priority (0-10)\n"
        "\n"
        "  DSL:\n"
        "    gotify->config(url: \"http://localhost:8080\", client_token: \"Cxxxxxxxxxx\", app_token: \"Axxxxxxxxxx\");\n"
        "    gotify->config_from_file(\"/etc/podomation/gotify.yaml\");\n"
        "\n"
        "  Requires a Gotify server. Create a client (for receiving) and/or an\n"
        "  application (for sending) in the Gotify web UI to get your tokens.\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([url[, app_token[, client_token]]])\n"
        "    url (string): Gotify server for THIS pod\n"
        "    app_token (string): token used to send messages\n"
        "    client_token (string): token used to receive messages\n"
        "\n"
        "  One pod per target -- each connects to its own:\n"
        "    pod prod = gotify->new(\"https://gotify.prod.example.com\", \"tokP\");\n"
        "    pod home = gotify->new(\"https://gotify.home.example.com\", \"tokH\");\n"
        "\n"
        "  Every argument is optional and falls back to the module-level\n"
        "  gotify: config, so an existing setup that configures everything\n"
        "  in YAML and writes gotify->new() keeps working unchanged.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_message       New push notification received via WebSocket\n"
        "    Data: id (int), appid (int), priority (int), message (string),\n"
        "          title (string), date (string), extras (dict, optional)\n"
        "\n"
        "  on_connected      WebSocket connection established\n"
        "    Data: event_type = \"connected\"\n"
        "\n"
        "  on_disconnected   WebSocket connection lost\n"
        "    Data: event_type = \"disconnected\"\n"
        "\n"
        "HANDLERS\n"
        "  send_message      Send a push notification via REST API\n"
        "    Params: message (string, required), title (string), priority (int)\n"
        "    Requires: app_token\n"
        "\n"
        "  delete_message    Delete a specific message by ID\n"
        "    Params: id (int, required)\n"
        "    Requires: client_token\n"
        "\n"
        "  delete_all        Delete all messages, optionally for one app\n"
        "    Params: appid (int, optional — omit to delete all)\n"
        "    Requires: client_token\n"
        "\n"
        "  list_messages     List messages from the server\n"
        "    Params: limit (int, default 100), since (int), appid (int)\n"
        "    Requires: client_token\n"
        "\n"
        "  health            Check Gotify server health (no auth needed)\n"
        "    Params: none\n"
        "\n"
        "EXAMPLES\n"
        "  # Log all incoming Gotify messages\n"
        "  pod inbox = gotify->new();\n"
        "  inbox->on_message => log->write_info(\"{event->title}: {event->message}\");\n"
        "\n"
        "  # Send a Gotify notification when a file changes\n"
        "  pod watcher = file_event->new(\"/etc/nginx/nginx.conf\");\n"
        "  watcher->on_modified\n"
        "    => gotify->send_message(\"nginx config changed\", \"title: File Watch\", \"priority: 7\");\n"
        "\n"
        "  # Health check endpoint\n"
        "  pod health = http_event->new(9090);\n"
        "  health->on_get(\"/health/gotify\") => gotify->health();\n"
        "\n"
        "NOTES\n"
        "  - The client_token is only needed for receiving (WebSocket) and\n"
        "    management operations (delete, list). The app_token is only\n"
        "    needed for sending messages.\n"
        "  - On reconnect, missed messages are automatically backfilled\n"
        "    using the REST API if a last_message_id is tracked.\n"
        "  - Priority levels: 0 = lowest, 10 = highest.\n";
}

static gboolean
pod_gotify_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_gotify_module_deactivate(PodModule *module)
{
    PodGotifyModule *self = POD_GOTIFY_MODULE(module);

    if (self->listening)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

static void
pod_gotify_module_configure_impl(PodModule *module,
                                 gpointer   config)
{
    PodGotifyModule *self;
    PodConfig       *cfg;

    if (config == NULL)
        return;

    self = POD_GOTIFY_MODULE(module);
    cfg = POD_CONFIG(config);

    if (cfg->modules.gotify.url != NULL)
    {
        g_free(self->url);
        self->url = g_strdup(cfg->modules.gotify.url);
    }

    if (cfg->modules.gotify.client_token != NULL)
    {
        g_free(self->client_token);
        self->client_token = g_strdup(cfg->modules.gotify.client_token);
    }

    if (cfg->modules.gotify.app_token != NULL)
    {
        g_free(self->app_token);
        self->app_token = g_strdup(cfg->modules.gotify.app_token);
    }

    self->auto_reconnect = cfg->modules.gotify.auto_reconnect;
    self->reconnect_interval_s = cfg->modules.gotify.reconnect_interval_s;
    self->default_priority = cfg->modules.gotify.default_priority;
}

/* --- GObject lifecycle --- */

static void
pod_gotify_module_get_property(GObject    *object,
                               guint       prop_id,
                               GValue     *value,
                               GParamSpec *pspec)
{
    PodGotifyModule *self = POD_GOTIFY_MODULE(object);

    switch (prop_id)
    {
    case PROP_URL:
        g_value_set_string(value, self->url);
        break;
    case PROP_CLIENT_TOKEN:
        g_value_set_string(value, self->client_token);
        break;
    case PROP_APP_TOKEN:
        g_value_set_string(value, self->app_token);
        break;
    case PROP_AUTO_RECONNECT:
        g_value_set_boolean(value, self->auto_reconnect);
        break;
    case PROP_RECONNECT_INTERVAL:
        g_value_set_uint(value, self->reconnect_interval_s);
        break;
    case PROP_DEFAULT_PRIORITY:
        g_value_set_int64(value, self->default_priority);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_gotify_module_set_property(GObject      *object,
                               guint         prop_id,
                               const GValue *value,
                               GParamSpec   *pspec)
{
    PodGotifyModule *self = POD_GOTIFY_MODULE(object);

    switch (prop_id)
    {
    case PROP_URL:
        g_free(self->url);
        self->url = g_value_dup_string(value);
        break;
    case PROP_CLIENT_TOKEN:
        g_free(self->client_token);
        self->client_token = g_value_dup_string(value);
        break;
    case PROP_APP_TOKEN:
        g_free(self->app_token);
        self->app_token = g_value_dup_string(value);
        break;
    case PROP_AUTO_RECONNECT:
        self->auto_reconnect = g_value_get_boolean(value);
        break;
    case PROP_RECONNECT_INTERVAL:
        self->reconnect_interval_s = g_value_get_uint(value);
        break;
    case PROP_DEFAULT_PRIORITY:
        self->default_priority = g_value_get_int64(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_gotify_module_dispose(GObject *object)
{
    PodGotifyModule *self = POD_GOTIFY_MODULE(object);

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

    G_OBJECT_CLASS(pod_gotify_module_parent_class)->dispose(object);
}

static void
pod_gotify_module_finalize(GObject *object)
{
    PodGotifyModule *self = POD_GOTIFY_MODULE(object);

    g_free(self->url);
    g_free(self->client_token);
    g_free(self->app_token);

    G_OBJECT_CLASS(pod_gotify_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

/* --- Constructor instance creation --- */

/*
 * Per-pod connection settings.
 *
 * Every parameter is optional and falls back to the module-level
 * `gotify:` config, so an existing configuration that sets everything in
 * YAML and writes gotify->new() keeps working unchanged. Naming a target
 * here is what lets one engine talk to more than one.
 */
static const PodConstructorParamInfo gotify_constructor_params[] = {
    {
        "url",
        "string",
        "Gotify server URL for THIS pod. Defaults to the module-level gotify: config.",
        FALSE
    },
    {
        "app_token",
        "string",
        "Application token used to send messages. Defaults to the module-level gotify: config.",
        FALSE
    },
    {
        "client_token",
        "string",
        "Client token used to receive messages. Defaults to the module-level gotify: config.",
        FALSE
    }
};

static const PodConstructorParamInfo *
pod_gotify_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(gotify_constructor_params);
    return gotify_constructor_params;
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
pod_gotify_module_create_instance(PodModule   *self,
                                 const gchar *constructor_name,
                                 GPtrArray   *constructor_args)
{
    PodGotifyModule *instance;
    const gchar *arg;

    (void)constructor_name;

    instance = pod_gotify_module_new();

    /* YAML config first, constructor arguments on top. */
    pod_module_inherit_config(POD_MODULE(instance), self);

    arg = ctor_arg(constructor_args, 0);
    if (arg != NULL)
        g_object_set(instance, "url", arg, NULL);
    arg = ctor_arg(constructor_args, 1);
    if (arg != NULL)
        g_object_set(instance, "app-token", arg, NULL);
    arg = ctor_arg(constructor_args, 2);
    if (arg != NULL)
        g_object_set(instance, "client-token", arg, NULL);
    return POD_MODULE(instance);
}

static void
pod_gotify_module_class_init(PodGotifyModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_gotify_module_get_property;
    obj_class->set_property = pod_gotify_module_set_property;
    obj_class->dispose      = pod_gotify_module_dispose;
    obj_class->finalize     = pod_gotify_module_finalize;

    mod_class->get_name           = pod_gotify_module_get_name;
    mod_class->get_description    = pod_gotify_module_get_description;
    mod_class->get_config_example = pod_gotify_module_get_config_example;
    mod_class->get_help           = pod_gotify_module_get_help;
    mod_class->activate           = pod_gotify_module_activate;
    mod_class->deactivate      = pod_gotify_module_deactivate;
    mod_class->configure       = pod_gotify_module_configure_impl;
    mod_class->create_instance = pod_gotify_module_create_instance;
    mod_class->get_constructor_params =
        pod_gotify_module_get_constructor_params;

    props[PROP_URL] =
        g_param_spec_string("url", "URL",
                            "Gotify server URL",
                            "http://localhost:8080",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_CLIENT_TOKEN] =
        g_param_spec_string("client-token", "Client Token",
                            "Client token for receiving messages",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_APP_TOKEN] =
        g_param_spec_string("app-token", "App Token",
                            "Application token for sending messages",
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

    props[PROP_DEFAULT_PRIORITY] =
        g_param_spec_int64("default-priority", "Default Priority",
                           "Default message priority (0-10)",
                           0, 10, 5,
                           G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    g_object_class_install_properties(obj_class, N_PROPS, props);
}

static void
pod_gotify_module_init(PodGotifyModule *self)
{
    self->url                  = g_strdup("http://localhost:8080");
    self->client_token         = NULL;
    self->app_token            = NULL;
    self->auto_reconnect       = TRUE;
    self->reconnect_interval_s = 10;
    self->default_priority     = 5;
    self->listening            = FALSE;
    self->context              = NULL;
    self->reconnect_source     = NULL;
    self->last_message_id      = 0;
    self->ws                   = NULL;
    self->session              = NULL;
}

/* --- Public API --- */

PodGotifyModule *
pod_gotify_module_new(void)
{
    return g_object_new(POD_TYPE_GOTIFY_MODULE, NULL);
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
    return POD_TYPE_GOTIFY_MODULE;
}
