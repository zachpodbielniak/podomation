/*
 * pod-mastodon-module.c - GObject boilerplate, properties, registration
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-mastodon-private.h"

/* --- Properties --- */

enum
{
    PROP_0,
    PROP_SERVER_URL,
    PROP_ACCESS_TOKEN,
    PROP_AUTO_RECONNECT,
    PROP_RECONNECT_INTERVAL,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

/* --- GObject type definition --- */

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodMastodonModule, pod_mastodon_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_mastodon_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_mastodon_module_event_handler_init))

/* --- Shared helpers --- */

gchar *
mastodon_build_url(PodMastodonModule *self,
                   const gchar       *path)
{
    const gchar *base;
    gsize        len;

    base = self->server_url;
    if (base == NULL)
        return NULL;

    len = strlen(base);
    if (len > 0 && base[len - 1] == '/')
        return g_strdup_printf("%.*s/%s", (int)(len - 1), base, path);

    return g_strdup_printf("%s/%s", base, path);
}

gboolean
mastodon_rest_call(PodMastodonModule  *self,
                   const gchar        *method,
                   const gchar        *path,
                   const gchar        *body,
                   gchar             **response_body,
                   GError            **error)
{
    SoupMessage *msg;
    GBytes      *response;
    gchar       *url;
    gchar       *auth_header;
    guint        status;

    if (self->session == NULL)
        self->session = soup_session_new();

    url = mastodon_build_url(self, path);
    if (url == NULL)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_NETWORK,
                            "mastodon: failed to build URL");
        return FALSE;
    }

    msg = pod_http_message_new(method, url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(url);

    if (msg == NULL)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_NETWORK,
                            "mastodon: invalid URL");
        return FALSE;
    }

    /* Bearer auth */
    if (self->access_token != NULL && self->access_token[0] != '\0')
    {
        auth_header = g_strdup_printf("Bearer %s", self->access_token);
        soup_message_headers_append(
            soup_message_get_request_headers(msg),
            "Authorization", auth_header);
        g_free(auth_header);
    }

    /* Request body */
    if (body != NULL)
    {
        GBytes *body_bytes;

        body_bytes = g_bytes_new(body, strlen(body));
        soup_message_set_request_body_from_bytes(
            msg, "application/json", body_bytes);
        g_bytes_unref(body_bytes);
    }

    response = pod_http_send_and_read(self->session, msg, NULL, error);

    if (response == NULL)
    {
        g_object_unref(msg);
        return FALSE;
    }

    status = soup_message_get_status(msg);

    if (status < 200 || status >= 300)
    {
        const gchar *resp_text;
        gsize        resp_len;

        resp_text = g_bytes_get_data(response, &resp_len);
        g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                    "Mastodon API returned %u: %.*s",
                    status, (int)resp_len, resp_text);
        g_bytes_unref(response);
        g_object_unref(msg);
        return FALSE;
    }

    if (response_body != NULL)
    {
        const gchar *data;
        gsize        data_len;

        data = g_bytes_get_data(response, &data_len);
        *response_body = g_strndup(data, data_len);
    }

    g_bytes_unref(response);
    g_object_unref(msg);
    return TRUE;
}

/*
 * mastodon_strip_html:
 *
 * Simple HTML tag stripper. Walks the string character by character,
 * dropping anything between '<' and '>'. Also converts common HTML
 * entities: &amp; &lt; &gt; &quot; &apos; &#39;
 *
 * Returns a newly allocated string.
 */
