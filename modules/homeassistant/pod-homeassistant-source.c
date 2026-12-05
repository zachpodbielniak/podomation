/*
 * pod-homeassistant-source.c - Home Assistant WebSocket event source
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Connects to Home Assistant's WebSocket API, authenticates with a
 * long-lived access token, subscribes to events, and emits them as
 * podomation events.
 *
 * HA WebSocket protocol:
 *   1. Connect to ws://host:8123/api/websocket
 *   2. Receive {"type": "auth_required"}
 *   3. Send {"type": "auth", "access_token": "..."}
 *   4. Receive {"type": "auth_ok"}
 *   5. Send {"id": N, "type": "subscribe_events", "event_type": "..."}
 *   6. Receive {"id": N, "type": "event", "event": {...}}
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-homeassistant-private.h"

/* --- Supported events --- */

static const gchar *source_events[] = {
    "on_state_changed",
    "on_call_service",
    "on_automation_triggered",
    "on_script_started",
    "on_timer_finished",
    "on_device_tracker",
    "on_scene_activated",
    "on_tag_scanned",
    "on_event",            /* catch-all for any HA event */
    "on_connected",
    "on_disconnected",
    NULL
};

/* Forward declarations */
static void on_ws_message(SoupWebsocketConnection *ws,
                          SoupWebsocketDataType    type,
                          GBytes                  *message,
                          gpointer                 user_data);
static void on_ws_closed (SoupWebsocketConnection *ws,
                          gpointer                 user_data);
static void on_ws_error  (SoupWebsocketConnection *ws,
                          GError                  *error,
                          gpointer                 user_data);
static void ha_connect   (PodHomeassistantModule  *self);

static gboolean
ha_reconnect_timer_cb(gpointer user_data)
{
    /*
     * ha_connect() drops the reference this one-shot left behind; the
     * source destroys itself by returning G_SOURCE_REMOVE. Safe from
     * inside the source's own callback -- the context holds its own
     * reference for the dispatch.
     */
    ha_connect(POD_HOMEASSISTANT_MODULE(user_data));
    return G_SOURCE_REMOVE;
}

/*
 * Schedules the single reconnect one-shot, on the context start() was
 * handed rather than the global default g_timeout_add_seconds() picks.
 *
 * Both callers are WebSocket callbacks with no context of their own, so
 * a stored field is the only thing there is to read. Under an embedded
 * engine -- where start() is given the context the application pushed
 * -- the timer went onto a loop nobody runs, so a Home Assistant
 * connection that dropped, or one that never came up, was never retried
 * and the module went on reporting itself as listening. The paired
 * g_source_remove() searched that same default context, so stop() could
 * not have cancelled it either.
 *
 * One attach site for two callers on purpose: the previous shape was
 * the same eight lines twice, and only the log line differed.
 */
static void
ha_schedule_reconnect(PodHomeassistantModule *self,
                      const gchar            *what)
{
    if (!self->auto_reconnect || !self->listening)
        return;

    if (self->reconnect_source != NULL)
        return;

    g_message("homeassistant: %s in %us...", what,
              self->reconnect_interval_s);

    self->reconnect_source = pod_timeout_source_attach_seconds(
        self->context,
        self->reconnect_interval_s,
        ha_reconnect_timer_cb,
        self);
}

/* --- Build event data GVariant from HA event JSON --- */

