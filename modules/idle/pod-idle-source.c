/*
 * pod-idle-source.c - Idle PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Emits idle/active (Mutter IdleMonitor, polled), lock/unlock (GNOME
 * ScreenSaver), and suspend/resume (systemd-logind PrepareForSleep).
 */

#include <podomation.h>
#include <string.h>

#include "pod-idle-private.h"

static const gchar *const supported_events[] = {
    "on_idle",
    "on_active",
    "on_lock",
    "on_unlock",
    "on_suspend",
    "on_resume",
    NULL
};

/* Forward declarations */
static GVariant *idle_event_data(PodIdleModule *self);
static void idle_emit_thresholds(PodIdleModule *self, gint old_s, gint new_s);
static void idle_apply(PodIdleModule *self, gint cur, gboolean emit);
static void idle_on_ss_signal(GDBusProxy *proxy, const gchar *sender,
                              const gchar *signal_name, GVariant *params,
                              gpointer user_data);
static void idle_on_login_signal(GDBusProxy *proxy, const gchar *sender,
                                 const gchar *signal_name, GVariant *params,
                                 gpointer user_data);

/* ------------------------------------------------------------------ */
/* Emission                                                           */
/* ------------------------------------------------------------------ */

static GVariant *
idle_event_data(PodIdleModule *self)
{
    GVariantBuilder b;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "idle_seconds",
                          g_variant_new_int32(self->idle_seconds >= 0
                                                  ? self->idle_seconds : 0));
    g_variant_builder_add(&b, "{sv}", "locked",
                          pod_variant_new_string_lossy(self->locked ? "true" : "false"));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* Emit on_idle(K) for each integer second K newly crossed upward. */
static void
idle_emit_thresholds(PodIdleModule *self, gint old_s, gint new_s)
{
    gint k;

    if (old_s < 0 || new_s <= old_s)
        return;

    for (k = old_s + 1; k <= new_s; k++)
    {
        gchar    *name = g_strdup_printf("on_idle(%d)", k);
        GVariant *d    = idle_event_data(self);

        g_signal_emit_by_name(self, "event-fired", name, d);
        g_variant_unref(d);
        g_free(name);
    }
}

static void
idle_apply(PodIdleModule *self, gint cur, gboolean emit)
{
    gint     old = self->idle_seconds;
    gboolean had = self->have_state;

    self->idle_seconds = cur;
    self->have_state   = TRUE;

    if (!emit || !had)
        return;

    if (cur > old)
    {
        /* Cap pathological jumps (e.g. clock skew after resume). */
        if (cur - old <= IDLE_JUMP_CAP_S)
            idle_emit_thresholds(self, old, cur);
    }
    else if (cur < old)
    {
        GVariant *d = idle_event_data(self);
        g_signal_emit_by_name(self, "event-fired", "on_active", d);
        g_variant_unref(d);
    }
}

/* ------------------------------------------------------------------ */
/* D-Bus signal callbacks                                             */
/* ------------------------------------------------------------------ */

static void
idle_on_ss_signal(GDBusProxy *proxy, const gchar *sender,
                  const gchar *signal_name, GVariant *params,
                  gpointer user_data)
{
    PodIdleModule *self = POD_IDLE_MODULE(user_data);
    gboolean       active;
    GVariant      *d;

    (void)proxy;
    (void)sender;

    if (g_strcmp0(signal_name, "ActiveChanged") != 0)
        return;

    g_variant_get(params, "(b)", &active);
    self->locked    = active;
    self->have_lock = TRUE;

    d = idle_event_data(self);
    g_signal_emit_by_name(self, "event-fired",
                          active ? "on_lock" : "on_unlock", d);
    g_variant_unref(d);
}

static void
idle_on_login_signal(GDBusProxy *proxy, const gchar *sender,
                     const gchar *signal_name, GVariant *params,
                     gpointer user_data)
{
    PodIdleModule *self = POD_IDLE_MODULE(user_data);
    gboolean       start;
    GVariant      *d;

    (void)proxy;
    (void)sender;

    if (g_strcmp0(signal_name, "PrepareForSleep") != 0)
        return;

    g_variant_get(params, "(b)", &start);
    d = idle_event_data(self);
    g_signal_emit_by_name(self, "event-fired",
                          start ? "on_suspend" : "on_resume", d);
    g_variant_unref(d);
}

