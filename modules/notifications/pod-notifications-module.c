/*
 * pod-notifications-module.c - Notifications module: helpers + GObject
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Observes desktop notifications by becoming a D-Bus monitor on the session
 * bus and watching org.freedesktop.Notifications.Notify calls.
 *
 * Source logic: pod-notifications-source.c
 */

#include <podomation.h>
#include <string.h>

#include "pod-notifications-private.h"

/* ------------------------------------------------------------------ */
/* Notify body parsing                                                */
/* ------------------------------------------------------------------ */

gboolean
pod_notif_extract(GVariant *body, gchar **app, gchar **summary,
                  gchar **text, gint *urgency, guint32 *id)
{
    GVariant    *hints;
    GVariant    *uv;
    const gchar *s_app = NULL;
    const gchar *s_sum = NULL;
    const gchar *s_txt = NULL;
    guint32      rid = 0;
    gint         urg = 1;   /* normal */

    if (body == NULL ||
        !g_variant_is_of_type(body, G_VARIANT_TYPE_TUPLE) ||
        g_variant_n_children(body) < 8)
        return FALSE;

    g_variant_get_child(body, 0, "&s", &s_app);
    g_variant_get_child(body, 1, "u", &rid);
    g_variant_get_child(body, 3, "&s", &s_sum);
    g_variant_get_child(body, 4, "&s", &s_txt);

    hints = g_variant_get_child_value(body, 6);
    if (hints != NULL)
    {
        uv = g_variant_lookup_value(hints, "urgency", NULL);
        if (uv != NULL)
        {
            if (g_variant_is_of_type(uv, G_VARIANT_TYPE_BYTE))
                urg = g_variant_get_byte(uv);
            else if (g_variant_is_of_type(uv, G_VARIANT_TYPE_INT32))
                urg = g_variant_get_int32(uv);
            g_variant_unref(uv);
        }
        g_variant_unref(hints);
    }

    if (app != NULL)     *app = g_strdup(s_app != NULL ? s_app : "");
    if (summary != NULL) *summary = g_strdup(s_sum != NULL ? s_sum : "");
    if (text != NULL)    *text = g_strdup(s_txt != NULL ? s_txt : "");
    if (urgency != NULL) *urgency = urg;
    if (id != NULL)      *id = rid;
    return TRUE;
}

GVariant *
pod_notif_build_data(const gchar *app, const gchar *summary,
                     const gchar *text, gint urgency, guint32 id)
{
    GVariantBuilder b;
    const gchar    *urg = (urgency <= 0) ? "low"
                        : (urgency >= 2) ? "critical" : "normal";

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "app",
                          pod_variant_new_string_lossy(app != NULL ? app : ""));
    g_variant_builder_add(&b, "{sv}", "summary",
                          pod_variant_new_string_lossy(summary != NULL ? summary : ""));
    g_variant_builder_add(&b, "{sv}", "body",
                          pod_variant_new_string_lossy(text != NULL ? text : ""));
    g_variant_builder_add(&b, "{sv}", "urgency", pod_variant_new_string_lossy(urg));
    g_variant_builder_add(&b, "{sv}", "id", g_variant_new_int32((gint)id));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodNotificationsModule, pod_notifications_module,
    POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_notifications_module_event_source_init))

static const gchar *
pod_notifications_module_get_name(PodModule *module)
{
    (void)module;
    return "notifications";
}

static const gchar *
pod_notifications_module_get_description(PodModule *module)
{
    (void)module;
    return "Desktop notification event source "
           "(observes org.freedesktop.Notifications)";
}

static const gchar *
pod_notifications_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  notifications:\n"
        "    enabled: true\n";
}

static const gchar *
pod_notifications_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  notifications:\n"
        "    enabled: true\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new()   Create a notifications source\n"
        "\n"
        "BACKEND\n"
        "  Becomes a D-Bus monitor on the session bus and observes Notify calls\n"
        "  to org.freedesktop.Notifications. Requires the bus to permit\n"
        "  monitoring (the normal case for your own session).\n"
        "\n"
        "EVENTS (source)\n"
        "  on_notification   A desktop notification was posted\n"
        "    Data: app, summary, body, urgency (low|normal|critical), id\n"
        "\n"
        "HANDLERS\n"
        "  (none -- use ntfy/gotify/email to send notifications)\n"
        "\n"
        "EXAMPLES\n"
        "  pod notes = notifications->new();\n"
        "  notes->on_notification\n"
        "      where event->app == \"Slack\"\n"
        "      => ntfy->publish(\"{event->summary}: {event->body}\");\n"
        "  notes->on_notification\n"
        "      where event->urgency == \"critical\"\n"
        "      => log->write_warning(\"!! {event->summary}\");\n"
        "\n"
        "NOTES\n"
        "  - Filter with a where clause on app/summary/body/urgency.\n"
        "  - urgency is the string \"low\", \"normal\", or \"critical\".\n";
}

static gboolean
pod_notifications_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_notifications_module_deactivate(PodModule *module)
{
    PodNotificationsModule *self = POD_NOTIFICATIONS_MODULE(module);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_notifications_module_configure(PodModule *module, gpointer config)
{
    (void)module;
    (void)config;
}

static void
pod_notifications_module_dispose(GObject *object)
{
    PodNotificationsModule *self = POD_NOTIFICATIONS_MODULE(object);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
    g_clear_object(&self->monitor_conn);
    G_OBJECT_CLASS(pod_notifications_module_parent_class)->dispose(object);
}

static void
pod_notifications_module_class_init(PodNotificationsModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->dispose = pod_notifications_module_dispose;

    module_class->get_name           = pod_notifications_module_get_name;
    module_class->get_description    = pod_notifications_module_get_description;
    module_class->get_config_example = pod_notifications_module_get_config_example;
    module_class->get_help           = pod_notifications_module_get_help;
    module_class->activate           = pod_notifications_module_activate;
    module_class->deactivate         = pod_notifications_module_deactivate;
    module_class->configure          = pod_notifications_module_configure;
}

static void
pod_notifications_module_init(PodNotificationsModule *self)
{
    self->monitoring   = FALSE;
    self->context      = NULL;
    self->monitor_conn = NULL;
    self->filter_id    = 0;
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
    return POD_TYPE_NOTIFICATIONS_MODULE;
}