gchar *
mastodon_strip_html(const gchar *html)
{
    GString     *out;
    const gchar *p;
    gboolean     in_tag;

    if (html == NULL)
        return g_strdup("");

    out    = g_string_sized_new(strlen(html));
    p      = html;
    in_tag = FALSE;

    while (*p != '\0')
    {
        if (*p == '<')
        {
            in_tag = TRUE;
            p++;
            continue;
        }

        if (*p == '>')
        {
            in_tag = FALSE;
            p++;
            continue;
        }

        if (in_tag)
        {
            p++;
            continue;
        }

        /* Decode common HTML entities */
        if (*p == '&')
        {
            if (g_str_has_prefix(p, "&amp;"))
            {
                g_string_append_c(out, '&');
                p += 5;
                continue;
            }
            if (g_str_has_prefix(p, "&lt;"))
            {
                g_string_append_c(out, '<');
                p += 4;
                continue;
            }
            if (g_str_has_prefix(p, "&gt;"))
            {
                g_string_append_c(out, '>');
                p += 4;
                continue;
            }
            if (g_str_has_prefix(p, "&quot;"))
            {
                g_string_append_c(out, '"');
                p += 6;
                continue;
            }
            if (g_str_has_prefix(p, "&apos;") ||
                g_str_has_prefix(p, "&#39;"))
            {
                g_string_append_c(out, '\'');
                p += g_str_has_prefix(p, "&apos;") ? 6 : 5;
                continue;
            }
        }

        g_string_append_c(out, *p);
        p++;
    }

    return g_string_free(out, FALSE);
}

/* --- PodModule virtual methods --- */

static const gchar *
pod_mastodon_module_get_name(PodModule *module)
{
    (void)module;
    return "mastodon";
}

static const gchar *
pod_mastodon_module_get_description(PodModule *module)
{
    (void)module;
    return "Mastodon streaming API source and post handler via SSE/REST";
}

static const gchar *
pod_mastodon_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  mastodon:\n"
        "    enabled: true\n"
        "    server_url: \"https://mastodon.social\"\n"
        "    access_token: \"\"       # OAuth access token\n"
        "    auto_reconnect: true\n"
        "    reconnect_interval_s: 10\n";
}

static const gchar *
pod_mastodon_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  mastodon:\n"
        "    enabled: true\n"
        "    server_url: \"https://mastodon.social\"   # Mastodon instance URL\n"
        "    access_token: \"your_token_here\"          # OAuth2 access token\n"
        "    auto_reconnect: true                      # Reconnect on SSE disconnect\n"
        "    reconnect_interval_s: 10                  # Seconds between reconnects\n"
        "\n"
        "  DSL:\n"
        "    mastodon->config(server_url: \"https://mastodon.social\", access_token: \"your_token\");\n"
        "    mastodon->config_from_file(\"/etc/podomation/mastodon.yaml\");\n"
        "\n"
        "  Create an access token under Settings > Development > New application.\n"
        "  Required scopes: read write follow push.\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([server_url[, access_token]])\n"
        "    server_url (string): Mastodon instance for THIS pod\n"
        "    access_token (string): access token for that instance\n"
        "\n"
        "  One pod per target -- each connects to its own:\n"
        "    pod main = mastodon->new(\"https://fosstodon.org\", \"tokA\");\n"
        "    pod alt  = mastodon->new(\"https://mastodon.social\", \"tokB\");\n"
        "\n"
        "  Every argument is optional and falls back to the module-level\n"
        "  mastodon: config, so an existing setup that configures everything\n"
        "  in YAML and writes mastodon->new() keeps working unchanged.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_status      New status/toot in home timeline\n"
        "    Data: status_id, account_id, username, display_name, content,\n"
        "          visibility, created_at, url, reblogs_count, favourites_count,\n"
        "          is_reblog (bool), reblog_account (if reblog)\n"
        "\n"
        "  on_mention     Bot was mentioned\n"
        "    Data: notification_id, account_id, username, display_name,\n"
        "          status_content, status_id, created_at\n"
        "\n"
        "  on_follow      New follower\n"
        "    Data: notification_id, account_id, username, display_name\n"
        "\n"
        "  on_favourite   Status was favourited\n"
        "    Data: notification_id, account_id, username, status_id\n"
        "\n"
        "  on_reblog      Status was reblogged\n"
        "    Data: notification_id, account_id, username, status_id\n"
        "\n"
        "  on_delete      Status deleted\n"
        "    Data: status_id (string)\n"
        "\n"
        "  on_connected   Stream connected\n"
        "    Data: stream (string = \"user\")\n"
        "\n"
        "  on_disconnected Stream disconnected\n"
        "    Data: reason (string)\n"
        "\n"
        "HANDLERS\n"
        "  post_status    Post a toot\n"
        "    Params: status (required), visibility, in_reply_to_id, spoiler_text\n"
        "    Returns: {success, status_id, url}\n"
        "\n"
        "  reblog         Boost a status\n"
        "    Params: status_id (required)\n"
        "\n"
        "  favourite      Favourite a status\n"
        "    Params: status_id (required)\n"
        "\n"
        "  unreblog       Undo boost\n"
        "    Params: status_id (required)\n"
        "\n"
        "  unfavourite    Undo favourite\n"
        "    Params: status_id (required)\n"
        "\n"
        "  delete_status  Delete own status\n"
        "    Params: status_id (required)\n"
        "\n"
        "  follow         Follow an account\n"
        "    Params: account_id (required)\n"
        "\n"
        "  unfollow       Unfollow an account\n"
        "    Params: account_id (required)\n"
        "\n"
        "  get_timeline   Fetch home timeline\n"
        "    Params: limit (int64, optional)\n"
        "    Returns: {success, response}\n"
        "\n"
        "  get_notifications  Fetch notifications\n"
        "    Params: limit (int64, optional), types (string, comma-separated)\n"
        "    Returns: {success, response}\n"
        "\n"
        "EXAMPLES\n"
        "  # Log all incoming toots\n"
        "  pod tl = mastodon->new();\n"
        "  tl->on_status => log->write_info(\"{event->username}: {event->content}\");\n"
        "\n"
        "  # Auto-favourite every mention\n"
        "  tl->on_mention => mastodon->favourite(\"status_id: {event->status_id}\");\n";
}

