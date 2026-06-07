/*
 * pod-notifications-source.c - Notifications PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Becomes a D-Bus monitor and emits on_notification for each observed
 * org.freedesktop.Notifications.Notify call. The filter runs on the GDBus
 * worker thread, so emission is marshalled onto the engine's main context.
 */

#include <podomation.h>
#include <string.h>

#include "pod-notifications-private.h"

static const gchar *const supported_events[] = {
    "on_notification",
    NULL
};

typedef struct
{
    PodNotificationsModule *self;
    GVariant               *data;
} EmitCtx;

static gboolean
notif_emit_idle(gpointer user_data)
{
    EmitCtx *c = user_data;
    g_signal_emit_by_name(c->self, "event-fired", "on_notification", c->data);
    return G_SOURCE_REMOVE;
}

static void
notif_emit_ctx_free(gpointer user_data)
{
    EmitCtx *c = user_data;
    g_variant_unref(c->data);
    g_object_unref(c->self);
    g_free(c);
}

static GDBusMessage *
notif_filter(GDBusConnection *conn, GDBusMessage *message, gboolean incoming,
             gpointer user_data)
{
    PodNotificationsModule *self = POD_NOTIFICATIONS_MODULE(user_data);

    (void)conn;

    if (incoming && message != NULL &&
        g_dbus_message_get_message_type(message) ==
            G_DBUS_MESSAGE_TYPE_METHOD_CALL &&
        g_strcmp0(g_dbus_message_get_member(message), NOTIFY_MEMBER) == 0 &&
        g_strcmp0(g_dbus_message_get_interface(message), NOTIFY_IFACE) == 0)
    {
        GVariant *body = g_dbus_message_get_body(message);
        gchar    *app  = NULL;
        gchar    *sum  = NULL;
        gchar    *txt  = NULL;
        gint      urg  = 1;
        guint32   id   = 0;

        if (pod_notif_extract(body, &app, &sum, &txt, &urg, &id))
        {
            EmitCtx *c = g_new0(EmitCtx, 1);
            c->self = g_object_ref(self);
            c->data = pod_notif_build_data(app, sum, txt, urg, id);
            g_main_context_invoke_full(self->context, G_PRIORITY_DEFAULT,
                                       notif_emit_idle, c, notif_emit_ctx_free);
        }
        g_free(app);
        g_free(sum);
        g_free(txt);
    }
    return message;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_notifications_module_start(PodEventSource  *source,
                               GMainContext    *context,
                               GError         **error)
{
    PodNotificationsModule *self = POD_NOTIFICATIONS_MODULE(source);
    gchar                  *addr;
    GVariantBuilder         rules;
    GVariant               *ret;
    GError                 *local = NULL;

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;

    addr = g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    if (addr == NULL)
    {
        g_message("Notifications: no session bus; source idle");
        self->monitoring = TRUE;
        return TRUE;
    }

    self->monitor_conn = g_dbus_connection_new_for_address_sync(
        addr,
        G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
            G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
        NULL, NULL, &local);
    g_free(addr);

    if (self->monitor_conn == NULL)
    {
        g_message("Notifications: could not open monitor connection: %s",
                  local != NULL ? local->message : "unknown");
        g_clear_error(&local);
        self->monitoring = TRUE;
        return TRUE;
    }

    g_variant_builder_init(&rules, G_VARIANT_TYPE("as"));
    g_variant_builder_add(&rules, "s",
        "type='method_call',interface='" NOTIFY_IFACE
        "',member='" NOTIFY_MEMBER "'");

    ret = g_dbus_connection_call_sync(
        self->monitor_conn, "org.freedesktop.DBus", "/org/freedesktop/DBus",
        "org.freedesktop.DBus.Monitoring", "BecomeMonitor",
        g_variant_new("(asu)", &rules, 0), NULL, G_DBUS_CALL_FLAGS_NONE,
        -1, NULL, &local);
    if (ret == NULL)
    {
        g_message("Notifications: BecomeMonitor refused (%s); source idle",
                  local != NULL ? local->message : "unknown");
        g_clear_error(&local);
        g_clear_object(&self->monitor_conn);
        self->monitoring = TRUE;
        return TRUE;
    }
    g_variant_unref(ret);

    self->filter_id = g_dbus_connection_add_filter(self->monitor_conn,
                                                   notif_filter, self, NULL);
    self->monitoring = TRUE;
    g_message("Notifications: monitoring desktop notifications");
    return TRUE;
}

static void
pod_notifications_module_stop(PodEventSource *source)
{
    PodNotificationsModule *self = POD_NOTIFICATIONS_MODULE(source);

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;

    if (self->monitor_conn != NULL && self->filter_id != 0)
    {
        g_dbus_connection_remove_filter(self->monitor_conn, self->filter_id);
        self->filter_id = 0;
    }
    if (self->monitor_conn != NULL)
    {
        g_dbus_connection_close_sync(self->monitor_conn, NULL, NULL);
        g_clear_object(&self->monitor_conn);
    }
    g_message("Notifications: stopped monitoring");
}

static PodEventKind
pod_notifications_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_NOTIFICATION;
}

static const gchar *const *
pod_notifications_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static const PodEventDataFieldInfo *
pod_notifications_module_get_event_data_fields(PodEventSource *source,
                                               const gchar    *event_name,
                                               guint          *n_fields)
{
    static const PodEventDataFieldInfo fields[] = {
        { "app",     "string",  "Originating application name" },
        { "summary", "string",  "Notification summary / title" },
        { "body",    "string",  "Notification body text" },
        { "urgency", "string",  "low | normal | critical" },
        { "id",      "integer", "Replaces-id of the notification" }
    };
    (void)source;
    (void)event_name;
    *n_fields = G_N_ELEMENTS(fields);
    return fields;
}

void
pod_notifications_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_notifications_module_start;
    iface->stop                  = pod_notifications_module_stop;
    iface->get_event_kind        = pod_notifications_module_get_event_kind;
    iface->get_supported_events  = pod_notifications_module_get_supported_events;
    iface->get_event_data_fields = pod_notifications_module_get_event_data_fields;
}
