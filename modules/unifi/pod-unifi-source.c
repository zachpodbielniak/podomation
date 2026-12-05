/*
 * pod-unifi-source.c - UniFi PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Polls the UniFi Network and Protect APIs for events and emits them
 * via the "event-fired" signal.  Events:
 *
 *   Network: on_client_connect, on_client_disconnect, on_device_state,
 *            on_alert, on_speedtest_done
 *   Protect: on_motion, on_ring, on_smart_detect
 */

#include <podomation.h>
#include <string.h>

#include "pod-unifi-private.h"

static const gchar *source_events[] = {
    "on_client_connect",
    "on_client_disconnect",
    "on_device_state",
    "on_alert",
    "on_speedtest_done",
    "on_motion",
    "on_ring",
    "on_smart_detect",
    NULL
};

/* ------------------------------------------------------------------ */
/* Helper: build a{sv} from a JsonObject                               */
/* ------------------------------------------------------------------ */

static GVariant *
json_object_to_variant(JsonObject *obj)
{
    GVariantBuilder  builder;
    GList           *members;
    GList           *l;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    members = json_object_get_members(obj);
    for (l = members; l != NULL; l = l->next)
    {
        const gchar *name;
        JsonNode    *node;

        name = (const gchar *)l->data;
        node = json_object_get_member(obj, name);

        if (json_node_get_value_type(node) == G_TYPE_STRING)
        {
            g_variant_builder_add(&builder, "{@sv}", pod_variant_new_string_lossy(name),
                pod_variant_new_string_lossy(json_node_get_string(node)));
        }
        else if (json_node_get_value_type(node) == G_TYPE_INT64)
        {
            g_variant_builder_add(&builder, "{@sv}", pod_variant_new_string_lossy(name),
                g_variant_new_int64(json_node_get_int(node)));
        }
        else if (json_node_get_value_type(node) == G_TYPE_DOUBLE)
        {
            g_variant_builder_add(&builder, "{@sv}", pod_variant_new_string_lossy(name),
                g_variant_new_double(json_node_get_double(node)));
        }
        else if (json_node_get_value_type(node) == G_TYPE_BOOLEAN)
        {
            g_variant_builder_add(&builder, "{@sv}", pod_variant_new_string_lossy(name),
                g_variant_new_boolean(json_node_get_boolean(node)));
        }
        else
        {
            /* For arrays/objects, serialize to JSON string */
            JsonGenerator *gen;
            gchar         *str;

            gen = json_generator_new();
            json_generator_set_root(gen, node);
            str = json_generator_to_data(gen, NULL);
            g_object_unref(gen);

            g_variant_builder_add(&builder, "{@sv}", pod_variant_new_string_lossy(name),
                pod_variant_new_string_lossy(str));
            g_free(str);
        }
    }
    g_list_free(members);

    return g_variant_builder_end(&builder);
}

/* ------------------------------------------------------------------ */
/* Network event polling                                               */
/* ------------------------------------------------------------------ */

static void
emit_event(PodUnifiModule *self,
           const gchar    *event_name,
           GVariant       *data)
{
    GVariant *ref;

    ref = g_variant_ref_sink(data);
    g_signal_emit_by_name(self, "event-fired", event_name, ref);
    g_variant_unref(ref);
}

