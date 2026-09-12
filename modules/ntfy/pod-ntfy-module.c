/*
 * pod-ntfy-module.c - GObject boilerplate, properties, registration
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

#include "pod-ntfy-private.h"

/* --- Properties --- */

enum
{
    PROP_0,
    PROP_SERVER_URL,
    PROP_ACCESS_TOKEN,
    PROP_USERNAME,
    PROP_PASSWORD,
    PROP_AUTO_RECONNECT,
    PROP_RECONNECT_INTERVAL,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

/* --- GObject type definition --- */

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodNtfyModule, pod_ntfy_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_ntfy_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_ntfy_module_event_handler_init))

/* --- Shared helpers --- */

/*
 * ntfy_add_auth_header:
 * Attach the appropriate Authorization header to @msg based on the
 * configured credentials.  Bearer token takes priority over Basic auth.
 */
void
ntfy_add_auth_header(PodNtfyModule *self,
                     SoupMessage   *msg)
{
    SoupMessageHeaders *hdrs;

    hdrs = soup_message_get_request_headers(msg);

    if (self->access_token != NULL && self->access_token[0] != '\0')
    {
        gchar *bearer;

        bearer = g_strdup_printf("Bearer %s", self->access_token);
        soup_message_headers_replace(hdrs, "Authorization", bearer);
        g_free(bearer);
    }
    else if (self->username != NULL && self->username[0] != '\0')
    {
        gchar  *credentials;
        gchar  *encoded;
        gchar  *header;

        credentials = g_strdup_printf("%s:%s",
                                      self->username,
                                      self->password != NULL ? self->password : "");
        encoded = g_base64_encode((const guchar *)credentials, strlen(credentials));
        header  = g_strdup_printf("Basic %s", encoded);
        soup_message_headers_replace(hdrs, "Authorization", header);
        g_free(credentials);
        g_free(encoded);
        g_free(header);
    }
}

/*
 * ntfy_build_url:
 * Construct a full URL for a given topic with an optional suffix (e.g. "/sse").
 * Caller must g_free() the returned string.
 */
gchar *
ntfy_build_url(PodNtfyModule *self,
               const gchar   *topic,
               const gchar   *suffix)
{
    const gchar *base;
    gsize        len;

    base = self->server_url;
    if (base == NULL)
        base = "https://ntfy.sh";

    /* Strip trailing slash */
    len = strlen(base);
    if (len > 0 && base[len - 1] == '/')
    {
        if (suffix != NULL && suffix[0] != '\0')
            return g_strdup_printf("%.*s/%s%s", (int)(len - 1), base,
                                   topic, suffix);
        else
            return g_strdup_printf("%.*s/%s", (int)(len - 1), base, topic);
    }

    if (suffix != NULL && suffix[0] != '\0')
        return g_strdup_printf("%s/%s%s", base, topic, suffix);

    return g_strdup_printf("%s/%s", base, topic);
}

/* --- PodModule virtual methods --- */

static const gchar *
pod_ntfy_module_get_name(PodModule *module)
{
    (void)module;
    return "ntfy";
}

static const gchar *
pod_ntfy_module_get_description(PodModule *module)
{
    (void)module;
    return "ntfy push notification source (SSE) and handler (HTTP POST)";
}

static const gchar *
pod_ntfy_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  ntfy:\n"
        "    enabled: true\n"
        "    server_url: \"https://ntfy.sh\"\n"
        "    access_token: \"\"     # Bearer auth token (preferred)\n"
        "    username: \"\"         # Basic auth username\n"
        "    password: \"\"         # Basic auth password\n"
        "    auto_reconnect: true\n"
        "    reconnect_interval_s: 15\n";
}