GVariant *
json_object_to_variant(JsonObject *obj)
{
    GVariantBuilder  builder;
    JsonObjectIter   iter;
    const gchar     *member_name;
    JsonNode        *member_node;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    json_object_iter_init(&iter, obj);
    while (json_object_iter_next(&iter, &member_name, &member_node))
    {
        if (JSON_NODE_HOLDS_VALUE(member_node))
        {
            GType vtype = json_node_get_value_type(member_node);

            if (vtype == G_TYPE_STRING)
            {
                g_variant_builder_add(
                    &builder, "{@sv}", pod_variant_new_string_lossy(member_name),
                    pod_variant_new_string_lossy(
                        json_node_get_string(member_node)));
            }
            else if (vtype == G_TYPE_INT64)
            {
                g_variant_builder_add(
                    &builder, "{@sv}", pod_variant_new_string_lossy(member_name),
                    g_variant_new_int64(
                        json_node_get_int(member_node)));
            }
            else if (vtype == G_TYPE_DOUBLE)
            {
                g_variant_builder_add(
                    &builder, "{@sv}", pod_variant_new_string_lossy(member_name),
                    g_variant_new_double(
                        json_node_get_double(member_node)));
            }
            else if (vtype == G_TYPE_BOOLEAN)
            {
                g_variant_builder_add(
                    &builder, "{@sv}", pod_variant_new_string_lossy(member_name),
                    g_variant_new_boolean(
                        json_node_get_boolean(member_node)));
            }
        }
        else if (JSON_NODE_HOLDS_NULL(member_node))
        {
            g_variant_builder_add(
                &builder, "{@sv}", pod_variant_new_string_lossy(member_name),
                g_variant_new_string("null"));
        }
        else if (JSON_NODE_HOLDS_OBJECT(member_node))
        {
            /* Nested objects become nested a{sv} dicts */
            GVariant *nested;

            nested = json_object_to_variant(
                json_node_get_object(member_node));
            g_variant_builder_add(&builder, "{@sv}", pod_variant_new_string_lossy(member_name), nested);
        }
        else if (JSON_NODE_HOLDS_ARRAY(member_node))
        {
            /* Serialize arrays as JSON strings for simplicity */
            JsonGenerator *gen;
            gchar         *arr_str;

            gen = json_generator_new();
            json_generator_set_root(gen, member_node);
            arr_str = json_generator_to_data(gen, NULL);
            g_variant_builder_add(
                &builder, "{@sv}", pod_variant_new_string_lossy(member_name),
                pod_variant_new_string_lossy(arr_str));
            g_free(arr_str);
            g_object_unref(gen);
        }
    }

    return g_variant_builder_end(&builder);
}

/* --- Map HA event_type to podomation event name --- */

static const gchar *
ha_event_type_to_pod_event(const gchar *event_type)
{
    if (g_strcmp0(event_type, "state_changed") == 0)
        return "on_state_changed";
    if (g_strcmp0(event_type, "call_service") == 0)
        return "on_call_service";
    if (g_strcmp0(event_type, "automation_triggered") == 0)
        return "on_automation_triggered";
    if (g_strcmp0(event_type, "script_started") == 0)
        return "on_script_started";
    if (g_strcmp0(event_type, "timer.finished") == 0)
        return "on_timer_finished";
    if (g_strcmp0(event_type, "device_tracker_new_device") == 0)
        return "on_device_tracker";
    if (g_strcmp0(event_type, "scene.reload") == 0 ||
        g_str_has_prefix(event_type, "scene."))
        return "on_scene_activated";
    if (g_strcmp0(event_type, "tag_scanned") == 0)
        return "on_tag_scanned";

    return "on_event";
}

/* --- Process incoming HA event --- */

