/*
 * pod-receipt-source.c - printer and paper status as events
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Polls the printer with the ESC/POS real-time status queries and turns the
 * answers into edge-triggered events, so a config can react to the roll
 * running out rather than discovering it when a print silently vanishes.
 *
 * The poll itself runs on a worker thread. A printer that is powered off
 * takes the full connect timeout to fail, and doing that on the main loop
 * would stall every other pod in the engine for the duration.
 */

#include <podomation.h>

#include "pod-receipt-private.h"

/* Result of one poll, handed back from the worker thread. */
typedef struct
{
    gboolean        reachable;
    gboolean        online;
    PodReceiptPaper paper;
    gboolean        initial;
} PodReceiptStatus;

static const gchar *const receipt_events[] = {
    "on_reachable",
    "on_unreachable",
    "on_online",
    "on_offline",
    "on_paper_ok",
    "on_paper_near_end",
    "on_paper_out",
    NULL
};

static const PodEventDataFieldInfo receipt_event_fields[] = {
    { "host",      "string",  "Printer hostname or IP for this pod" },
    { "port",      "integer", "Raw ESC/POS TCP port" },
    { "reachable", "boolean", "\"true\" if the printer accepted a connection" },
    { "online",    "boolean", "\"true\" if the printer reports itself online" },
    { "paper",     "string",  "Paper sensor: ok, near_end, out or unknown" },
    { "initial",   "boolean", "\"true\" for the state emitted once at startup" }
};

/* --- emission --- */

static GVariant *
receipt_event_data(PodReceiptModule *self, gboolean initial)
{
    GVariantBuilder builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "host",
        pod_variant_new_string_lossy(self->host != NULL ? self->host : ""));
    g_variant_builder_add(&builder, "{sv}", "port",
        g_variant_new_int32((gint32)self->port));
    g_variant_builder_add(&builder, "{sv}", "reachable",
        pod_variant_new_string_lossy(self->reachable ? "true" : "false"));
    g_variant_builder_add(&builder, "{sv}", "online",
        pod_variant_new_string_lossy(self->online ? "true" : "false"));
    g_variant_builder_add(&builder, "{sv}", "paper",
        pod_variant_new_string_lossy(pod_receipt_paper_string(self->paper)));
    g_variant_builder_add(&builder, "{sv}", "initial",
        pod_variant_new_string_lossy(initial ? "true" : "false"));

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

static void
receipt_emit(PodReceiptModule *self, const gchar *event, gboolean initial)
{
    GVariant *data = receipt_event_data(self, initial);

    g_signal_emit_by_name(self, "event-fired", event, data);
    g_variant_unref(data);
}

/*
 * Fold a poll result into the module's state and emit whatever changed.
 *
 * The startup pass (@initial) emits the current state for every dimension so
 * that a config does not need priming logic; later passes are edge-triggered
 * and stay quiet when nothing moved. Online and paper are only meaningful
 * when the printer answered at all, so they are suppressed while unreachable.
 */
static void
receipt_apply_status(PodReceiptModule *self,
                     gboolean          reachable,
                     gboolean          online,
                     PodReceiptPaper   paper,
                     gboolean          initial)
{
    gboolean first;
    gboolean reach_changed;
    gboolean online_changed;
    gboolean paper_changed;

    first          = !self->have_state;
    reach_changed  = first || (reachable != self->reachable);
    online_changed = first || (online != self->online);
    paper_changed  = first || (paper != self->paper);

    /* Store first, so the payload always describes the new state. */
    self->reachable  = reachable;
    self->online     = online;
    self->paper      = paper;
    self->have_state = TRUE;

    if (initial || reach_changed)
        receipt_emit(self, reachable ? "on_reachable" : "on_unreachable", initial);

    if (!reachable)
        return;

    if (initial || online_changed)
        receipt_emit(self, online ? "on_online" : "on_offline", initial);

    if (paper != POD_RECEIPT_PAPER_UNKNOWN && (initial || paper_changed))
    {
        switch (paper)
        {
        case POD_RECEIPT_PAPER_OK:
            receipt_emit(self, "on_paper_ok", initial);
            break;
        case POD_RECEIPT_PAPER_NEAR_END:
            receipt_emit(self, "on_paper_near_end", initial);
            break;
        case POD_RECEIPT_PAPER_OUT:
            receipt_emit(self, "on_paper_out", initial);
            break;
        default:
            break;
        }
    }
}

/* --- polling --- */

static void
receipt_poll_thread(GTask        *task,
                    gpointer      source_object,
                    gpointer      task_data,
                    GCancellable *cancellable)
{
    PodReceiptModule *self   = POD_RECEIPT_MODULE(source_object);
    PodReceiptStatus *status = task_data;
    GError           *error  = NULL;

    (void)cancellable;

    status->online = FALSE;
    status->paper  = POD_RECEIPT_PAPER_UNKNOWN;

    status->reachable = pod_receipt_query_status(self, &status->online,
                                                 &status->paper, &error);

    if (error != NULL)
    {
        g_debug("receipt: status poll of %s:%u failed: %s",
                self->host != NULL ? self->host : "(unset)",
                self->port, error->message);
        g_error_free(error);
    }

    g_task_return_boolean(task, TRUE);
}

