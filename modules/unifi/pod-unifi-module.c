/*
 * pod-unifi-module.c - UniFi Network + Protect module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * GObject boilerplate, PodModule overrides, and shared API helpers.
 * The PodEventSource implementation is in pod-unifi-source.c and the
 * PodEventHandler implementation is in pod-unifi-handler.c.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-unifi-private.h"

G_DEFINE_FINAL_TYPE_WITH_CODE(PodUnifiModule, pod_unifi_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_unifi_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_unifi_module_event_handler_init))

enum
{
    PROP_0,
    PROP_HOST,
    PROP_PORT,
    PROP_SITE,
    PROP_VERIFY_SSL,
    PROP_IS_UDM,
    PROP_USERNAME,
    PROP_PASSWORD,
    PROP_POLL_INTERVAL,
    N_PROPERTIES
};

static GParamSpec *unifi_properties[N_PROPERTIES] = { NULL };

/* ------------------------------------------------------------------ */
/* Shared URL builders                                                 */
/* ------------------------------------------------------------------ */

gchar *
pod_unifi_build_url(PodUnifiModule *self,
                    const gchar    *path)
{
    /*
     * UDM/UniFi OS: https://host/proxy/network/api/s/{site}/{path}
     * Controller:   https://host:8443/api/s/{site}/{path}
     */
    if (self->is_udm)
        return g_strdup_printf("https://%s/proxy/network/api/s/%s/%s",
                               self->host, self->site, path);
    else
        return g_strdup_printf("https://%s:%u/api/s/%s/%s",
                               self->host, self->port, self->site, path);
}

gchar *
pod_unifi_build_protect_url(PodUnifiModule *self,
                            const gchar    *path)
{
    return g_strdup_printf("https://%s/proxy/protect/api/%s",
                           self->host, path);
}

/* ------------------------------------------------------------------ */
/* Shared HTTP helpers                                                 */
/* ------------------------------------------------------------------ */

static SoupSession *
ensure_session(PodUnifiModule *self)
{
    if (self->session == NULL)
    {
        self->session = soup_session_new_with_options(
            "user-agent", "Podomation-UniFi/1.0",
            "timeout", 30,
            NULL);

        /*
         * Turning verification off was accepted and never did anything.
         * Say so: somebody reading the failed handshakes would look
         * elsewhere.
         */
        if (!self->verify_ssl)
            g_warning("Podomation: unifi: verify_ssl: false has no effect, "
                      "certificates are still verified; add the "
                      "controller's certificate to the system's trusted "
                      "ones");
    }

    return self->session;
}

static void
apply_csrf(PodUnifiModule *self,
           SoupMessage    *msg)
{
    if (self->csrf_token != NULL)
    {
        SoupMessageHeaders *hdrs;

        hdrs = soup_message_get_request_headers(msg);
        soup_message_headers_replace(hdrs, "X-CSRF-Token",
                                     self->csrf_token);
    }
}

static void
extract_csrf(PodUnifiModule *self,
             SoupMessage    *msg)
{
    SoupMessageHeaders *hdrs;
    const gchar        *token;

    hdrs = soup_message_get_response_headers(msg);
    token = soup_message_headers_get_one(hdrs, "X-Updated-CSRF-Token");
    if (token == NULL)
        token = soup_message_headers_get_one(hdrs, "X-CSRF-Token");

    if (token != NULL)
    {
        g_free(self->csrf_token);
        self->csrf_token = g_strdup(token);
    }
}

gboolean
pod_unifi_login(PodUnifiModule *self,
                GError        **error)
{
    SoupSession *session;
    SoupMessage *msg;
    gchar       *url;
    gchar       *body_str;
    GBytes      *body_bytes;
    GBytes      *resp_bytes;
    guint        status;

    if (self->authenticated)
        return TRUE;

    session = ensure_session(self);

    /*
     * UDM/UniFi OS: POST /api/auth/login
     * Controller:   POST /api/login
     */
    if (self->is_udm)
        url = g_strdup_printf("https://%s/api/auth/login", self->host);
    else
        url = g_strdup_printf("https://%s:%u/api/login",
                              self->host, self->port);

    body_str = g_strdup_printf(
        "{\"username\":\"%s\",\"password\":\"%s\",\"remember\":true}",
        self->username ? self->username : "",
        self->password ? self->password : "");
    body_bytes = g_bytes_new_take(body_str, strlen(body_str));

    msg = pod_http_message_new("POST", url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(url);

    soup_message_set_request_body_from_bytes(msg, "application/json",
                                              body_bytes);
    g_bytes_unref(body_bytes);

    resp_bytes = pod_http_send_and_read(session, msg, NULL, error);
    status = soup_message_get_status(msg);

    if (resp_bytes != NULL)
        g_bytes_unref(resp_bytes);

    if (status == 200)
    {
        extract_csrf(self, msg);
        self->authenticated = TRUE;
        g_object_unref(msg);
        return TRUE;
    }

    if (error != NULL && *error == NULL)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                    "UniFi login failed (HTTP %u)", status);
    }

    g_object_unref(msg);
    return FALSE;
}

