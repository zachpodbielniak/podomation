/*
 * pod-sysmon-source.c - sysmon PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Emits on_metrics each poll and edge-triggered threshold crossings.
 */

#include <podomation.h>
#include <math.h>
#include <string.h>

#include "pod-sysmon-private.h"

static const gchar *const supported_events[] = {
    "on_metrics",
    "on_cpu_above",
    "on_memory_below",
    "on_load_above",
    "on_temp_above",
    "on_swap_above",
    NULL
};

static void
sysmon_threshold(PodSysmonModule *self, const gchar *base, gdouble old_v,
                 gdouble new_v, gboolean above, const SysmonSample *s)
{
    gint k;

    if (above)
    {
        gint start = (gint)ceil(old_v);
        gint end   = (gint)floor(new_v);
        if (new_v <= old_v || end - start > 500)
            return;
        for (k = start; k <= end; k++)
            if ((gdouble)k > old_v)
            {
                gchar    *name = g_strdup_printf("%s(%d)", base, k);
                GVariant *d = pod_sysmon_metrics_variant(s);
                g_signal_emit_by_name(self, "event-fired", name, d);
                g_variant_unref(d);
                g_free(name);
            }
    }
    else
    {
        gint start = (gint)floor(old_v);
        gint end   = (gint)ceil(new_v);
        if (new_v >= old_v || start - end > 500)
            return;
        for (k = start; k >= end; k--)
            if ((gdouble)k < old_v)
            {
                gchar    *name = g_strdup_printf("%s(%d)", base, k);
                GVariant *d = pod_sysmon_metrics_variant(s);
                g_signal_emit_by_name(self, "event-fired", name, d);
                g_variant_unref(d);
                g_free(name);
            }
    }
}

static void
sysmon_apply(PodSysmonModule *self, const SysmonSample *s, gboolean emit)
{
    SysmonSample old = self->cur;
    gboolean     had = self->have_state;

    if (emit)
    {
        GVariant *d = pod_sysmon_metrics_variant(s);
        g_signal_emit_by_name(self, "event-fired", "on_metrics", d);
        g_variant_unref(d);
    }

    if (emit && had)
    {
        sysmon_threshold(self, "on_cpu_above", old.cpu, s->cpu, TRUE, s);
        sysmon_threshold(self, "on_memory_below", old.mem_free, s->mem_free,
                         FALSE, s);
        sysmon_threshold(self, "on_load_above", old.load, s->load, TRUE, s);
        sysmon_threshold(self, "on_temp_above", old.temp, s->temp, TRUE, s);
        sysmon_threshold(self, "on_swap_above", old.swap, s->swap, TRUE, s);
    }

    self->cur = *s;
    self->have_state = TRUE;
}

static gboolean
sysmon_poll_cb(gpointer user_data)
{
    PodSysmonModule *self = POD_SYSMON_MODULE(user_data);
    SysmonSample     s;
    if (!self->monitoring)
        return G_SOURCE_REMOVE;
    pod_sysmon_sample(self, &s);
    sysmon_apply(self, &s, TRUE);
    return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_sysmon_module_start(PodEventSource  *source,
                        GMainContext    *context,
                        GError         **error)
{
    PodSysmonModule *self = POD_SYSMON_MODULE(source);
    SysmonSample     s;

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;
    pod_sysmon_sample(self, &s);          /* primes CPU delta */
    sysmon_apply(self, &s, FALSE);        /* baseline, no emit */

    self->poll_source = g_timeout_source_new_seconds(self->poll_seconds);
    g_source_set_callback(self->poll_source, sysmon_poll_cb, self, NULL);
    g_source_attach(self->poll_source,
                    context != NULL ? context : g_main_context_default());

    self->monitoring = TRUE;
    g_message("Sysmon: monitoring (every %us)", self->poll_seconds);
    return TRUE;
}

static void
pod_sysmon_module_stop(PodEventSource *source)
{
    PodSysmonModule *self = POD_SYSMON_MODULE(source);

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;
    if (self->poll_source != NULL)
    {
        g_source_destroy(self->poll_source);
        g_source_unref(self->poll_source);
        self->poll_source = NULL;
    }
    g_message("Sysmon: stopped monitoring");
}

static PodEventKind
pod_sysmon_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_SYSMON;
}

static const gchar *const *
pod_sysmon_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static const PodEventDataFieldInfo *
pod_sysmon_module_get_event_data_fields(PodEventSource *source,
                                        const gchar    *event_name,
                                        guint          *n_fields)
{
    static const PodEventDataFieldInfo fields[] = {
        { "cpu",      "number", "CPU busy percent" },
        { "mem_free", "number", "Free RAM percent" },
        { "load",     "number", "1-minute load average" },
        { "temp",     "number", "Max temperature (C)" },
        { "swap",     "number", "Swap used percent" }
    };
    (void)source;
    (void)event_name;
    *n_fields = G_N_ELEMENTS(fields);
    return fields;
}

void
pod_sysmon_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_sysmon_module_start;
    iface->stop                  = pod_sysmon_module_stop;
    iface->get_event_kind        = pod_sysmon_module_get_event_kind;
    iface->get_supported_events  = pod_sysmon_module_get_supported_events;
    iface->get_event_data_fields = pod_sysmon_module_get_event_data_fields;
}
