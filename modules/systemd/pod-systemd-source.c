/*
 * pod-systemd-source.c - systemd PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Watches configured units' ActiveState and observes job completions.
 */

#include <podomation.h>
#include <string.h>

#include "pod-systemd-private.h"

static const gchar *const supported_events[] = {
    "on_unit_active",
    "on_unit_inactive",
    "on_unit_failed",
    "on_job_done",
    NULL
};

static gchar *
sd_proxy_str(GDBusProxy *p, const gchar *key)
{
    GVariant *v = g_dbus_proxy_get_cached_property(p, key);
    gchar    *r = NULL;
    if (v != NULL)
    {
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
            r = g_variant_dup_string(v, NULL);
        g_variant_unref(v);
    }
    return r;
}

static GVariant *
sd_unit_data(const gchar *unit, const gchar *state, const gchar *sub,
             const gchar *result)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "unit",
                          pod_variant_new_string_lossy(unit != NULL ? unit : ""));
    g_variant_builder_add(&b, "{sv}", "active_state",
                          pod_variant_new_string_lossy(state != NULL ? state : ""));
    g_variant_builder_add(&b, "{sv}", "sub_state",
                          pod_variant_new_string_lossy(sub != NULL ? sub : ""));
    g_variant_builder_add(&b, "{sv}", "result",
                          pod_variant_new_string_lossy(result != NULL ? result : ""));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

static void
sd_emit_unit(PodSystemdModule *self, const gchar *base, SdUnit *u)
{
    GVariant *d = sd_unit_data(u->name, u->active_state, "", "");
    gchar    *pn = g_strdup_printf("%s(%s)", base, u->name);
    g_signal_emit_by_name(self, "event-fired", base, d);
    g_signal_emit_by_name(self, "event-fired", pn, d);
    g_variant_unref(d);
    g_free(pn);
}

/* State machine for one watched unit. */
static void
sd_apply_unit(PodSystemdModule *self, SdUnit *u, const gchar *new_state,
              gboolean emit)
{
    gchar   *old     = u->active_state;   /* take ownership */
    gboolean changed = (g_strcmp0(old, new_state) != 0);

    u->active_state = g_strdup(new_state);

    if (emit && old != NULL && changed)
    {
        if (g_strcmp0(new_state, "active") == 0)
            sd_emit_unit(self, "on_unit_active", u);
        else if (g_strcmp0(new_state, "failed") == 0)
            sd_emit_unit(self, "on_unit_failed", u);
        else if (g_strcmp0(new_state, "inactive") == 0)
            sd_emit_unit(self, "on_unit_inactive", u);
    }
    g_free(old);
}

static GBusType
sd_bus_type(PodSystemdModule *self)
{
    return self->use_user_bus ? G_BUS_TYPE_SESSION : G_BUS_TYPE_SYSTEM;
}

static SdUnit *
sd_find_by_proxy(PodSystemdModule *self, GDBusProxy *proxy)
{
    GHashTableIter it;
    gpointer       val;
    g_hash_table_iter_init(&it, self->units);
    while (g_hash_table_iter_next(&it, NULL, &val))
        if (((SdUnit *)val)->proxy == proxy)
            return val;
    return NULL;
}

static void
sd_on_unit_props(GDBusProxy *proxy, GVariant *changed,
                 const gchar *const *invalidated, gpointer user_data)
{
    PodSystemdModule *self = POD_SYSTEMD_MODULE(user_data);
    SdUnit           *u    = sd_find_by_proxy(self, proxy);
    gchar            *state;

    (void)changed;
    (void)invalidated;

    if (u == NULL)
        return;
    state = sd_proxy_str(proxy, "ActiveState");
    sd_apply_unit(self, u, state != NULL ? state : "", TRUE);
    g_free(state);
}