static gboolean
idle_poll_cb(gpointer user_data)
{
    PodIdleModule *self = POD_IDLE_MODULE(user_data);
    gint           s;

    if (!self->monitoring)
        return G_SOURCE_REMOVE;

    s = pod_idle_get_seconds(self);
    if (s >= 0)
        idle_apply(self, s, TRUE);

    return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_idle_module_start(PodEventSource  *source,
                      GMainContext    *context,
                      GError         **error)
{
    PodIdleModule *self = POD_IDLE_MODULE(source);
    gint           s;

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;

    /* ScreenSaver (lock/unlock) -- session bus. */
    self->ss_proxy = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SESSION, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL,
        SS_NAME, SS_PATH, SS_IFACE, NULL, NULL);
    if (self->ss_proxy != NULL)
    {
        GVariant *r = g_dbus_proxy_call_sync(self->ss_proxy, "GetActive", NULL,
                                             G_DBUS_CALL_FLAGS_NONE, -1,
                                             NULL, NULL);
        if (r != NULL)
        {
            gboolean a = FALSE;
            g_variant_get(r, "(b)", &a);
            self->locked    = a;
            self->have_lock = TRUE;
            g_variant_unref(r);
        }
        g_signal_connect(self->ss_proxy, "g-signal",
                         G_CALLBACK(idle_on_ss_signal), self);
    }

    /* logind (suspend/resume) -- system bus. */
    self->login_proxy = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL,
        LOGIN1_NAME, LOGIN1_PATH, LOGIN1_IFACE, NULL, NULL);
    if (self->login_proxy != NULL)
        g_signal_connect(self->login_proxy, "g-signal",
                         G_CALLBACK(idle_on_login_signal), self);

    /* Idle baseline (creates the Mutter proxy), no emit. */
    s = pod_idle_get_seconds(self);
    idle_apply(self, s >= 0 ? s : 0, FALSE);

    self->poll_source = g_timeout_source_new_seconds(self->poll_interval);
    g_source_set_callback(self->poll_source, idle_poll_cb, self, NULL);
    g_source_attach(self->poll_source,
                    context != NULL ? context : g_main_context_default());

    self->monitoring = TRUE;
    g_message("Idle: monitoring (idle=%s lock=%s sleep=%s)",
              self->idle_proxy != NULL ? "yes" : "no",
              self->ss_proxy != NULL ? "yes" : "no",
              self->login_proxy != NULL ? "yes" : "no");
    return TRUE;
}

static void
pod_idle_module_stop(PodEventSource *source)
{
    PodIdleModule *self = POD_IDLE_MODULE(source);

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;

    if (self->poll_source != NULL)
    {
        g_source_destroy(self->poll_source);
        g_source_unref(self->poll_source);
        self->poll_source = NULL;
    }

    if (self->ss_proxy != NULL)
        g_signal_handlers_disconnect_by_func(
            self->ss_proxy, G_CALLBACK(idle_on_ss_signal), self);
    if (self->login_proxy != NULL)
        g_signal_handlers_disconnect_by_func(
            self->login_proxy, G_CALLBACK(idle_on_login_signal), self);

    g_message("Idle: stopped monitoring");
}

static PodEventKind
pod_idle_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_IDLE;
}

static const gchar *const *
pod_idle_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static const PodEventDataFieldInfo *
pod_idle_module_get_event_data_fields(PodEventSource *source,
                                      const gchar    *event_name,
                                      guint          *n_fields)
{
    static const PodEventDataFieldInfo fields[] = {
        { "idle_seconds", "integer", "Seconds the session has been idle" },
        { "locked",       "string",  "\"true\" when the screen is locked" }
    };

    (void)source;
    (void)event_name;
    *n_fields = G_N_ELEMENTS(fields);
    return fields;
}

void
pod_idle_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_idle_module_start;
    iface->stop                  = pod_idle_module_stop;
    iface->get_event_kind        = pod_idle_module_get_event_kind;
    iface->get_supported_events  = pod_idle_module_get_supported_events;
    iface->get_event_data_fields = pod_idle_module_get_event_data_fields;
}