static void
ha_process_event(PodHomeassistantModule *self,
                 JsonObject             *event_obj)
{
    const gchar  *event_type;
    const gchar  *pod_event_name;
    JsonObject   *data_obj;
    GVariant     *event_data;
    GVariantBuilder builder;

    event_type = json_object_get_string_member_with_default(
        event_obj, "event_type", "unknown");
    pod_event_name = ha_event_type_to_pod_event(event_type);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    /* Always include the raw event_type */
    g_variant_builder_add(&builder, "{sv}", "event_type",
                          pod_variant_new_string_lossy(event_type));

    /* Include the event data if present */
    if (json_object_has_member(event_obj, "data"))
    {
        JsonNode *data_node;

        data_node = json_object_get_member(event_obj, "data");
        if (JSON_NODE_HOLDS_OBJECT(data_node))
        {
            data_obj = json_node_get_object(data_node);

            /* For state_changed, extract entity_id and states directly */
            if (g_strcmp0(event_type, "state_changed") == 0)
            {
                const gchar *entity_id;

                entity_id = json_object_get_string_member_with_default(
                    data_obj, "entity_id", "");
                g_variant_builder_add(&builder, "{sv}", "entity_id",
                                      pod_variant_new_string_lossy(entity_id));

                if (json_object_has_member(data_obj, "new_state"))
                {
                    JsonObject *new_state;
                    const gchar *state_val;

                    new_state = json_object_get_object_member(
                        data_obj, "new_state");
                    state_val = json_object_get_string_member_with_default(
                        new_state, "state", "");
                    g_variant_builder_add(
                        &builder, "{sv}", "new_state",
                        pod_variant_new_string_lossy(state_val));

                    /* Include attributes as nested dict */
                    if (json_object_has_member(new_state, "attributes"))
                    {
                        JsonObject *attrs;
                        GVariant   *attrs_v;

                        attrs = json_object_get_object_member(
                            new_state, "attributes");
                        attrs_v = json_object_to_variant(attrs);
                        g_variant_builder_add(
                            &builder, "{sv}", "attributes", attrs_v);
                    }

                    /* Update entity cache */
                    {
                        GVariant *cache_entry;

                        cache_entry = json_object_to_variant(new_state);
                        g_hash_table_insert(
                            self->entity_cache,
                            g_strdup(entity_id),
                            g_variant_ref_sink(cache_entry));
                    }
                }

                if (json_object_has_member(data_obj, "old_state"))
                {
                    JsonObject  *old_state;
                    const gchar *old_val;

                    old_state = json_object_get_object_member(
                        data_obj, "old_state");
                    old_val = json_object_get_string_member_with_default(
                        old_state, "state", "");
                    g_variant_builder_add(
                        &builder, "{sv}", "old_state",
                        pod_variant_new_string_lossy(old_val));
                }
            }
            else
            {
                /* For other events, include the full data as nested dict */
                GVariant *data_v;

                data_v = json_object_to_variant(data_obj);
                g_variant_builder_add(&builder, "{sv}", "data", data_v);
            }
        }
    }

    /* Include origin/time_fired if present */
    if (json_object_has_member(event_obj, "origin"))
    {
        g_variant_builder_add(
            &builder, "{sv}", "origin",
            pod_variant_new_string_lossy(
                json_object_get_string_member_with_default(
                    event_obj, "origin", "")));
    }

    if (json_object_has_member(event_obj, "time_fired"))
    {
        g_variant_builder_add(
            &builder, "{sv}", "time_fired",
            pod_variant_new_string_lossy(
                json_object_get_string_member_with_default(
                    event_obj, "time_fired", "")));
    }

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(self, "event-fired", pod_event_name, event_data);
    g_variant_unref(event_data);
}

/* --- WebSocket message handler --- */

