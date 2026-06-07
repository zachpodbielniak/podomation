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
                          g_variant_new_string(text != NULL ? text : ""));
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

static gboolean
clip_poll_cb(gpointer user_data)
{
    PodClipboardModule *self = POD_CLIPBOARD_MODULE(user_data);
    gchar              *text;

    if (!self->monitoring)
        return G_SOURCE_REMOVE;

    text = pod_clip_read();
    clip_apply(self, text != NULL ? text : "", TRUE);
    g_free(text);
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
    gchar              *text;

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;

    text = pod_clip_read();
    clip_apply(self, text != NULL ? text : "", FALSE);   /* baseline */
    g_free(text);

    self->poll_source = g_timeout_source_new_seconds(self->poll_interval);
    g_source_set_callback(self->poll_source, clip_poll_cb, self, NULL);
    g_source_attach(self->poll_source,
                    context != NULL ? context : g_main_context_default());

    self->monitoring = TRUE;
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
