/*
 * pod-context-source.c - Context PodEventSource implementation + state machine
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The source side fires purely from set_context handler calls. start() seeds
 * self->current from the "initial" property and marks monitoring=TRUE; no
 * GSource is attached because there is no external backend to poll.
 */

#include <podomation.h>
#include <string.h>

#include "pod-context-private.h"

static const gchar *const supported_events[] = {
    "on_context",
    "on_enter_context",
    "on_leave_context",
    NULL
};

/* ------------------------------------------------------------------ */
/* Core state machine                                                 */
/* ------------------------------------------------------------------ */

/*
 * pod_context_apply:
 * @self:      the context module instance
 * @new_state: the requested new context name (must not be NULL or empty)
 * @emit:      if TRUE, fire transition events via "event-fired"
 *
 * Transitions self->current to new_state. No-ops if new_state == current.
 *
 * Emission sequence:
 *   First set (have_state == FALSE):
 *     on_enter_context, on_enter_context(<new>), on_context
 *   Subsequent sets:
 *     on_leave_context, on_leave_context(<old>),
 *     on_enter_context, on_enter_context(<new>),
 *     on_context
 */
void
pod_context_apply(PodContextModule *self,
                  const gchar      *new_state,
                  gboolean          emit)
{
    gchar           *old;
    gchar           *parameterised;
    GVariantBuilder  b;
    GVariant        *data;

    g_return_if_fail(POD_IS_CONTEXT_MODULE(self));
    g_return_if_fail(new_state != NULL && new_state[0] != '\0');

    /* No change — nothing to do. */
    if (g_strcmp0(self->current, new_state) == 0)
        return;

    old = g_strdup(self->current);

    /* Build the shared event payload: {state, previous}. */
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "state",
                          pod_variant_new_string_lossy(new_state));
    g_variant_builder_add(&b, "{sv}", "previous",
                          pod_variant_new_string_lossy(old != NULL ? old : ""));
    data = g_variant_ref_sink(g_variant_builder_end(&b));

    /* Update state before emitting so handlers that read get_context
     * during the callback see the new value. */
    g_free(self->current);
    self->current = g_strdup(new_state);

    if (emit)
    {
        if (self->have_state && old != NULL && old[0] != '\0')
        {
            /* Leave events for the old context. */
            g_signal_emit_by_name(self, "event-fired",
                                  "on_leave_context", data);
            parameterised = g_strdup_printf("on_leave_context(%s)", old);
            g_signal_emit_by_name(self, "event-fired",
                                  parameterised, data);
            g_free(parameterised);
        }

        /* Enter events for the new context. */
        g_signal_emit_by_name(self, "event-fired",
                              "on_enter_context", data);
        parameterised = g_strdup_printf("on_enter_context(%s)", new_state);
        g_signal_emit_by_name(self, "event-fired",
                              parameterised, data);
        g_free(parameterised);

        /* Generic transition event. */
        g_signal_emit_by_name(self, "event-fired", "on_context", data);
    }

    self->have_state = TRUE;
    g_variant_unref(data);
    g_free(old);
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_context_module_start(PodEventSource  *source,
                         GMainContext    *context,
                         GError         **error)
{
    PodContextModule *self = POD_CONTEXT_MODULE(source);

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;

    /* Seed current from the "initial" property if not already set. */
    if (self->current == NULL || self->current[0] == '\0')
    {
        g_free(self->current);
        self->current = g_strdup(
            (self->initial != NULL && self->initial[0] != '\0')
                ? self->initial : "default");
    }

    /* have_state remains FALSE: the first set_context will not emit a leave. */
    self->monitoring = TRUE;
    g_message("Context: monitoring started (initial: \"%s\")", self->current);
    return TRUE;
}

static void
pod_context_module_stop(PodEventSource *source)
{
    PodContextModule *self = POD_CONTEXT_MODULE(source);

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;
    g_message("Context: monitoring stopped");
}

static PodEventKind
pod_context_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CONTEXT;
}

static const gchar *const *
pod_context_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static const PodEventDataFieldInfo *
pod_context_module_get_event_data_fields(PodEventSource *source,
                                         const gchar    *event_name,
                                         guint          *n_fields)
{
    static const PodEventDataFieldInfo fields[] = {
        { "state",    "string", "The new (current) context name" },
        { "previous", "string", "The previous context name (empty on first set)" }
    };
    (void)source;
    (void)event_name;
    *n_fields = G_N_ELEMENTS(fields);
    return fields;
}

void
pod_context_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_context_module_start;
    iface->stop                  = pod_context_module_stop;
    iface->get_event_kind        = pod_context_module_get_event_kind;
    iface->get_supported_events  = pod_context_module_get_supported_events;
    iface->get_event_data_fields = pod_context_module_get_event_data_fields;
}