static gboolean
pod_mastodon_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_mastodon_module_deactivate(PodModule *module)
{
    PodMastodonModule *self = POD_MASTODON_MODULE(module);

    if (self->listening)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

static void
pod_mastodon_module_configure_impl(PodModule *module,
                                    gpointer   config)
{
    PodMastodonModule *self;
    PodConfig         *cfg;

    if (config == NULL)
        return;

    self = POD_MASTODON_MODULE(module);
    cfg = POD_CONFIG(config);

    if (cfg->modules.mastodon.server_url != NULL)
    {
        g_free(self->server_url);
        self->server_url = g_strdup(cfg->modules.mastodon.server_url);
    }

    if (cfg->modules.mastodon.access_token != NULL)
    {
        g_free(self->access_token);
        self->access_token = g_strdup(cfg->modules.mastodon.access_token);
    }

    self->auto_reconnect      = cfg->modules.mastodon.auto_reconnect;
    self->reconnect_interval_s = cfg->modules.mastodon.reconnect_interval_s;
}

/* --- GObject lifecycle --- */

static void
pod_mastodon_module_get_property(GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
    PodMastodonModule *self = POD_MASTODON_MODULE(object);

    switch (prop_id)
    {
    case PROP_SERVER_URL:
        g_value_set_string(value, self->server_url);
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
pod_mastodon_module_set_property(GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
    PodMastodonModule *self = POD_MASTODON_MODULE(object);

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
pod_mastodon_module_dispose(GObject *object)
{
    PodMastodonModule *self = POD_MASTODON_MODULE(object);

    pod_source_clear(&self->reconnect_source);

    g_clear_object(&self->stream);
    g_clear_object(&self->stream_msg);
    g_clear_object(&self->session);

    G_OBJECT_CLASS(pod_mastodon_module_parent_class)->dispose(object);
}

static void
pod_mastodon_module_finalize(GObject *object)
{
    PodMastodonModule *self = POD_MASTODON_MODULE(object);

    g_free(self->server_url);
    g_free(self->access_token);
    g_free(self->current_event_type);
    g_free(self->current_data);

    if (self->sse_buffer != NULL)
        g_string_free(self->sse_buffer, TRUE);

    G_OBJECT_CLASS(pod_mastodon_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

/* --- Constructor instance creation --- */

/*
 * Per-pod connection settings.
 *
 * Every parameter is optional and falls back to the module-level
 * `mastodon:` config, so an existing configuration that sets everything in
 * YAML and writes mastodon->new() keeps working unchanged. Naming a target
 * here is what lets one engine talk to more than one.
 */
static const PodConstructorParamInfo mastodon_constructor_params[] = {
    {
        "server_url",
        "string",
        "Mastodon instance URL for THIS pod. Defaults to the module-level mastodon: config.",
        FALSE
    },
    {
        "access_token",
        "string",
        "Access token for that instance. Defaults to the module-level mastodon: config.",
        FALSE
    }
};

static const PodConstructorParamInfo *
pod_mastodon_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(mastodon_constructor_params);
    return mastodon_constructor_params;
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
pod_mastodon_module_create_instance(PodModule   *self,
                                 const gchar *constructor_name,
                                 GPtrArray   *constructor_args)
{
    PodMastodonModule *instance;
    const gchar *arg;

    (void)constructor_name;

    instance = pod_mastodon_module_new();

    /* YAML config first, constructor arguments on top. */
    pod_module_inherit_config(POD_MODULE(instance), self);

    arg = ctor_arg(constructor_args, 0);
    if (arg != NULL)
        g_object_set(instance, "server-url", arg, NULL);
    arg = ctor_arg(constructor_args, 1);
    if (arg != NULL)
        g_object_set(instance, "access-token", arg, NULL);
    return POD_MODULE(instance);
}

static void
pod_mastodon_module_class_init(PodMastodonModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_mastodon_module_get_property;
    obj_class->set_property = pod_mastodon_module_set_property;
    obj_class->dispose      = pod_mastodon_module_dispose;
    obj_class->finalize     = pod_mastodon_module_finalize;

    mod_class->get_name           = pod_mastodon_module_get_name;
    mod_class->get_description    = pod_mastodon_module_get_description;
    mod_class->get_config_example = pod_mastodon_module_get_config_example;
    mod_class->get_help           = pod_mastodon_module_get_help;
    mod_class->activate           = pod_mastodon_module_activate;
    mod_class->deactivate         = pod_mastodon_module_deactivate;
    mod_class->configure          = pod_mastodon_module_configure_impl;
    mod_class->create_instance = pod_mastodon_module_create_instance;
    mod_class->get_constructor_params =
        pod_mastodon_module_get_constructor_params;

    props[PROP_SERVER_URL] =
        g_param_spec_string("server-url", "Server URL",
                            "Mastodon instance URL",
                            "https://mastodon.social",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_ACCESS_TOKEN] =
        g_param_spec_string("access-token", "Access Token",
                            "OAuth2 access token",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_AUTO_RECONNECT] =
        g_param_spec_boolean("auto-reconnect", "Auto Reconnect",
                             "Reconnect on SSE stream disconnect",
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
pod_mastodon_module_init(PodMastodonModule *self)
{
    self->server_url          = g_strdup("https://mastodon.social");
    self->access_token        = NULL;
    self->auto_reconnect      = TRUE;
    self->reconnect_interval_s = 10;
    self->session             = NULL;
    self->stream_msg          = NULL;
    self->stream              = NULL;
    self->listening           = FALSE;
    self->context             = NULL;
    self->reconnect_source    = NULL;
    self->sse_buffer          = NULL;
    self->current_event_type  = NULL;
    self->current_data        = NULL;
}

/* --- Public API --- */

PodMastodonModule *
pod_mastodon_module_new(void)
{
    return g_object_new(POD_TYPE_MASTODON_MODULE, NULL);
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
    return POD_TYPE_MASTODON_MODULE;
}