static void
on_ws_message(SoupWebsocketConnection *ws,
              SoupWebsocketDataType    type,
              GBytes                  *message,
              gpointer                 user_data)
{
    PodHomeassistantModule *self = POD_HOMEASSISTANT_MODULE(user_data);
    const gchar            *text;
    gsize                   len;
    JsonParser             *parser;
    JsonObject             *root;
    const gchar            *msg_type;

    (void)ws;

    if (type != SOUP_WEBSOCKET_DATA_TEXT)
        return;

    text = g_bytes_get_data(message, &len);

    parser = json_parser_new();
    if (!json_parser_load_from_data(parser, text, (gssize)len, NULL))
    {
        g_warning("homeassistant: failed to parse WebSocket message");
        g_object_unref(parser);
        return;
    }

    root = json_node_get_object(json_parser_get_root(parser));
    msg_type = json_object_get_string_member_with_default(root, "type", "");

    if (g_strcmp0(msg_type, "auth_required") == 0)
    {
        /* Send authentication */
        JsonBuilder *b;
        JsonNode    *auth_msg;

        if (self->access_token == NULL || *self->access_token == '\0')
        {
            g_warning("homeassistant: auth required but no access token set");
            g_object_unref(parser);
            return;
        }

        b = json_builder_new();
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "type");
        json_builder_add_string_value(b, "auth");
        json_builder_set_member_name(b, "access_token");
        json_builder_add_string_value(b, self->access_token);
        json_builder_end_object(b);
        auth_msg = json_builder_get_root(b);
        ha_ws_send_json(self, auth_msg);
        json_node_unref(auth_msg);
        g_object_unref(b);

        g_debug("homeassistant: sent auth message");
    }
    else if (g_strcmp0(msg_type, "auth_ok") == 0)
    {
        GVariant *event_data;

        self->authenticated = TRUE;
        g_message("homeassistant: authenticated successfully");

        /* Subscribe to configured event types */
        if (self->event_filters != NULL)
        {
            guint i;

            for (i = 0; self->event_filters[i] != NULL; i++)
                ha_subscribe_event(self, self->event_filters[i]);
        }
        else
        {
            /* Default: subscribe to state_changed events */
            ha_subscribe_event(self, "state_changed");
        }

        /* Emit on_connected event */
        event_data = g_variant_ref_sink(
            g_variant_new_parsed("{'status': <'connected'>}"));
        g_signal_emit_by_name(self, "event-fired",
                              "on_connected", event_data);
        g_variant_unref(event_data);
    }
    else if (g_strcmp0(msg_type, "auth_invalid") == 0)
    {
        const gchar *reason;

        reason = json_object_get_string_member_with_default(
            root, "message", "unknown");
        g_warning("homeassistant: auth failed: %s", reason);
    }
    else if (g_strcmp0(msg_type, "event") == 0)
    {
        if (json_object_has_member(root, "event"))
        {
            JsonObject *event_obj;

            event_obj = json_object_get_object_member(root, "event");
            ha_process_event(self, event_obj);
        }
    }
    else if (g_strcmp0(msg_type, "result") == 0)
    {
        gboolean success;

        success = json_object_get_boolean_member_with_default(
            root, "success", FALSE);
        if (!success && json_object_has_member(root, "error"))
        {
            JsonObject  *err_obj;
            const gchar *code;
            const gchar *msg;

            err_obj = json_object_get_object_member(root, "error");
            code = json_object_get_string_member_with_default(
                err_obj, "code", "unknown");
            msg = json_object_get_string_member_with_default(
                err_obj, "message", "");
            g_warning("homeassistant: API error [%s]: %s", code, msg);
        }
    }

    g_object_unref(parser);
}

static void
on_ws_closed(SoupWebsocketConnection *ws,
             gpointer                 user_data)
{
    PodHomeassistantModule *self = POD_HOMEASSISTANT_MODULE(user_data);
    GVariant               *event_data;

    (void)ws;

    g_message("homeassistant: WebSocket connection closed");

    self->authenticated = FALSE;
    g_clear_object(&self->ws);
    g_hash_table_remove_all(self->subscriptions);

    /* Emit on_disconnected event */
    event_data = g_variant_ref_sink(
        g_variant_new_parsed("{'status': <'disconnected'>}"));
    g_signal_emit_by_name(self, "event-fired",
                          "on_disconnected", event_data);
    g_variant_unref(event_data);

    /* Schedule reconnect if enabled */
    ha_schedule_reconnect(self, "reconnecting");
}

static void
on_ws_error(SoupWebsocketConnection *ws,
            GError                  *error,
            gpointer                 user_data)
{
    (void)ws;
    (void)user_data;

    g_warning("homeassistant: WebSocket error: %s", error->message);
}

/* --- WebSocket connection callback --- */