/*
 * Runs back on the context the task was created in, so emitting here is safe.
 * GTask holds a reference to the module for the duration, so the instance
 * cannot be finalised out from under the worker.
 */
static void
receipt_poll_done(GObject *source, GAsyncResult *result, gpointer user_data)
{
    PodReceiptModule *self   = POD_RECEIPT_MODULE(source);
    PodReceiptStatus *status = user_data;

    (void)result;

    /* stop() may have run while the worker was blocked on a dead printer. */
    if (self->monitoring)
        receipt_apply_status(self, status->reachable, status->online,
                             status->paper, status->initial);

    g_free(status);
}

static void
receipt_poll_start(PodReceiptModule *self, gboolean initial)
{
    GTask            *task;
    PodReceiptStatus *status;

    status = g_new0(PodReceiptStatus, 1);
    status->initial = initial;

    task = g_task_new(self, NULL, receipt_poll_done, status);
    g_task_set_task_data(task, status, NULL);
    g_task_run_in_thread(task, receipt_poll_thread);
    g_object_unref(task);
}

static gboolean
receipt_poll_tick(gpointer user_data)
{
    PodReceiptModule *self = POD_RECEIPT_MODULE(user_data);

    if (!self->monitoring)
        return G_SOURCE_REMOVE;

    receipt_poll_start(self, FALSE);

    return G_SOURCE_CONTINUE;
}

/*
 * The engine starts every source and only then connects each one's
 * "event-fired" signal, so emitting synchronously from start() would be lost.
 * Deferring the first poll to an idle guarantees the bindings are wired.
 */
static gboolean
receipt_initial_poll(gpointer user_data)
{
    PodReceiptModule *self = POD_RECEIPT_MODULE(user_data);

    if (self->monitoring)
        receipt_poll_start(self, TRUE);

    g_clear_pointer(&self->initial_source, g_source_unref);

    return G_SOURCE_REMOVE;
}

/* --- PodEventSource --- */

static gboolean
pod_receipt_source_start(PodEventSource  *source,
                         GMainContext    *context,
                         GError         **error)
{
    PodReceiptModule *self = POD_RECEIPT_MODULE(source);

    if (self->monitoring)
        return TRUE;

    if (self->host == NULL || self->host[0] == '\0')
    {
        /*
         * A handler-only pod is a legitimate use, but it can never produce
         * status events -- say so once rather than failing the whole engine.
         */
        g_message("receipt: no host configured; status events are disabled "
                  "for this pod");
        return TRUE;
    }

    if (self->poll_interval_ms == 0)
    {
        g_debug("receipt: status polling disabled for %s", self->host);
        return TRUE;
    }

    g_clear_pointer(&self->context, g_main_context_unref);
    self->context = (context != NULL) ? g_main_context_ref(context) : NULL;

    self->monitoring = TRUE;
    self->have_state = FALSE;

    self->poll_source = g_timeout_source_new(self->poll_interval_ms);
    g_source_set_callback(self->poll_source, receipt_poll_tick, self, NULL);
    g_source_attach(self->poll_source, self->context);

    self->initial_source = g_idle_source_new();
    g_source_set_callback(self->initial_source, receipt_initial_poll, self, NULL);
    g_source_attach(self->initial_source, self->context);

    g_debug("receipt: polling %s:%u every %u ms",
            self->host, self->port, self->poll_interval_ms);

    (void)error;
    return TRUE;
}

static void
pod_receipt_source_stop(PodEventSource *source)
{
    PodReceiptModule *self = POD_RECEIPT_MODULE(source);

    self->monitoring = FALSE;

    if (self->poll_source != NULL)
    {
        g_source_destroy(self->poll_source);
        g_clear_pointer(&self->poll_source, g_source_unref);
    }

    if (self->initial_source != NULL)
    {
        g_source_destroy(self->initial_source);
        g_clear_pointer(&self->initial_source, g_source_unref);
    }

    g_clear_pointer(&self->context, g_main_context_unref);
}

static PodEventKind
pod_receipt_source_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_RECEIPT;
}

static const gchar *const *
pod_receipt_source_get_supported_events(PodEventSource *source)
{
    (void)source;
    return receipt_events;
}

static const PodEventDataFieldInfo *
pod_receipt_source_get_event_data_fields(PodEventSource *source,
                                         const gchar    *event_name,
                                         guint          *n_fields)
{
    guint i;

    (void)source;

    if (event_name == NULL || n_fields == NULL)
        return NULL;

    /* Every status event carries the same payload. */
    for (i = 0; receipt_events[i] != NULL; i++)
    {
        if (g_strcmp0(event_name, receipt_events[i]) == 0)
        {
            *n_fields = G_N_ELEMENTS(receipt_event_fields);
            return receipt_event_fields;
        }
    }

    return NULL;
}

void
pod_receipt_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_receipt_source_start;
    iface->stop                  = pod_receipt_source_stop;
    iface->get_event_kind        = pod_receipt_source_get_event_kind;
    iface->get_supported_events  = pod_receipt_source_get_supported_events;
    iface->get_event_data_fields = pod_receipt_source_get_event_data_fields;
}
