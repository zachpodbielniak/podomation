/*
 * pod-unifi-handler.c - UniFi PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Handlers for UniFi Network + Protect API actions:
 *
 *   Network: list_clients, list_devices, get_health, block_client,
 *            unblock_client, kick_client, restart_device, create_voucher,
 *            run_speedtest, get_events
 *   Protect: list_cameras, get_snapshot, list_protect_events,
 *            set_recording_mode
 */

#include <podomation.h>
#include <string.h>

#include "pod-unifi-private.h"

static const gchar *handler_events[] = {
    "list_clients",
    "list_devices",
    "get_health",
    "block_client",
    "unblock_client",
    "kick_client",
    "restart_device",
    "create_voucher",
    "run_speedtest",
    "get_events",
    "list_cameras",
    "get_snapshot",
    "list_protect_events",
    "set_recording_mode",
    NULL
};

/* ------------------------------------------------------------------ */
/* Helper: extract string param from GVariant a{sv}                    */
/* ------------------------------------------------------------------ */

/*
 * A handler's arguments arrive as a positional tuple from the DSL --
 * both call forms build one -- and as an a{sv} from a C caller. These
 * read only the a{sv}, with g_variant_lookup_value(), which asserts its
 * argument is a dictionary: so every UniFi handler called from the DSL
 * took a GLib CRITICAL and then refused for a MAC address that had been
 * supplied. The refusal names the argument rather than the marshalling,
 * which sends whoever reads it to the wrong layer entirely.
 *
 * pod_params_lookup_* reads both, and takes the position from this
 * module's own get_handler_params() rather than from a number written
 * out here, so a parameter cannot be added to one and not the other.
 */
static const gchar *
get_string_param(PodUnifiModule *self,
                 const gchar    *event_name,
                 GVariant       *params,
                 const gchar    *key)
{
    return pod_params_lookup_string(POD_EVENT_HANDLER(self), event_name,
                                    params, key);
}

static gint64
get_int_param(PodUnifiModule *self,
              const gchar    *event_name,
              GVariant       *params,
              const gchar    *key,
              gint64          fallback)
{
    return pod_params_lookup_int64(POD_EVENT_HANDLER(self), event_name,
                                   params, key, fallback);
}

/* ------------------------------------------------------------------ */
/* Helper: JSON response → GVariant result                             */
/* ------------------------------------------------------------------ */

static GVariant *
json_node_to_result(JsonNode *node)
{
    GVariantBuilder  builder;
    JsonGenerator   *gen;
    gchar           *str;

    gen = json_generator_new();
    json_generator_set_pretty(gen, TRUE);
    json_generator_set_root(gen, node);
    str = json_generator_to_data(gen, NULL);
    g_object_unref(gen);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "json",
        pod_variant_new_string_lossy(str));
    g_free(str);

    return g_variant_builder_end(&builder);
}

/* ------------------------------------------------------------------ */
/* Helper: POST cmd/stamgr commands                                    */
/* ------------------------------------------------------------------ */