static void
sd_make_unit(PodSystemdModule *self, const gchar *name)
{
    SdUnit   *u;
    GVariant *ret;
    const gchar *path = NULL;
    gchar    *state;

    if (g_hash_table_contains(self->units, name))
        return;

    ret = g_dbus_proxy_call_sync(self->manager, "LoadUnit",
                                 g_variant_new("(s)", name),
                                 G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
    if (ret == NULL)
        return;
    g_variant_get(ret, "(&o)", &path);

    u = g_new0(SdUnit, 1);
    u->name = g_strdup(name);
    u->path = g_strdup(path);
    u->proxy = g_dbus_proxy_new_for_bus_sync(
        sd_bus_type(self), G_DBUS_PROXY_FLAGS_NONE, NULL,
        SD_NAME, u->path, SD_UNIT_IFACE, NULL, NULL);
    g_variant_unref(ret);

    if (u->proxy != NULL)
    {
        state = sd_proxy_str(u->proxy, "ActiveState");
        sd_apply_unit(self, u, state != NULL ? state : "inactive", FALSE);
        g_free(state);
        u->props_id = g_signal_connect(u->proxy, "g-properties-changed",
                                       G_CALLBACK(sd_on_unit_props), self);
    }
    g_hash_table_insert(self->units, g_strdup(name), u);
}

static void
sd_on_job_removed(GDBusConnection *conn, const gchar *sender,
                  const gchar *path, const gchar *iface, const gchar *signal,
                  GVariant *params, gpointer user_data)
{
    PodSystemdModule *self = POD_SYSTEMD_MODULE(user_data);
    guint32           id;
    const gchar      *job = NULL;
    const gchar      *unit = NULL;
    const gchar      *result = NULL;
    GVariant         *d;

    (void)conn; (void)sender; (void)path; (void)iface; (void)signal;

    g_variant_get(params, "(u&o&s&s)", &id, &job, &unit, &result);
    d = sd_unit_data(unit, "", "", result);
    g_signal_emit_by_name(self, "event-fired", "on_job_done", d);
    g_variant_unref(d);
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_systemd_module_start(PodEventSource  *source,
                         GMainContext    *context,
                         GError         **error)
{
    PodSystemdModule *self = POD_SYSTEMD_MODULE(source);
    GVariant         *ret;
    gchar           **units;
    guint             i;

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;
    self->manager = g_dbus_proxy_new_for_bus_sync(
        sd_bus_type(self), G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL,
        SD_NAME, SD_PATH, SD_MANAGER_IFACE, NULL, NULL);

    if (self->manager == NULL)
    {
        g_message("Systemd: systemd1 unavailable; source idle");
        self->monitoring = TRUE;
        return TRUE;
    }

    ret = g_dbus_proxy_call_sync(self->manager, "Subscribe", NULL,
                                 G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
    if (ret != NULL)
        g_variant_unref(ret);

    units = g_strsplit(self->units_csv != NULL ? self->units_csv : "", ",", -1);
    for (i = 0; units[i] != NULL; i++)
    {
        gchar *name = g_strstrip(units[i]);
        if (name[0] != '\0')
            sd_make_unit(self, name);
    }
    g_strfreev(units);

    self->job_sub = g_dbus_connection_signal_subscribe(
        g_dbus_proxy_get_connection(self->manager), SD_NAME, SD_MANAGER_IFACE,
        "JobRemoved", SD_PATH, NULL, G_DBUS_SIGNAL_FLAGS_NONE,
        sd_on_job_removed, self, NULL);

    self->monitoring = TRUE;
    g_message("Systemd: monitoring (%u unit(s))",
              g_hash_table_size(self->units));
    return TRUE;
}

static void
pod_systemd_module_stop(PodEventSource *source)
{
    PodSystemdModule *self = POD_SYSTEMD_MODULE(source);

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;
    if (self->job_sub != 0 && self->manager != NULL)
    {
        g_dbus_connection_signal_unsubscribe(
            g_dbus_proxy_get_connection(self->manager), self->job_sub);
        self->job_sub = 0;
    }
    g_hash_table_remove_all(self->units);
    g_message("Systemd: stopped monitoring");
}

static PodEventKind
pod_systemd_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_SYSTEMD;
}

static const gchar *const *
pod_systemd_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static const PodEventDataFieldInfo *
pod_systemd_module_get_event_data_fields(PodEventSource *source,
                                         const gchar    *event_name,
                                         guint          *n_fields)
{
    static const PodEventDataFieldInfo fields[] = {
        { "unit",         "string", "Unit name" },
        { "active_state", "string", "active|inactive|failed|..." },
        { "sub_state",    "string", "Unit sub-state" },
        { "result",       "string", "Job result (for on_job_done)" }
    };
    (void)source;
    (void)event_name;
    *n_fields = G_N_ELEMENTS(fields);
    return fields;
}

void
pod_systemd_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_systemd_module_start;
    iface->stop                  = pod_systemd_module_stop;
    iface->get_event_kind        = pod_systemd_module_get_event_kind;
    iface->get_supported_events  = pod_systemd_module_get_supported_events;
    iface->get_event_data_fields = pod_systemd_module_get_event_data_fields;
}