static const gchar *
pod_ntfy_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  ntfy:\n"
        "    enabled: true\n"
        "    server_url: \"https://ntfy.sh\"  # ntfy server base URL\n"
        "    access_token: \"tk_xxx\"          # Bearer token (takes priority)\n"
        "    username: \"alice\"               # Basic auth (if no token)\n"
        "    password: \"secret\"\n"
        "    auto_reconnect: true             # Re-subscribe on stream drop\n"
        "    reconnect_interval_s: 15         # Seconds between reconnect attempts\n"
        "\n"
        "  DSL:\n"
        "    ntfy->config(server_url: \"https://ntfy.sh\", access_token: \"tk_xxx\");\n"
        "    ntfy->config_from_file(\"/etc/podomation/ntfy.yaml\");\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([server_url[, access_token[, username[, password]]]])\n"
        "    server_url (string): ntfy server for THIS pod\n"
        "    access_token / username / password (string): credentials\n"
        "\n"
        "  One pod per target -- each connects to its own:\n"
        "    pod pub  = ntfy->new(\"https://ntfy.sh\");\n"
        "    pod priv = ntfy->new(\"https://ntfy.example.com\", \"tok1\");\n"
        "\n"
        "  Every argument is optional and falls back to the module-level\n"
        "  ntfy: config, so an existing setup that configures everything\n"
        "  in YAML and writes ntfy->new() keeps working unchanged.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_message      Notification received from a subscribed topic\n"
        "    Data: topic (string), id (string), time (int64), event (string),\n"
        "          title (string), message (string), priority (int64),\n"
        "          tags (string), click (string), attachment_url (string)\n"
        "\n"
        "  on_connected    SSE stream opened for a topic\n"
        "    Data: topic (string)\n"
        "\n"
        "  on_disconnected SSE stream closed/lost for a topic\n"
        "    Data: topic (string)\n"
        "\n"
        "HANDLERS\n"
        "  publish         POST a notification to a topic\n"
        "    Params: topic (string, required), message (string, required),\n"
        "            title (string), priority (int 1-5), tags (string, CSV),\n"
        "            click (string URL), delay (string e.g. \"30min\")\n"
        "\n"
        "  subscribe       Subscribe to a topic for real-time events\n"
        "    Params: topic (string, required)\n"
        "\n"
        "  unsubscribe     Stop receiving events from a topic\n"
        "    Params: topic (string, required)\n"
        "\n"
        "EXAMPLES\n"
        "  pod notifs = ntfy->new();\n"
        "  notifs->subscribe(\"alerts\");\n"
        "  notifs->on_message => log->write_info(\"{event->title}: {event->message}\");\n"
        "\n"
        "  pod watcher = file_event->new(\"/etc/hosts\");\n"
        "  watcher->on_modified\n"
        "    => ntfy->publish(\"alerts\", \"hosts file changed\", \"priority: 4\");\n"
        "\n"
        "NOTES\n"
        "  - Topics are subscribed via the subscribe handler or at start time.\n"
        "  - ntfy SSE events with event type 'keepalive' are silently ignored.\n"
        "  - Priority: 1=min, 2=low, 3=default, 4=high, 5=urgent.\n";
}