static gboolean
stamgr_command(PodUnifiModule  *self,
               const gchar     *cmd,
               const gchar     *mac,
               GVariant       **result)
{
    g_autofree gchar  *url = NULL;
    g_autoptr(GError)  error = NULL;
    JsonNode   *body_node;
    JsonObject *body_obj;
    JsonNode   *resp;

    url = pod_unifi_build_url(self, "cmd/stamgr");

    body_obj = json_object_new();
    json_object_set_string_member(body_obj, "cmd", cmd);
    json_object_set_string_member(body_obj, "mac", mac);

    body_node = json_node_new(JSON_NODE_OBJECT);
    json_node_set_object(body_node, body_obj);
    json_object_unref(body_obj);

    resp = pod_unifi_api_post(self, url, body_node, &error);
    json_node_unref(body_node);

    if (resp == NULL)
    {
        if (error != NULL)
            g_warning("UniFi: stamgr %s failed: %s", cmd, error->message);
        return FALSE;
    }

    if (result != NULL)
        *result = json_node_to_result(resp);

    json_node_unref(resp);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: list_clients                                               */
/* ------------------------------------------------------------------ */

static gboolean
handle_list_clients(PodUnifiModule  *self,
                    const gchar     *event_name,
                    GVariant        *params,
                    GVariant       **result)
{
    g_autofree gchar  *url = NULL;
    g_autoptr(GError)  error = NULL;
    JsonNode *resp;

    (void)params;

    url = pod_unifi_build_url(self, "stat/sta");
    resp = pod_unifi_api_get(self, url, &error);

    if (resp == NULL)
    {
        if (error != NULL)
            g_warning("UniFi: list_clients failed: %s", error->message);
        return FALSE;
    }

    if (result != NULL)
        *result = json_node_to_result(resp);

    json_node_unref(resp);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: list_devices                                               */
/* ------------------------------------------------------------------ */

static gboolean
handle_list_devices(PodUnifiModule  *self,
                    const gchar     *event_name,
                    GVariant        *params,
                    GVariant       **result)
{
    g_autofree gchar  *url = NULL;
    g_autoptr(GError)  error = NULL;
    JsonNode *resp;

    (void)params;

    url = pod_unifi_build_url(self, "stat/device");
    resp = pod_unifi_api_get(self, url, &error);

    if (resp == NULL)
    {
        if (error != NULL)
            g_warning("UniFi: list_devices failed: %s", error->message);
        return FALSE;
    }

    if (result != NULL)
        *result = json_node_to_result(resp);

    json_node_unref(resp);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: get_health                                                 */
/* ------------------------------------------------------------------ */

static gboolean
handle_get_health(PodUnifiModule  *self,
                  const gchar     *event_name,
                  GVariant        *params,
                  GVariant       **result)
{
    g_autofree gchar  *url = NULL;
    g_autoptr(GError)  error = NULL;
    JsonNode *resp;

    (void)params;

    url = pod_unifi_build_url(self, "stat/health");
    resp = pod_unifi_api_get(self, url, &error);

    if (resp == NULL)
    {
        if (error != NULL)
            g_warning("UniFi: get_health failed: %s", error->message);
        return FALSE;
    }

    if (result != NULL)
        *result = json_node_to_result(resp);

    json_node_unref(resp);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: block_client                                               */
/* ------------------------------------------------------------------ */

static gboolean
handle_block_client(PodUnifiModule  *self,
                    const gchar     *event_name,
                    GVariant        *params,
                    GVariant       **result)
{
    const gchar *mac;

    mac = get_string_param(self, event_name, params, "mac");
    if (mac == NULL)
    {
        g_warning("UniFi: block_client requires 'mac' parameter");
        return FALSE;
    }

    return stamgr_command(self, "block-sta", mac, result);
}

/* ------------------------------------------------------------------ */
/* Handler: unblock_client                                             */
/* ------------------------------------------------------------------ */

static gboolean
handle_unblock_client(PodUnifiModule  *self,
                      const gchar     *event_name,
                      GVariant        *params,
                      GVariant       **result)
{
    const gchar *mac;

    mac = get_string_param(self, event_name, params, "mac");
    if (mac == NULL)
    {
        g_warning("UniFi: unblock_client requires 'mac' parameter");
        return FALSE;
    }

    return stamgr_command(self, "unblock-sta", mac, result);
}

/* ------------------------------------------------------------------ */
/* Handler: kick_client                                                */
/* ------------------------------------------------------------------ */

static gboolean
handle_kick_client(PodUnifiModule  *self,
                   const gchar     *event_name,
                   GVariant        *params,
                   GVariant       **result)
{
    const gchar *mac;

    mac = get_string_param(self, event_name, params, "mac");
    if (mac == NULL)
    {
        g_warning("UniFi: kick_client requires 'mac' parameter");
        return FALSE;
    }

    return stamgr_command(self, "kick-sta", mac, result);
}

/* ------------------------------------------------------------------ */
/* Handler: restart_device                                             */
/* ------------------------------------------------------------------ */

static gboolean
handle_restart_device(PodUnifiModule  *self,
                      const gchar     *event_name,
                      GVariant        *params,
                      GVariant       **result)
{
    g_autofree gchar  *url = NULL;
    g_autoptr(GError)  error = NULL;
    const gchar *mac;
    JsonNode    *body_node;
    JsonObject  *body_obj;
    JsonNode    *resp;

    mac = get_string_param(self, event_name, params, "mac");
    if (mac == NULL)
    {
        g_warning("UniFi: restart_device requires 'mac' parameter");
        return FALSE;
    }

    url = pod_unifi_build_url(self, "cmd/devmgr");

    body_obj = json_object_new();
    json_object_set_string_member(body_obj, "cmd", "restart");
    json_object_set_string_member(body_obj, "mac", mac);

    body_node = json_node_new(JSON_NODE_OBJECT);
    json_node_set_object(body_node, body_obj);
    json_object_unref(body_obj);

    resp = pod_unifi_api_post(self, url, body_node, &error);
    json_node_unref(body_node);

    if (resp == NULL)
    {
        if (error != NULL)
            g_warning("UniFi: restart_device failed: %s", error->message);
        return FALSE;
    }

    if (result != NULL)
        *result = json_node_to_result(resp);

    json_node_unref(resp);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: create_voucher                                             */
/* ------------------------------------------------------------------ */

static gboolean
handle_create_voucher(PodUnifiModule  *self,
                      const gchar     *event_name,
                      GVariant        *params,
                      GVariant       **result)
{
    g_autofree gchar  *url = NULL;
    g_autoptr(GError)  error = NULL;
    JsonNode   *body_node;
    JsonObject *body_obj;
    JsonNode   *resp;
    gint64      expire;
    gint64      count;
    gint64      quota;
    gint64      up;
    gint64      down;
    gint64      bytes;

    url = pod_unifi_build_url(self, "cmd/hotspot");

    expire = get_int_param(self, event_name, params, "expire_minutes", 1440);
    count  = get_int_param(self, event_name, params, "count", 1);
    quota  = get_int_param(self, event_name, params, "quota", 1);
    up     = get_int_param(self, event_name, params, "up_kbps", 0);
    down   = get_int_param(self, event_name, params, "down_kbps", 0);
    bytes  = get_int_param(self, event_name, params, "bytes_quota", 0);

    body_obj = json_object_new();
    json_object_set_string_member(body_obj, "cmd", "create-voucher");
    json_object_set_int_member(body_obj, "expire", expire);
    json_object_set_int_member(body_obj, "n", count);
    json_object_set_int_member(body_obj, "quota", quota);

    if (up > 0)
        json_object_set_int_member(body_obj, "up", up);
    if (down > 0)
        json_object_set_int_member(body_obj, "down", down);
    if (bytes > 0)
        json_object_set_int_member(body_obj, "bytes", bytes);

    body_node = json_node_new(JSON_NODE_OBJECT);
    json_node_set_object(body_node, body_obj);
    json_object_unref(body_obj);

    resp = pod_unifi_api_post(self, url, body_node, &error);
    json_node_unref(body_node);

    if (resp == NULL)
    {
        if (error != NULL)
            g_warning("UniFi: create_voucher failed: %s", error->message);
        return FALSE;
    }

    if (result != NULL)
        *result = json_node_to_result(resp);

    json_node_unref(resp);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: run_speedtest                                              */
/* ------------------------------------------------------------------ */

static gboolean
handle_run_speedtest(PodUnifiModule  *self,
                     const gchar     *event_name,
                     GVariant        *params,
                     GVariant       **result)
{
    g_autofree gchar  *url = NULL;
    g_autoptr(GError)  error = NULL;
    JsonNode   *body_node;
    JsonObject *body_obj;
    JsonNode   *resp;

    (void)params;

    url = pod_unifi_build_url(self, "cmd/devmgr");

    body_obj = json_object_new();
    json_object_set_string_member(body_obj, "cmd", "speedtest");

    body_node = json_node_new(JSON_NODE_OBJECT);
    json_node_set_object(body_node, body_obj);
    json_object_unref(body_obj);

    resp = pod_unifi_api_post(self, url, body_node, &error);
    json_node_unref(body_node);

    if (resp == NULL)
    {
        if (error != NULL)
            g_warning("UniFi: run_speedtest failed: %s", error->message);
        return FALSE;
    }

    if (result != NULL)
        *result = json_node_to_result(resp);

    json_node_unref(resp);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: get_events                                                 */
/* ------------------------------------------------------------------ */

static gboolean
handle_get_events(PodUnifiModule  *self,
                  const gchar     *event_name,
                  GVariant        *params,
                  GVariant       **result)
{
    g_autofree gchar  *url = NULL;
    g_autofree gchar  *path = NULL;
    g_autoptr(GError)  error = NULL;
    JsonNode *resp;
    gint64    limit;

    limit = get_int_param(self, event_name, params, "limit", 50);
    path = g_strdup_printf("stat/event?_limit=%ld", (long)limit);

    url = pod_unifi_build_url(self, path);
    resp = pod_unifi_api_get(self, url, &error);

    if (resp == NULL)
    {
        if (error != NULL)
            g_warning("UniFi: get_events failed: %s", error->message);
        return FALSE;
    }

    if (result != NULL)
        *result = json_node_to_result(resp);

    json_node_unref(resp);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: list_cameras                                               */
/* ------------------------------------------------------------------ */

static gboolean
handle_list_cameras(PodUnifiModule  *self,
                    const gchar     *event_name,
                    GVariant        *params,
                    GVariant       **result)
{
    g_autofree gchar  *url = NULL;
    g_autoptr(GError)  error = NULL;
    JsonNode *resp;

    (void)params;

    url = pod_unifi_build_protect_url(self, "cameras");
    resp = pod_unifi_api_get(self, url, &error);

    if (resp == NULL)
    {
        if (error != NULL)
            g_warning("UniFi: list_cameras failed: %s", error->message);
        return FALSE;
    }

    if (result != NULL)
        *result = json_node_to_result(resp);

    json_node_unref(resp);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: get_snapshot                                               */
/* ------------------------------------------------------------------ */

static gboolean
handle_get_snapshot(PodUnifiModule  *self,
                    const gchar     *event_name,
                    GVariant        *params,
                    GVariant       **result)
{
    g_autofree gchar  *url = NULL;
    g_autofree gchar  *path = NULL;
    g_autoptr(GError)  error = NULL;
    const gchar *camera_id;
    gint64       width;
    gint64       height;
    JsonNode    *resp;

    camera_id = get_string_param(self, event_name, params, "camera_id");
    if (camera_id == NULL)
    {
        g_warning("UniFi: get_snapshot requires 'camera_id' parameter");
        return FALSE;
    }

    width  = get_int_param(self, event_name, params, "width", 0);
    height = get_int_param(self, event_name, params, "height", 0);

    if (width > 0 && height > 0)
        path = g_strdup_printf("cameras/%s/snapshot?w=%ld&h=%ld",
                               camera_id, (long)width, (long)height);
    else
        path = g_strdup_printf("cameras/%s/snapshot", camera_id);

    url = pod_unifi_build_protect_url(self, path);
    resp = pod_unifi_api_get(self, url, &error);

    if (resp == NULL)
    {
        if (error != NULL)
            g_warning("UniFi: get_snapshot failed: %s", error->message);
        return FALSE;
    }

    if (result != NULL)
        *result = json_node_to_result(resp);

    json_node_unref(resp);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: list_protect_events                                        */
/* ------------------------------------------------------------------ */

static gboolean
handle_list_protect_events(PodUnifiModule  *self,
                           const gchar     *event_name,
                           GVariant        *params,
                           GVariant       **result)
{
    g_autofree gchar  *url = NULL;
    g_autoptr(GError)  error = NULL;
    GString     *path;
    gint64       limit;
    const gchar *types;
    const gchar *smart;
    JsonNode    *resp;

    limit = get_int_param(self, event_name, params, "limit", 25);
    types = get_string_param(self, event_name, params, "types");
    smart = get_string_param(self, event_name, params, "smart_detect_types");

    path = g_string_new(NULL);
    g_string_printf(path, "events?limit=%ld", (long)limit);

    if (types != NULL && *types != '\0')
        g_string_append_printf(path, "&type=%s", types);
    if (smart != NULL && *smart != '\0')
        g_string_append_printf(path, "&smartDetectTypes=%s", smart);

    url = pod_unifi_build_protect_url(self, path->str);
    g_string_free(path, TRUE);

    resp = pod_unifi_api_get(self, url, &error);

    if (resp == NULL)
    {
        if (error != NULL)
            g_warning("UniFi: list_protect_events failed: %s", error->message);
        return FALSE;
    }

    if (result != NULL)
        *result = json_node_to_result(resp);

    json_node_unref(resp);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: set_recording_mode                                         */
/* ------------------------------------------------------------------ */

static gboolean
handle_set_recording_mode(PodUnifiModule  *self,
                          const gchar     *event_name,
                          GVariant        *params,
                          GVariant       **result)
{
    g_autofree gchar  *url = NULL;
    g_autofree gchar  *path = NULL;
    g_autoptr(GError)  error = NULL;
    const gchar *camera_id;
    const gchar *mode;
    JsonNode    *body_node;
    JsonObject  *body_obj;
    JsonObject  *channels_obj;
    JsonArray   *channels_arr;
    JsonNode    *resp;

    camera_id = get_string_param(self, event_name, params, "camera_id");
    mode      = get_string_param(self, event_name, params, "mode");

    if (camera_id == NULL || mode == NULL)
    {
        g_warning("UniFi: set_recording_mode requires 'camera_id' "
                  "and 'mode' parameters");
        return FALSE;
    }

    /* Validate mode */
    if (g_strcmp0(mode, "always") != 0 &&
        g_strcmp0(mode, "motion") != 0 &&
        g_strcmp0(mode, "never") != 0)
    {
        g_warning("UniFi: set_recording_mode: invalid mode '%s' "
                  "(must be always, motion, or never)", mode);
        return FALSE;
    }

    path = g_strdup_printf("cameras/%s", camera_id);
    url = pod_unifi_build_protect_url(self, path);

    /*
     * Protect API expects:
     * PATCH /cameras/{id}
     * { "channels": [{ "recordingMode": "always"|"motion"|"never" }] }
     *
     * We set the recording mode on the first (default) channel.
     */
    channels_obj = json_object_new();
    json_object_set_string_member(channels_obj, "recordingMode", mode);

    channels_arr = json_array_new();
    json_array_add_object_element(channels_arr, channels_obj);

    body_obj = json_object_new();
    json_object_set_array_member(body_obj, "channels", channels_arr);

    body_node = json_node_new(JSON_NODE_OBJECT);
    json_node_set_object(body_node, body_obj);
    json_object_unref(body_obj);

    resp = pod_unifi_api_patch(self, url, body_node, &error);
    json_node_unref(body_node);

    if (resp == NULL)
    {
        if (error != NULL)
            g_warning("UniFi: set_recording_mode failed: %s", error->message);
        return FALSE;
    }

    if (result != NULL)
        *result = json_node_to_result(resp);

    json_node_unref(resp);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_unifi_module_handle_event(PodEventHandler  *handler,
                              const gchar      *event_name,
                              GVariant         *event_data,
                              GVariant         *params,
                              GVariant        **result)
{
    PodUnifiModule *self = POD_UNIFI_MODULE(handler);

    (void)event_data;

    if (result != NULL)
        *result = NULL;

    /* Network handlers */
    if (g_strcmp0(event_name, "list_clients") == 0)
        return handle_list_clients(self, event_name, params, result);
    if (g_strcmp0(event_name, "list_devices") == 0)
        return handle_list_devices(self, event_name, params, result);
    if (g_strcmp0(event_name, "get_health") == 0)
        return handle_get_health(self, event_name, params, result);
    if (g_strcmp0(event_name, "block_client") == 0)
        return handle_block_client(self, event_name, params, result);
    if (g_strcmp0(event_name, "unblock_client") == 0)
        return handle_unblock_client(self, event_name, params, result);
    if (g_strcmp0(event_name, "kick_client") == 0)
        return handle_kick_client(self, event_name, params, result);
    if (g_strcmp0(event_name, "restart_device") == 0)
        return handle_restart_device(self, event_name, params, result);
    if (g_strcmp0(event_name, "create_voucher") == 0)
        return handle_create_voucher(self, event_name, params, result);
    if (g_strcmp0(event_name, "run_speedtest") == 0)
        return handle_run_speedtest(self, event_name, params, result);
    if (g_strcmp0(event_name, "get_events") == 0)
        return handle_get_events(self, event_name, params, result);

    /* Protect handlers */
    if (g_strcmp0(event_name, "list_cameras") == 0)
        return handle_list_cameras(self, event_name, params, result);
    if (g_strcmp0(event_name, "get_snapshot") == 0)
        return handle_get_snapshot(self, event_name, params, result);
    if (g_strcmp0(event_name, "list_protect_events") == 0)
        return handle_list_protect_events(self, event_name, params, result);
    if (g_strcmp0(event_name, "set_recording_mode") == 0)
        return handle_set_recording_mode(self, event_name, params, result);

    return FALSE;
}

static const gchar *const *
pod_unifi_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

static const PodHandlerParamInfo *
pod_unifi_module_get_handler_params(PodEventHandler *handler,
                                    const gchar     *handler_name,
                                    guint           *n_params)
{
    /* --- Network --- */

    static const PodHandlerParamInfo block_params[] = {
        { "mac", "string", "Client MAC address", TRUE }
    };
    static const PodHandlerParamInfo unblock_params[] = {
        { "mac", "string", "Client MAC address", TRUE }
    };
    static const PodHandlerParamInfo kick_params[] = {
        { "mac", "string", "Client MAC address", TRUE }
    };
    static const PodHandlerParamInfo restart_params[] = {
        { "mac", "string", "Device MAC address", TRUE }
    };
    static const PodHandlerParamInfo voucher_params[] = {
        { "expire_minutes", "int", "Voucher validity in minutes (default 1440)", FALSE },
        { "count",          "int", "Number of vouchers (default 1)",             FALSE },
        { "quota",          "int", "Uses per voucher (default 1)",               FALSE },
        { "up_kbps",        "int", "Upload speed limit in kbps",                 FALSE },
        { "down_kbps",      "int", "Download speed limit in kbps",               FALSE },
        { "bytes_quota",    "int", "Data transfer limit in bytes",               FALSE }
    };
    static const PodHandlerParamInfo events_params[] = {
        { "limit", "int", "Max events to return (default 50)", FALSE }
    };

    /* --- Protect --- */

    static const PodHandlerParamInfo snapshot_params[] = {
        { "camera_id", "string", "Protect camera ID",         TRUE },
        { "width",     "int",    "Snapshot width in pixels",  FALSE },
        { "height",    "int",    "Snapshot height in pixels", FALSE }
    };
    static const PodHandlerParamInfo protect_events_params[] = {
        { "limit",              "int",    "Max events (default 25)",            FALSE },
        { "types",              "string", "Event type filter (e.g. motion)",    FALSE },
        { "smart_detect_types", "string", "Smart detect type filter",           FALSE }
    };
    static const PodHandlerParamInfo recording_params[] = {
        { "camera_id", "string", "Protect camera ID",                       TRUE },
        { "mode",      "string", "Recording mode: always, motion, or never", TRUE }
    };

    (void)handler;

    /* Network handlers */
    if (g_strcmp0(handler_name, "list_clients") == 0 ||
        g_strcmp0(handler_name, "list_devices") == 0 ||
        g_strcmp0(handler_name, "get_health") == 0 ||
        g_strcmp0(handler_name, "run_speedtest") == 0)
    {
        *n_params = 0;
        return NULL;
    }

    if (g_strcmp0(handler_name, "block_client") == 0)
    {
        *n_params = G_N_ELEMENTS(block_params);
        return block_params;
    }
    if (g_strcmp0(handler_name, "unblock_client") == 0)
    {
        *n_params = G_N_ELEMENTS(unblock_params);
        return unblock_params;
    }
    if (g_strcmp0(handler_name, "kick_client") == 0)
    {
        *n_params = G_N_ELEMENTS(kick_params);
        return kick_params;
    }
    if (g_strcmp0(handler_name, "restart_device") == 0)
    {
        *n_params = G_N_ELEMENTS(restart_params);
        return restart_params;
    }
    if (g_strcmp0(handler_name, "create_voucher") == 0)
    {
        *n_params = G_N_ELEMENTS(voucher_params);
        return voucher_params;
    }
    if (g_strcmp0(handler_name, "get_events") == 0)
    {
        *n_params = G_N_ELEMENTS(events_params);
        return events_params;
    }

    /* Protect handlers */
    if (g_strcmp0(handler_name, "list_cameras") == 0)
    {
        *n_params = 0;
        return NULL;
    }
    if (g_strcmp0(handler_name, "get_snapshot") == 0)
    {
        *n_params = G_N_ELEMENTS(snapshot_params);
        return snapshot_params;
    }
    if (g_strcmp0(handler_name, "list_protect_events") == 0)
    {
        *n_params = G_N_ELEMENTS(protect_events_params);
        return protect_events_params;
    }
    if (g_strcmp0(handler_name, "set_recording_mode") == 0)
    {
        *n_params = G_N_ELEMENTS(recording_params);
        return recording_params;
    }

    *n_params = 0;
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Return field introspection for LSP                                  */
/* ------------------------------------------------------------------ */

static const PodHandlerReturnInfo json_return_fields[] = {
    { "json", "string", "JSON response from UniFi API" }
};

static const PodHandlerReturnInfo *
pod_unifi_module_get_handler_return_fields(PodEventHandler *handler,
                                           const gchar     *handler_name,
                                           guint           *n_fields)
{
    (void)handler;

    /*
     * All handlers return a JSON blob from the UniFi API.
     * The actual structure depends on the specific endpoint.
     */
    if (g_strcmp0(handler_name, "list_clients") == 0 ||
        g_strcmp0(handler_name, "list_devices") == 0 ||
        g_strcmp0(handler_name, "get_health") == 0 ||
        g_strcmp0(handler_name, "block_client") == 0 ||
        g_strcmp0(handler_name, "unblock_client") == 0 ||
        g_strcmp0(handler_name, "kick_client") == 0 ||
        g_strcmp0(handler_name, "restart_device") == 0 ||
        g_strcmp0(handler_name, "create_voucher") == 0 ||
        g_strcmp0(handler_name, "run_speedtest") == 0 ||
        g_strcmp0(handler_name, "get_events") == 0 ||
        g_strcmp0(handler_name, "list_cameras") == 0 ||
        g_strcmp0(handler_name, "get_snapshot") == 0 ||
        g_strcmp0(handler_name, "list_protect_events") == 0 ||
        g_strcmp0(handler_name, "set_recording_mode") == 0)
    {
        *n_fields = G_N_ELEMENTS(json_return_fields);
        return json_return_fields;
    }

    *n_fields = 0;
    return NULL;
}

void
pod_unifi_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event               = pod_unifi_module_handle_event;
    iface->get_supported_handlers     = pod_unifi_module_get_supported_handlers;
    iface->get_handler_params         = pod_unifi_module_get_handler_params;
    iface->get_handler_return_fields  = pod_unifi_module_get_handler_return_fields;
}