static void
poll_network_events(PodUnifiModule *self)
{
    g_autofree gchar *url = NULL;
    g_autoptr(GError)  error = NULL;
    JsonNode    *root;
    JsonObject  *root_obj;
    JsonArray   *data_arr;
    guint        i;
    guint        len;

    url = pod_unifi_build_url(self, "stat/event");
    root = pod_unifi_api_get(self, url, &error);

    if (root == NULL)
    {
        if (error != NULL)
            g_warning("UniFi: network event poll failed: %s", error->message);
        return;
    }

    if (json_node_get_node_type(root) != JSON_NODE_OBJECT)
    {
        json_node_unref(root);
        return;
    }

    root_obj = json_node_get_object(root);
    if (!json_object_has_member(root_obj, "data"))
    {
        json_node_unref(root);
        return;
    }

    data_arr = json_object_get_array_member(root_obj, "data");
    len = json_array_get_length(data_arr);

    for (i = 0; i < len; i++)
    {
        JsonObject  *evt;
        const gchar *key;
        gint64       ts;

        evt = json_array_get_object_element(data_arr, i);
        if (evt == NULL)
            continue;

        /* Skip events we've already seen */
        if (json_object_has_member(evt, "time"))
        {
            ts = json_object_get_int_member(evt, "time");
            if (ts <= self->last_event_ts)
                continue;
            self->last_event_ts = ts;
        }

        key = json_object_has_member(evt, "key")
            ? json_object_get_string_member(evt, "key")
            : "";

        if (g_str_has_prefix(key, "EVT_WU_Connected") ||
            g_str_has_prefix(key, "EVT_LU_Connected") ||
            g_str_has_prefix(key, "EVT_WG_Connected"))
        {
            emit_event(self, "on_client_connect",
                       json_object_to_variant(evt));
        }
        else if (g_str_has_prefix(key, "EVT_WU_Disconnected") ||
                 g_str_has_prefix(key, "EVT_LU_Disconnected") ||
                 g_str_has_prefix(key, "EVT_WG_Disconnected"))
        {
            emit_event(self, "on_client_disconnect",
                       json_object_to_variant(evt));
        }
        else if (g_str_has_prefix(key, "EVT_SW_") ||
                 g_str_has_prefix(key, "EVT_AP_") ||
                 g_str_has_prefix(key, "EVT_GW_"))
        {
            emit_event(self, "on_device_state",
                       json_object_to_variant(evt));
        }
        else if (g_str_has_prefix(key, "EVT_IPS_") ||
                 g_str_has_prefix(key, "EVT_AD_"))
        {
            emit_event(self, "on_alert",
                       json_object_to_variant(evt));
        }
        else if (g_strcmp0(key, "EVT_SpeedTestCompleted") == 0)
        {
            emit_event(self, "on_speedtest_done",
                       json_object_to_variant(evt));
        }
    }

    json_node_unref(root);
}

/* ------------------------------------------------------------------ */
/* Protect event polling                                               */
/* ------------------------------------------------------------------ */

static void
poll_protect_events(PodUnifiModule *self)
{
    g_autofree gchar *url = NULL;
    g_autoptr(GError)  error = NULL;
    JsonNode  *root;
    JsonArray *arr;
    guint      i;
    guint      len;

    url = pod_unifi_build_protect_url(self, "events?limit=25&orderDirection=DESC");
    root = pod_unifi_api_get(self, url, &error);

    if (root == NULL)
    {
        if (error != NULL)
            g_warning("UniFi: protect event poll failed: %s", error->message);
        return;
    }

    if (json_node_get_node_type(root) != JSON_NODE_ARRAY)
    {
        json_node_unref(root);
        return;
    }

    arr = json_node_get_array(root);
    len = json_array_get_length(arr);

    for (i = 0; i < len; i++)
    {
        JsonObject  *evt;
        const gchar *type;
        gint64       ts;

        evt = json_array_get_object_element(arr, i);
        if (evt == NULL)
            continue;

        /* Skip already-seen events by timestamp */
        if (json_object_has_member(evt, "start"))
        {
            ts = json_object_get_int_member(evt, "start");
            if (ts <= self->last_event_ts)
                continue;
            if (ts > self->last_event_ts)
                self->last_event_ts = ts;
        }

        type = json_object_has_member(evt, "type")
             ? json_object_get_string_member(evt, "type")
             : "";

        if (g_strcmp0(type, "motion") == 0)
        {
            emit_event(self, "on_motion",
                       json_object_to_variant(evt));
        }
        else if (g_strcmp0(type, "ring") == 0)
        {
            emit_event(self, "on_ring",
                       json_object_to_variant(evt));
        }
        else if (g_strcmp0(type, "smartDetectZone") == 0 ||
                 g_strcmp0(type, "smartDetectLine") == 0)
        {
            emit_event(self, "on_smart_detect",
                       json_object_to_variant(evt));
        }
    }

    json_node_unref(root);
}

