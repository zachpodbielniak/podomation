/*
 * pod-clipboard-source.c - Clipboard PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Polls `wl-paste` and emits on_copy when the clipboard text changes.
 */

#include <podomation.h>
#include <string.h>

#include "pod-clipboard-private.h"

static const gchar *const supported_events[] = {
    "on_copy",
    NULL
};

static GVariant *
clip_event_data(const gchar *text)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "text",
                          pod_variant_new_string_lossy(text != NULL ? text : ""));
    g_variant_builder_add(&b, "{sv}", "length",
                          g_variant_new_int32(text != NULL
                                                  ? (gint)strlen(text) : 0));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

static void
clip_apply(PodClipboardModule *self, const gchar *text, gboolean emit)
{
    gboolean had     = self->have_state;
    gboolean changed = (g_strcmp0(self->last_text, text) != 0);

    g_free(self->last_text);
    self->last_text  = g_strdup(text);
    self->have_state = TRUE;

    if (emit && had && changed && text != NULL && text[0] != '\0')
    {
        GVariant *d = clip_event_data(text);
        g_signal_emit_by_name(self, "event-fired", "on_copy", d);
        g_variant_unref(d);
    }
}

/*
 * Completion for an async poll read.
 *
 * @user_data is the module. The read holds no reference beyond the
 * cancellable, which stop()/dispose() trigger, so a completion that
 * arrives after monitoring stopped is dropped without touching state.
 */
static void
clip_read_done(GObject      *source_object,
               GAsyncResult *result,
               gpointer      user_data)
{
    PodClipboardModule *self = POD_CLIPBOARD_MODULE(user_data);
    gchar              *text;

    (void)source_object;

    self->read_in_flight = FALSE;

    if (!self->monitoring)
        return;

    text = pod_clip_read_finish(result);
    clip_apply(self, text != NULL ? text : "", TRUE);
    g_free(text);
}

/*
 * Completion for the startup baseline read.
 *
 * Records the clipboard contents that were already present when the
 * source started, without emitting on_copy for them.
 */
static void
clip_baseline_done(GObject      *source_object,
                   GAsyncResult *result,
                   gpointer      user_data)
{
    PodClipboardModule *self = POD_CLIPBOARD_MODULE(user_data);
    gchar              *text;

    (void)source_object;

    self->read_in_flight = FALSE;

    if (!self->monitoring)
        return;

    text = pod_clip_read_finish(result);
    clip_apply(self, text != NULL ? text : "", FALSE);   /* baseline */
    g_free(text);
}

/*
 * Poll tick.
 *
 * Starts a non-blocking read and returns immediately, so the engine main
 * loop keeps dispatching every other pod while wl-paste works -- or while
 * it hangs waiting on an unresponsive clipboard owner.
 */
static gboolean
clip_poll_cb(gpointer user_data)
{
    PodClipboardModule *self = POD_CLIPBOARD_MODULE(user_data);

    if (!self->monitoring)
        return G_SOURCE_REMOVE;

    /* A read is still outstanding: skip this tick rather than stacking up
     * one wl-paste per interval against a slow compositor. */
    if (self->read_in_flight)
        return G_SOURCE_CONTINUE;

    self->read_in_flight = TRUE;
    pod_clip_read_async(self->read_cancellable, clip_read_done, self);

    return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_clipboard_module_start(PodEventSource  *source,
                           GMainContext    *context,
                           GError         **error)
{
    PodClipboardModule *self = POD_CLIPBOARD_MODULE(source);

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;

    g_clear_object(&self->read_cancellable);
    self->read_cancellable = g_cancellable_new();

    /*
     * Baseline the current clipboard asynchronously. Reading it here
     * synchronously would stall engine startup for as long as wl-paste
     * takes -- up to the full timeout if the compositor is unresponsive.
     * clip_apply() is called with emit=FALSE for the first result, so no
     * spurious on_copy fires for pre-existing content.
     */
    self->monitoring     = TRUE;
    self->read_in_flight = TRUE;
    pod_clip_read_async(self->read_cancellable, clip_baseline_done, self);

    self->poll_source = g_timeout_source_new_seconds(self->poll_interval);
    g_source_set_callback(self->poll_source, clip_poll_cb, self, NULL);
    g_source_attach(self->poll_source,
                    context != NULL ? context : g_main_context_default());

    g_message("Clipboard: monitoring (poll %us)", self->poll_interval);
    return TRUE;
}

static void
pod_clipboard_module_stop(PodEventSource *source)
{
    PodClipboardModule *self = POD_CLIPBOARD_MODULE(source);

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;
    if (self->poll_source != NULL)
    {
        g_source_destroy(self->poll_source);
        g_source_unref(self->poll_source);
        self->poll_source = NULL;
    }

    /* Cancel any outstanding read. Its callback still runs, sees
     * monitoring == FALSE, and returns without touching state. */
    if (self->read_cancellable != NULL)
        g_cancellable_cancel(self->read_cancellable);

    g_message("Clipboard: stopped monitoring");
}

static PodEventKind
pod_clipboard_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CLIPBOARD;
}

static const gchar *const *
pod_clipboard_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static const PodEventDataFieldInfo *
pod_clipboard_module_get_event_data_fields(PodEventSource *source,
                                           const gchar    *event_name,
                                           guint          *n_fields)
{
    static const PodEventDataFieldInfo fields[] = {
        { "text",   "string",  "The clipboard text" },
        { "length", "integer", "Length in bytes" }
    };
    (void)source;
    (void)event_name;
    *n_fields = G_N_ELEMENTS(fields);
    return fields;
}

void
pod_clipboard_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_clipboard_module_start;
    iface->stop                  = pod_clipboard_module_stop;
    iface->get_event_kind        = pod_clipboard_module_get_event_kind;
    iface->get_supported_events  = pod_clipboard_module_get_supported_events;
    iface->get_event_data_fields = pod_clipboard_module_get_event_data_fields;
}