void
pod_unifi_logout(PodUnifiModule *self)
{
    SoupSession *session;
    SoupMessage *msg;
    gchar       *url;

    if (!self->authenticated || self->session == NULL)
        return;

    session = self->session;

    if (self->is_udm)
        url = g_strdup_printf("https://%s/api/auth/logout", self->host);
    else
        url = g_strdup_printf("https://%s:%u/api/logout",
                              self->host, self->port);

    msg = pod_http_message_new("POST", url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(url);

    apply_csrf(self, msg);
    pod_http_send_and_read(session, msg, NULL, NULL);
    g_object_unref(msg);

    self->authenticated = FALSE;
    g_free(self->csrf_token);
    self->csrf_token = NULL;
}

static JsonNode *
do_request(PodUnifiModule *self,
           const gchar    *method,
           const gchar    *url,
           JsonNode       *body,
           GError        **error)
{
    SoupSession *session;
    SoupMessage *msg;
    GBytes      *resp_bytes;
    guint        status;
    JsonParser  *parser;
    JsonNode    *result;

    if (!self->authenticated)
    {
        if (!pod_unifi_login(self, error))
            return NULL;
    }

    session = ensure_session(self);
    msg = pod_http_message_new(method, url, POD_HTTP_CARRIES_CREDENTIALS);

    apply_csrf(self, msg);

    if (body != NULL)
    {
        JsonGenerator *gen;
        gchar         *json_str;
        GBytes        *json_bytes;

        gen = json_generator_new();
        json_generator_set_root(gen, body);
        json_str = json_generator_to_data(gen, NULL);
        g_object_unref(gen);

        json_bytes = g_bytes_new_take(json_str, strlen(json_str));
        soup_message_set_request_body_from_bytes(msg, "application/json",
                                                  json_bytes);
        g_bytes_unref(json_bytes);
    }

    resp_bytes = pod_http_send_and_read(session, msg, NULL, error);
    status = soup_message_get_status(msg);
    extract_csrf(self, msg);

    if (resp_bytes == NULL)
    {
        g_object_unref(msg);
        return NULL;
    }

    if (status == 401)
    {
        /* Session expired — re-auth and retry once */
        g_bytes_unref(resp_bytes);
        g_object_unref(msg);
        self->authenticated = FALSE;

        if (!pod_unifi_login(self, error))
            return NULL;

        msg = pod_http_message_new(method, url, POD_HTTP_CARRIES_CREDENTIALS);
        apply_csrf(self, msg);

        if (body != NULL)
        {
            JsonGenerator *gen;
            gchar         *json_str;
            GBytes        *json_bytes;

            gen = json_generator_new();
            json_generator_set_root(gen, body);
            json_str = json_generator_to_data(gen, NULL);
            g_object_unref(gen);

            json_bytes = g_bytes_new_take(json_str, strlen(json_str));
            soup_message_set_request_body_from_bytes(msg, "application/json",
                                                      json_bytes);
            g_bytes_unref(json_bytes);
        }

        resp_bytes = pod_http_send_and_read(session, msg, NULL, error);
        status = soup_message_get_status(msg);
        extract_csrf(self, msg);

        if (resp_bytes == NULL)
        {
            g_object_unref(msg);
            return NULL;
        }
    }

    g_object_unref(msg);

    if (status < 200 || status >= 300)
    {
        if (error != NULL && *error == NULL)
        {
            gsize resp_len;
            const gchar *resp_str;

            resp_str = g_bytes_get_data(resp_bytes, &resp_len);
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                        "UniFi API error (HTTP %u): %.*s",
                        status, (int)resp_len, resp_str);
        }
        g_bytes_unref(resp_bytes);
        return NULL;
    }

    /* Parse JSON response */
    {
        gsize        resp_len;
        const gchar *resp_str;

        resp_str = g_bytes_get_data(resp_bytes, &resp_len);
        parser = json_parser_new();

        if (!json_parser_load_from_data(parser, resp_str, (gssize)resp_len,
                                         error))
        {
            g_object_unref(parser);
            g_bytes_unref(resp_bytes);
            return NULL;
        }
    }

    result = json_parser_get_root(parser);
    if (result != NULL)
        result = json_node_copy(result);

    g_object_unref(parser);
    g_bytes_unref(resp_bytes);

    return result;
}