static gboolean
pod_ntfy_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_ntfy_module_deactivate(PodModule *module)
{
    PodNtfyModule *self = POD_NTFY_MODULE(module);

    if (self->listening)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

static void
pod_ntfy_module_configure_impl(PodModule *module,
                                gpointer   config)
{
    PodNtfyModule *self;
    PodConfig     *cfg;

    if (config == NULL)
        return;

    self = POD_NTFY_MODULE(module);
    cfg  = POD_CONFIG(config);

    if (cfg->modules.ntfy.server_url != NULL)
    {
        g_free(self->server_url);
        self->server_url = g_strdup(cfg->modules.ntfy.server_url);
    }

    if (cfg->modules.ntfy.access_token != NULL)
    {
        g_free(self->access_token);
        self->access_token = g_strdup(cfg->modules.ntfy.access_token);
    }

    if (cfg->modules.ntfy.username != NULL)
    {
        g_free(self->username);
        self->username = g_strdup(cfg->modules.ntfy.username);
    }

    if (cfg->modules.ntfy.password != NULL)
    {
        g_free(self->password);
        self->password = g_strdup(cfg->modules.ntfy.password);
    }

    self->auto_reconnect      = cfg->modules.ntfy.auto_reconnect;
    self->reconnect_interval_s = cfg->modules.ntfy.reconnect_interval_s;
}

/* --- GObject lifecycle --- */

static void
pod_ntfy_module_get_property(GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
    PodNtfyModule *self = POD_NTFY_MODULE(object);

    switch (prop_id)
    {
    case PROP_SERVER_URL:
        g_value_set_string(value, self->server_url);
        break;
    case PROP_ACCESS_TOKEN:
        g_value_set_string(value, self->access_token);
        break;
    case PROP_USERNAME:
        g_value_set_string(value, self->username);
        break;
    case PROP_PASSWORD:
        g_value_set_string(value, self->password);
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
pod_ntfy_module_set_property(GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
    PodNtfyModule *self = POD_NTFY_MODULE(object);

    switch (prop_id)
    {
    case PROP_SERVER_URL:
        g_free(self->server_url);
        self->server_url = g_value_dup_string(value);
        break;
    case PROP_ACCESS_TOKEN:
        g_free(self->access_token);
        self->access_token = g_value_dup_string(value);
        break;
    case PROP_USERNAME:
        g_free(self->username);
        self->username = g_value_dup_string(value);
        break;
    case PROP_PASSWORD:
        g_free(self->password);
        self->password = g_value_dup_string(value);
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
pod_ntfy_module_dispose(GObject *object)
{
    PodNtfyModule *self = POD_NTFY_MODULE(object);

    if (self->subscriptions != NULL)
    {
        /* Cancel all active streams */
        GHashTableIter  iter;
        gpointer        key;
        gpointer        val;

        g_hash_table_iter_init(&iter, self->subscriptions);
        while (g_hash_table_iter_next(&iter, &key, &val))
        {
            if (val != NULL)
                g_cancellable_cancel(G_CANCELLABLE(val));
        }
        g_hash_table_destroy(self->subscriptions);
        self->subscriptions = NULL;
    }

    g_clear_object(&self->session);

    G_OBJECT_CLASS(pod_ntfy_module_parent_class)->dispose(object);
}

static void
pod_ntfy_module_finalize(GObject *object)
{
    PodNtfyModule *self = POD_NTFY_MODULE(object);

    g_free(self->server_url);
    g_free(self->access_token);
    g_free(self->username);
    g_free(self->password);

    G_OBJECT_CLASS(pod_ntfy_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

/* --- Constructor instance creation --- */

/*
 * Per-pod connection settings.
 *
 * Every parameter is optional and falls back to the module-level
 * `ntfy:` config, so an existing configuration that sets everything in
 * YAML and writes ntfy->new() keeps working unchanged. Naming a target
 * here is what lets one engine talk to more than one.
 */
static const PodConstructorParamInfo ntfy_constructor_params[] = {
    {
        "server_url",
        "string",
        "ntfy server URL for THIS pod. Defaults to the module-level ntfy: config.",
        FALSE
    },
    {
        "access_token",
        "string",
        "Access token. Defaults to the module-level ntfy: config.",
        FALSE
    },
    {
        "username",
        "string",
        "Username. Defaults to the module-level ntfy: config.",
        FALSE
    },
    {
        "password",
        "string",
        "Password. Defaults to the module-level ntfy: config.",
        FALSE
    }
};

static const PodConstructorParamInfo *
pod_ntfy_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(ntfy_constructor_params);
    return ntfy_constructor_params;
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
pod_ntfy_module_create_instance(PodModule   *self,
                                 const gchar *constructor_name,
                                 GPtrArray   *constructor_args)
{
    PodNtfyModule *instance;
    const gchar *arg;

    (void)constructor_name;

    instance = pod_ntfy_module_new();

    /* YAML config first, constructor arguments on top. */
    pod_module_inherit_config(POD_MODULE(instance), self);

    arg = ctor_arg(constructor_args, 0);
    if (arg != NULL)
        g_object_set(instance, "server-url", arg, NULL);
    arg = ctor_arg(constructor_args, 1);
    if (arg != NULL)
        g_object_set(instance, "access-token", arg, NULL);
    arg = ctor_arg(constructor_args, 2);
    if (arg != NULL)
        g_object_set(instance, "username", arg, NULL);
    arg = ctor_arg(constructor_args, 3);
    if (arg != NULL)
        g_object_set(instance, "password", arg, NULL);
    return POD_MODULE(instance);
}

static void
pod_ntfy_module_class_init(PodNtfyModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_ntfy_module_get_property;
    obj_class->set_property = pod_ntfy_module_set_property;
    obj_class->dispose      = pod_ntfy_module_dispose;
    obj_class->finalize     = pod_ntfy_module_finalize;

    mod_class->get_name           = pod_ntfy_module_get_name;
    mod_class->get_description    = pod_ntfy_module_get_description;
    mod_class->get_config_example = pod_ntfy_module_get_config_example;
    mod_class->get_help           = pod_ntfy_module_get_help;
    mod_class->activate           = pod_ntfy_module_activate;
    mod_class->deactivate         = pod_ntfy_module_deactivate;
    mod_class->configure          = pod_ntfy_module_configure_impl;
    mod_class->create_instance = pod_ntfy_module_create_instance;
    mod_class->get_constructor_params =
        pod_ntfy_module_get_constructor_params;

    props[PROP_SERVER_URL] =
        g_param_spec_string("server-url", "Server URL",
                            "ntfy server base URL",
                            "https://ntfy.sh",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_ACCESS_TOKEN] =
        g_param_spec_string("access-token", "Access Token",
                            "Bearer authentication token",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_USERNAME] =
        g_param_spec_string("username", "Username",
                            "Basic auth username",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_PASSWORD] =
        g_param_spec_string("password", "Password",
                            "Basic auth password",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_AUTO_RECONNECT] =
        g_param_spec_boolean("auto-reconnect", "Auto Reconnect",
                             "Re-subscribe on SSE stream loss",
                             TRUE,
                             G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_RECONNECT_INTERVAL] =
        g_param_spec_uint("reconnect-interval", "Reconnect Interval",
                          "Seconds between reconnect attempts",
                          1, 3600, 15,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    g_object_class_install_properties(obj_class, N_PROPS, props);
}

static void
pod_ntfy_module_init(PodNtfyModule *self)
{
    self->server_url          = g_strdup("https://ntfy.sh");
    self->access_token        = NULL;
    self->username            = NULL;
    self->password            = NULL;
    self->auto_reconnect      = TRUE;
    self->reconnect_interval_s = 15;
    self->session             = NULL;
    self->subscriptions       = g_hash_table_new_full(g_str_hash, g_str_equal,
                                                       g_free, g_object_unref);
    self->listening           = FALSE;
}

/* --- Public API --- */

PodNtfyModule *
pod_ntfy_module_new(void)
{
    return g_object_new(POD_TYPE_NTFY_MODULE, NULL);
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
    return POD_TYPE_NTFY_MODULE;
}