/* ------------------------------------------------------------------ */
/* Poll timer callback                                                 */
/* ------------------------------------------------------------------ */

static gboolean
poll_timer_cb(gpointer user_data)
{
    PodUnifiModule *self = POD_UNIFI_MODULE(user_data);

    if (!self->running)
        return G_SOURCE_REMOVE;

    poll_network_events(self);
    poll_protect_events(self);

    return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* Event data field introspection for LSP                              */
/* ------------------------------------------------------------------ */

static const PodEventDataFieldInfo client_connect_fields[] = {
    { "mac",       "string",  "Client MAC address" },
    { "ip",        "string",  "Client IP address" },
    { "hostname",  "string",  "Client hostname" },
    { "essid",     "string",  "SSID connected to (wireless)" },
    { "network",   "string",  "Network name" },
    { "is_wired",  "boolean", "TRUE if wired connection" },
    { "key",       "string",  "UniFi event key" },
    { "time",      "integer", "Event timestamp (epoch ms)" }
};

static const PodEventDataFieldInfo client_disconnect_fields[] = {
    { "mac",       "string",  "Client MAC address" },
    { "ip",        "string",  "Client IP address" },
    { "hostname",  "string",  "Client hostname" },
    { "key",       "string",  "UniFi event key" },
    { "time",      "integer", "Event timestamp (epoch ms)" }
};

static const PodEventDataFieldInfo device_state_fields[] = {
    { "mac",       "string",  "Device MAC address" },
    { "name",      "string",  "Device name" },
    { "model",     "string",  "Device model" },
    { "state",     "string",  "Device state" },
    { "version",   "string",  "Firmware version" },
    { "key",       "string",  "UniFi event key" },
    { "time",      "integer", "Event timestamp (epoch ms)" }
};

static const PodEventDataFieldInfo alert_fields[] = {
    { "type",       "string",  "Alert type" },
    { "msg",        "string",  "Alert message" },
    { "datetime",   "string",  "Alert datetime" },
    { "device_mac", "string",  "Related device MAC" },
    { "key",        "string",  "UniFi event key" },
    { "time",       "integer", "Event timestamp (epoch ms)" }
};

static const PodEventDataFieldInfo speedtest_fields[] = {
    { "download_mbps", "double",  "Download speed in Mbps" },
    { "upload_mbps",   "double",  "Upload speed in Mbps" },
    { "latency_ms",    "integer", "Latency in milliseconds" },
    { "key",           "string",  "UniFi event key" },
    { "time",          "integer", "Event timestamp (epoch ms)" }
};

static const PodEventDataFieldInfo motion_fields[] = {
    { "camera_id",   "string",  "Protect camera ID" },
    { "camera_name", "string",  "Camera display name" },
    { "score",       "integer", "Detection confidence score" },
    { "start",       "integer", "Event start timestamp (epoch ms)" },
    { "end",         "integer", "Event end timestamp (epoch ms)" },
    { "type",        "string",  "Event type (motion)" }
};

static const PodEventDataFieldInfo ring_fields[] = {
    { "camera_id",   "string",  "Protect camera ID" },
    { "camera_name", "string",  "Camera display name" },
    { "start",       "integer", "Ring timestamp (epoch ms)" },
    { "type",        "string",  "Event type (ring)" }
};

static const PodEventDataFieldInfo smart_detect_fields[] = {
    { "camera_id",   "string",  "Protect camera ID" },
    { "camera_name", "string",  "Camera display name" },
    { "types",       "string",  "Detected object types (JSON array)" },
    { "score",       "integer", "Detection confidence score" },
    { "start",       "integer", "Event start timestamp (epoch ms)" },
    { "end",         "integer", "Event end timestamp (epoch ms)" },
    { "type",        "string",  "Event type (smartDetectZone)" }
};

static const PodEventDataFieldInfo *
pod_unifi_module_get_event_data_fields(PodEventSource *source,
                                       const gchar    *event_name,
                                       guint          *n_fields)
{
    (void)source;

    if (g_strcmp0(event_name, "on_client_connect") == 0)
    {
        *n_fields = G_N_ELEMENTS(client_connect_fields);
        return client_connect_fields;
    }
    if (g_strcmp0(event_name, "on_client_disconnect") == 0)
    {
        *n_fields = G_N_ELEMENTS(client_disconnect_fields);
        return client_disconnect_fields;
    }
    if (g_strcmp0(event_name, "on_device_state") == 0)
    {
        *n_fields = G_N_ELEMENTS(device_state_fields);
        return device_state_fields;
    }
    if (g_strcmp0(event_name, "on_alert") == 0)
    {
        *n_fields = G_N_ELEMENTS(alert_fields);
        return alert_fields;
    }
    if (g_strcmp0(event_name, "on_speedtest_done") == 0)
    {
        *n_fields = G_N_ELEMENTS(speedtest_fields);
        return speedtest_fields;
    }
    if (g_strcmp0(event_name, "on_motion") == 0)
    {
        *n_fields = G_N_ELEMENTS(motion_fields);
        return motion_fields;
    }
    if (g_strcmp0(event_name, "on_ring") == 0)
    {
        *n_fields = G_N_ELEMENTS(ring_fields);
        return ring_fields;
    }
    if (g_strcmp0(event_name, "on_smart_detect") == 0)
    {
        *n_fields = G_N_ELEMENTS(smart_detect_fields);
        return smart_detect_fields;
    }

    *n_fields = 0;
    return NULL;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                            */
/* ------------------------------------------------------------------ */

static gboolean
pod_unifi_module_start(PodEventSource  *source,
                       GMainContext    *context,
                       GError         **error)
{
    PodUnifiModule *self = POD_UNIFI_MODULE(source);

    if (self->running)
        return TRUE;

    /* Ensure we can authenticate */
    if (!pod_unifi_login(self, error))
        return FALSE;

    self->running = TRUE;
    self->context = context;

    /* Set up the poll timer */
    self->poll_source = g_timeout_source_new(self->poll_interval_ms);
    g_source_set_callback(self->poll_source, poll_timer_cb, self, NULL);

    if (context != NULL)
        g_source_attach(self->poll_source, context);
    else
        g_source_attach(self->poll_source, g_main_context_default());

    /* Do an initial poll immediately */
    poll_network_events(self);
    poll_protect_events(self);

    return TRUE;
}

static void
pod_unifi_module_stop(PodEventSource *source)
{
    PodUnifiModule *self = POD_UNIFI_MODULE(source);

    self->running = FALSE;

    if (self->poll_source != NULL)
    {
        g_source_destroy(self->poll_source);
        g_source_unref(self->poll_source);
        self->poll_source = NULL;
    }

    if (self->reconnect_source != NULL)
    {
        g_source_destroy(self->reconnect_source);
        g_source_unref(self->reconnect_source);
        self->reconnect_source = NULL;
    }
}

static PodEventKind
pod_unifi_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar *const *
pod_unifi_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

void
pod_unifi_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                  = pod_unifi_module_start;
    iface->stop                   = pod_unifi_module_stop;
    iface->get_event_kind         = pod_unifi_module_get_event_kind;
    iface->get_supported_events   = pod_unifi_module_get_supported_events;
    iface->get_event_data_fields  = pod_unifi_module_get_event_data_fields;
}