JsonNode *
pod_unifi_api_get(PodUnifiModule *self,
                  const gchar    *url,
                  GError        **error)
{
    return do_request(self, "GET", url, NULL, error);
}

JsonNode *
pod_unifi_api_post(PodUnifiModule *self,
                   const gchar    *url,
                   JsonNode       *body,
                   GError        **error)
{
    return do_request(self, "POST", url, body, error);
}

JsonNode *
pod_unifi_api_patch(PodUnifiModule *self,
                    const gchar    *url,
                    JsonNode       *body,
                    GError        **error)
{
    return do_request(self, "PATCH", url, body, error);
}

/* ------------------------------------------------------------------ */
/* PodModule overrides                                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_unifi_module_get_name(PodModule *module)
{
    (void)module;
    return "unifi";
}

static const gchar *
pod_unifi_module_get_description(PodModule *module)
{
    (void)module;
    return "UniFi Network + Protect controller integration";
}

static const gchar *
pod_unifi_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  unifi:\n"
        "    enabled: true\n"
        "    host: \"192.168.1.1\"\n"
        "    username: \"admin\"\n"
        "    password: \"secret\"\n"
        "    site: \"default\"\n"
        "    is_udm: true\n"
        "    verify_ssl: true\n"
        "    poll_interval: 10000\n";
}

static const gchar *
pod_unifi_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  unifi:\n"
        "    enabled: true\n"
        "    host: \"192.168.1.1\"         # Controller/UDM IP or hostname\n"
        "    port: 443                    # 443 for UDM, 8443 for controller\n"
        "    username: \"admin\"            # Local user (not SSO)\n"
        "    password: \"secret\"           # User password\n"
        "    site: \"default\"              # UniFi site name\n"
        "    is_udm: true                 # TRUE for UDM/UCG/UNVR (UniFi OS)\n"
        "    verify_ssl: true             # false has no effect: always verified\n"
        "    poll_interval: 10000         # Event poll interval (ms)\n"
        "\n"
        "EVENTS (source) — Network\n"
        "  on_client_connect       Client connected to network\n"
        "    Data: mac, ip, hostname, essid, network, is_wired\n"
        "  on_client_disconnect    Client disconnected\n"
        "    Data: mac, ip, hostname\n"
        "  on_device_state         Device state change\n"
        "    Data: mac, name, model, state, version\n"
        "  on_alert                New network alert/alarm\n"
        "    Data: type, message, datetime, device_mac\n"
        "  on_speedtest_done       WAN speed test completed\n"
        "    Data: download_mbps, upload_mbps, latency_ms\n"
        "\n"
        "EVENTS (source) — Protect\n"
        "  on_motion               Motion detected on camera\n"
        "    Data: camera_id, camera_name, score, start, end\n"
        "  on_ring                 Doorbell ring\n"
        "    Data: camera_id, camera_name, timestamp\n"
        "  on_smart_detect         Smart detection event\n"
        "    Data: camera_id, camera_name, types[], score, start, end\n"
        "\n"
        "HANDLERS — Network\n"
        "  list_clients            List connected clients\n"
        "  list_devices            List adopted network devices\n"
        "  get_health              Get site health status\n"
        "  block_client            Block client by MAC\n"
        "    Params: mac (string, required)\n"
        "  unblock_client          Unblock client by MAC\n"
        "    Params: mac (string, required)\n"
        "  kick_client             Disconnect client\n"
        "    Params: mac (string, required)\n"
        "  restart_device          Restart a network device\n"
        "    Params: mac (string, required)\n"
        "  create_voucher          Create guest portal voucher\n"
        "    Params: expire_minutes (int), count (int), quota (int),\n"
        "            up_kbps (int), down_kbps (int), bytes_quota (int)\n"
        "  run_speedtest           Trigger WAN speed test\n"
        "  get_events              Get recent network events\n"
        "    Params: limit (int, default 50)\n"
        "\n"
        "HANDLERS — Protect\n"
        "  list_cameras            List Protect cameras\n"
        "  get_snapshot            Get camera snapshot (JPEG)\n"
        "    Params: camera_id (string, required),\n"
        "            width (int), height (int)\n"
        "  list_protect_events     Get recent Protect events\n"
        "    Params: limit (int), types (string),\n"
        "            smart_detect_types (string)\n"
        "  set_recording_mode      Change camera recording mode\n"
        "    Params: camera_id (string, required),\n"
        "            mode (string: always|motion|never)\n"
        "\n"
        "EXAMPLES\n"
        "  # Alert when new client connects\n"
        "  pod net = unifi->new();\n"
        "  net->on_client_connect => log->write_info(\n"
        "    \"New client: {event->hostname} ({event->ip})\");\n"
        "\n"
        "  # Smart doorbell notification\n"
        "  pod cam = unifi->new();\n"
        "  cam->on_ring => ntfy->send(\n"
        "    topic: \"doorbell\",\n"
        "    title: \"Doorbell\",\n"
        "    message: \"Someone at the door ({event->camera_name})\");\n"
        "\n"
        "  # Block unknown clients automatically\n"
        "  pod guard = unifi->new();\n"
        "  guard->on_client_connect => unifi->block_client(\n"
        "    mac: \"{event->mac}\");\n"
        "\n"
        "NOTES\n"
        "  - Requires a LOCAL user account (not Ubiquiti SSO).\n"
        "  - Certificates are always verified: add a self-signed one to the\n"
        "    system's trusted certificates.\n"
        "  - UDM/UCG/UNVR devices use is_udm: true (different API paths).\n"
        "  - Event source uses polling; WebSocket support planned.\n"
        "  - Protect API requires UniFi OS device (UDM Pro, UNVR, etc.).\n";
}

static gboolean
pod_unifi_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_unifi_module_deactivate(PodModule *module)
{
    PodEventSourceInterface *iface;

    iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(module));
    if (iface->stop != NULL)
        iface->stop(POD_EVENT_SOURCE(module));
}

static PodModule *
pod_unifi_module_create_instance(PodModule   *self,
                                 const gchar *constructor_name,
                                 GPtrArray   *constructor_args)
{
    PodModule *instance;

    (void)constructor_name;
    (void)constructor_args;

    instance = pod_module_new_instance(self);

    return instance;
}

static const gchar *
pod_unifi_module_get_dependencies_impl(PodModule *module)
{
    (void)module;
    return NULL;
}

/* ------------------------------------------------------------------ */
/* GObject overrides                                                   */
/* ------------------------------------------------------------------ */