static void
on_ws_connected(GObject      *source,
                GAsyncResult *result,
                gpointer      user_data)
{
    PodHomeassistantModule *self = POD_HOMEASSISTANT_MODULE(user_data);
    GError                 *error = NULL;

    self->ws = soup_session_websocket_connect_finish(
        SOUP_SESSION(source), result, &error);

    /*
     * The handshake carries no header credential, but the first frame
     * after it is {"type":"auth","access_token":...}, sent to whatever
     * host the connection ended up on -- so the handshake never follows
     * a redirect either.  A refused one fails as "not a WebSocket";
     * say where it pointed instead.
     */
    if (self->ws == NULL)
    {
        SoupMessage *msg;
        GError      *refusal = NULL;

        msg = soup_session_get_async_result_message(SOUP_SESSION(source),
                                                    result);
        if (msg != NULL && !pod_http_check_redirect(msg, &refusal))
        {
            g_error_free(error);
            error = refusal;
        }
    }

    if (self->ws == NULL)
    {
        g_warning("homeassistant: connection failed: %s", error->message);
        g_error_free(error);

        ha_schedule_reconnect(self, "retrying");
        return;
    }

    g_message("homeassistant: WebSocket connected to %s", self->url);

    g_signal_connect(self->ws, "message",
                     G_CALLBACK(on_ws_message), self);
    g_signal_connect(self->ws, "closed",
                     G_CALLBACK(on_ws_closed), self);
    g_signal_connect(self->ws, "error",
                     G_CALLBACK(on_ws_error), self);
}

/* --- Connect to Home Assistant --- */

static void
ha_connect(PodHomeassistantModule *self)
{
    SoupMessage *msg;
    gchar       *ws_url;

    /*
     * Drops the reference the one-shot that led here left behind. The
     * field used to be assigned 0 with no removal at all, which on the
     * connect path that is *not* a timer callback simply forgot a live
     * timer.
     */
    pod_source_clear(&self->reconnect_source);

    if (self->session == NULL)
        self->session = soup_session_new();

    /* Build WebSocket URL */
    if (g_str_has_suffix(self->url, "/api/websocket"))
        ws_url = g_strdup(self->url);
    else if (g_str_has_suffix(self->url, "/"))
        ws_url = g_strconcat(self->url, "api/websocket", NULL);
    else
        ws_url = g_strconcat(self->url, "/api/websocket", NULL);

    msg = pod_http_message_new("GET", ws_url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(ws_url);

    if (msg == NULL)
    {
        g_warning("homeassistant: invalid URL: %s", self->url);
        return;
    }

    self->msg_id = 0;
    self->authenticated = FALSE;

    soup_session_websocket_connect_async(
        self->session,
        msg,
        NULL,   /* origin */
        NULL,   /* protocols */
        G_PRIORITY_DEFAULT,
        NULL,   /* cancellable */
        on_ws_connected,
        self);

    g_object_unref(msg);
}

/* --- PodEventSource interface --- */

static gboolean
pod_homeassistant_module_start(PodEventSource  *source,
                               GMainContext    *context,
                               GError         **error)
{
    PodHomeassistantModule *self = POD_HOMEASSISTANT_MODULE(source);

    if (self->listening)
        return TRUE;

    if (self->access_token == NULL || *self->access_token == '\0')
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_CONFIG_INVALID,
                            "Home Assistant access_token is required");
        return FALSE;
    }

    self->context   = context;
    self->listening = TRUE;
    ha_connect(self);

    g_message("homeassistant: event source started (url=%s)", self->url);
    return TRUE;
}

static void
pod_homeassistant_module_stop(PodEventSource *source)
{
    PodHomeassistantModule *self = POD_HOMEASSISTANT_MODULE(source);

    if (!self->listening)
        return;

    self->listening = FALSE;

    pod_source_clear(&self->reconnect_source);

    if (self->ws != NULL)
    {
        if (soup_websocket_connection_get_state(self->ws) ==
            SOUP_WEBSOCKET_STATE_OPEN)
        {
            soup_websocket_connection_close(self->ws,
                SOUP_WEBSOCKET_CLOSE_GOING_AWAY, "stopped");
        }
        g_clear_object(&self->ws);
    }

    self->authenticated = FALSE;
    g_hash_table_remove_all(self->subscriptions);

    g_message("homeassistant: event source stopped");
}

static PodEventKind
pod_homeassistant_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_homeassistant_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

/* --- Interface init --- */

void
pod_homeassistant_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_homeassistant_module_start;
    iface->stop                 = pod_homeassistant_module_stop;
    iface->get_event_kind       = pod_homeassistant_module_get_event_kind;
    iface->get_supported_events = pod_homeassistant_module_get_supported_events;
}
