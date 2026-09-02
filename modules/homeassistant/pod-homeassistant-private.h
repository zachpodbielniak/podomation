/*
 * pod-homeassistant-private.h - Private internals for homeassistant module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

#include "pod-homeassistant-module.h"

/*
 * Home Assistant WebSocket API message IDs are auto-incremented.
 * We track them to correlate responses.
 */
typedef struct _HaPendingCall
{
    guint       id;
    gchar      *type;      /* "call_service", "get_states", etc. */
    GVariant  **result_out; /* where to store the result */
} HaPendingCall;

struct _PodHomeassistantModule
{
    PodModule parent_instance;

    /* Connection config */
    gchar       *url;           /* e.g. "ws://192.168.1.100:8123" */
    gchar       *access_token;
    gboolean     auto_reconnect;
    guint        reconnect_interval_s;

    /* WebSocket state */
    SoupSession       *session;
    SoupWebsocketConnection *ws;
    guint              msg_id;       /* auto-incrementing message ID */
    gboolean           authenticated;
    gboolean           listening;

    /*
     * The context start() was handed, kept because both reconnects are
     * scheduled from WebSocket callbacks that are given no context of
     * their own. Not owned: the engine outlives its modules, and reffing
     * it here would keep the application's context alive past the loop
     * that runs it.
     */
    GMainContext      *context;
    GSource           *reconnect_source;

    /* Event subscription tracking */
    gchar            **event_filters; /* NULL-terminated list of HA event types to subscribe */
    GHashTable        *subscriptions; /* id -> event_type mapping */

    /* Entity state cache for handler queries */
    GHashTable        *entity_cache;  /* entity_id -> GVariant(a{sv}) */
};

/* Interface inits (defined in source/handler .c files) */
void pod_homeassistant_module_event_source_init (PodEventSourceInterface  *iface);
void pod_homeassistant_module_event_handler_init(PodEventHandlerInterface *iface);

/* Shared helpers */
void     ha_ws_send_json  (PodHomeassistantModule *self,
                           JsonNode               *root);
guint    ha_next_msg_id   (PodHomeassistantModule *self);
void     ha_subscribe_event(PodHomeassistantModule *self,
                            const gchar            *event_type);
GVariant *json_object_to_variant(JsonObject *obj);