static void
pod_unifi_module_get_property(GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
    PodUnifiModule *self = POD_UNIFI_MODULE(object);

    switch (prop_id)
    {
    case PROP_HOST:
        g_value_set_string(value, self->host);
        break;
    case PROP_PORT:
        g_value_set_uint(value, self->port);
        break;
    case PROP_SITE:
        g_value_set_string(value, self->site);
        break;
    case PROP_VERIFY_SSL:
        g_value_set_boolean(value, self->verify_ssl);
        break;
    case PROP_IS_UDM:
        g_value_set_boolean(value, self->is_udm);
        break;
    case PROP_USERNAME:
        g_value_set_string(value, self->username);
        break;
    case PROP_PASSWORD:
        g_value_set_string(value, self->password);
        break;
    case PROP_POLL_INTERVAL:
        g_value_set_uint(value, self->poll_interval_ms);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_unifi_module_set_property(GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
    PodUnifiModule *self = POD_UNIFI_MODULE(object);

    switch (prop_id)
    {
    case PROP_HOST:
        g_free(self->host);
        self->host = g_value_dup_string(value);
        break;
    case PROP_PORT:
        self->port = g_value_get_uint(value);
        break;
    case PROP_SITE:
        g_free(self->site);
        self->site = g_value_dup_string(value);
        break;
    case PROP_VERIFY_SSL:
        self->verify_ssl = g_value_get_boolean(value);
        break;
    case PROP_IS_UDM:
        self->is_udm = g_value_get_boolean(value);
        break;
    case PROP_USERNAME:
        g_free(self->username);
        self->username = g_value_dup_string(value);
        break;
    case PROP_PASSWORD:
        g_free(self->password);
        self->password = g_value_dup_string(value);
        break;
    case PROP_POLL_INTERVAL:
        self->poll_interval_ms = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_unifi_module_dispose(GObject *object)
{
    PodUnifiModule *self = POD_UNIFI_MODULE(object);

    if (self->network_ws != NULL)
    {
        if (soup_websocket_connection_get_state(self->network_ws) ==
            SOUP_WEBSOCKET_STATE_OPEN)
            soup_websocket_connection_close(self->network_ws, 1000, NULL);
        g_clear_object(&self->network_ws);
    }

    if (self->protect_ws != NULL)
    {
        if (soup_websocket_connection_get_state(self->protect_ws) ==
            SOUP_WEBSOCKET_STATE_OPEN)
            soup_websocket_connection_close(self->protect_ws, 1000, NULL);
        g_clear_object(&self->protect_ws);
    }

    if (self->reconnect_source != NULL)
    {
        g_source_destroy(self->reconnect_source);
        g_source_unref(self->reconnect_source);
        self->reconnect_source = NULL;
    }

    if (self->poll_source != NULL)
    {
        g_source_destroy(self->poll_source);
        g_source_unref(self->poll_source);
        self->poll_source = NULL;
    }

    pod_unifi_logout(self);
    g_clear_object(&self->session);

    G_OBJECT_CLASS(pod_unifi_module_parent_class)->dispose(object);
}

static void
pod_unifi_module_finalize(GObject *object)
{
    PodUnifiModule *self = POD_UNIFI_MODULE(object);

    g_free(self->host);
    g_free(self->username);
    g_free(self->password);
    g_free(self->site);
    g_free(self->csrf_token);
    g_free(self->protect_last_update_id);

    G_OBJECT_CLASS(pod_unifi_module_parent_class)->finalize(object);
}

/* ------------------------------------------------------------------ */
/* Class and instance init                                             */
/* ------------------------------------------------------------------ */

static void
pod_unifi_module_class_init(PodUnifiModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_unifi_module_get_property;
    object_class->set_property = pod_unifi_module_set_property;
    object_class->dispose      = pod_unifi_module_dispose;
    object_class->finalize     = pod_unifi_module_finalize;

    module_class->get_name           = pod_unifi_module_get_name;
    module_class->get_description    = pod_unifi_module_get_description;
    module_class->get_config_example = pod_unifi_module_get_config_example;
    module_class->get_help           = pod_unifi_module_get_help;
    module_class->activate           = pod_unifi_module_activate;
    module_class->deactivate         = pod_unifi_module_deactivate;
    module_class->create_instance    = pod_unifi_module_create_instance;

    (void)pod_unifi_module_get_dependencies_impl;

    unifi_properties[PROP_HOST] =
        g_param_spec_string("host", "Host",
                            "UniFi controller hostname or IP",
                            "192.168.1.1",
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT |
                            G_PARAM_STATIC_STRINGS);

    unifi_properties[PROP_PORT] =
        g_param_spec_uint("port", "Port",
                          "Controller port (443 for UDM, 8443 for controller)",
                          1, 65535, 443,
                          G_PARAM_READWRITE |
                          G_PARAM_CONSTRUCT |
                          G_PARAM_STATIC_STRINGS);

    unifi_properties[PROP_SITE] =
        g_param_spec_string("site", "Site",
                            "UniFi site name",
                            "default",
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT |
                            G_PARAM_STATIC_STRINGS);

    unifi_properties[PROP_VERIFY_SSL] =
        g_param_spec_boolean("verify-ssl", "Verify SSL",
                             "Verify TLS certificates",
                             TRUE,
                             G_PARAM_READWRITE |
                             G_PARAM_CONSTRUCT |
                             G_PARAM_STATIC_STRINGS);

    unifi_properties[PROP_IS_UDM] =
        g_param_spec_boolean("is-udm", "Is UDM",
                             "TRUE for UniFi OS devices (UDM/UCG/UNVR)",
                             TRUE,
                             G_PARAM_READWRITE |
                             G_PARAM_CONSTRUCT |
                             G_PARAM_STATIC_STRINGS);

    unifi_properties[PROP_USERNAME] =
        g_param_spec_string("username", "Local user to sign in as",
                          "Local user to sign in as",
                          NULL,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    unifi_properties[PROP_PASSWORD] =
        g_param_spec_string("password", "Password of that user",
                          "Password of that user",
                          NULL,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    unifi_properties[PROP_POLL_INTERVAL] =
        g_param_spec_uint("poll-interval", "Milliseconds between two polls",
                          "Milliseconds between two polls",
                          100, G_MAXUINT, 10000,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      unifi_properties);
}

static void
pod_unifi_module_init(PodUnifiModule *self)
{
    self->host                   = NULL;
    self->port                   = 443;
    self->username               = NULL;
    self->password               = NULL;
    self->site                   = NULL;
    self->verify_ssl             = TRUE;
    self->is_udm                 = TRUE;

    self->session                = NULL;
    self->csrf_token             = NULL;
    self->authenticated          = FALSE;

    self->network_ws             = NULL;
    self->protect_ws             = NULL;
    self->protect_last_update_id = NULL;
    self->reconnect_source       = NULL;
    self->reconnect_interval     = 5;
    self->running                = FALSE;
    self->context                = NULL;

    self->poll_source            = NULL;
    self->poll_interval_ms       = 10000;
    self->last_event_ts          = 0;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

PodUnifiModule *
pod_unifi_module_new(void)
{
    return g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
}

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_UNIFI_MODULE;
}
