/*
 * pod-octoprint-source.c - OctoPrint PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Polls /api/job and emits print-state-transition events.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-octoprint-private.h"

static const gchar *const supported_events[] = {
    "on_print_started",
    "on_print_done",
    "on_print_failed",
    "on_print_progress",
    "on_print_paused",
    NULL
};

/* ------------------------------------------------------------------ */
/* State helpers                                                       */
/* ------------------------------------------------------------------ */

static gboolean
is_printing(const gchar *state)
{
    return g_strcmp0(state, "Printing") == 0;
}

static gboolean
is_failed(const gchar *state)
{
    return (g_strcmp0(state, "Error")      == 0 ||
            g_strcmp0(state, "Cancelling") == 0 ||
            g_strcmp0(state, "Cancelled")  == 0);
}

/* ------------------------------------------------------------------ */
/* Emit helper                                                         */
/* ------------------------------------------------------------------ */

static void
octoprint_emit(PodOctoprintModule *self, const gchar *name,
               const OctoStatus *s)
{
    GVariantBuilder b;
    GVariant *v;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "state",
                          pod_variant_new_string_lossy(s->state != NULL
                                               ? s->state : ""));
    g_variant_builder_add(&b, "{sv}", "job",
                          pod_variant_new_string_lossy(s->job_name != NULL
                                               ? s->job_name : ""));
    g_variant_builder_add(&b, "{sv}", "completion",
                          g_variant_new_double(s->completion));
    g_variant_builder_add(&b, "{sv}", "time_left",
                          g_variant_new_int32(s->time_left));
    v = g_variant_ref_sink(g_variant_builder_end(&b));
    g_signal_emit_by_name(self, "event-fired", name, v);
    g_variant_unref(v);
}

/* ------------------------------------------------------------------ */
/* State machine                                                       */
/* ------------------------------------------------------------------ */

/*
 * pod_octoprint_apply - update cached state and emit edge events.
 *
 * @emit: FALSE on the very first baseline call (no events fired);
 *        TRUE on every subsequent poll.
 */
void
pod_octoprint_apply(PodOctoprintModule *self, OctoStatus *s, gboolean emit)
{
    gboolean had       = self->have_state;
    gchar   *old_state = self->cur.state;   /* borrow; freed below */

    if (emit && is_printing(s->state))
        octoprint_emit(self, "on_print_progress", s);

    if (emit && had)
    {
        if (is_printing(s->state) && !is_printing(old_state))
            octoprint_emit(self, "on_print_started", s);

        if (g_strcmp0(s->state, "Operational") == 0 &&
            is_printing(old_state))
            octoprint_emit(self, "on_print_done", s);

        if (is_failed(s->state) && !is_failed(old_state))
            octoprint_emit(self, "on_print_failed", s);

        if (g_strcmp0(s->state, "Paused") == 0 &&
            g_strcmp0(old_state, "Paused") != 0)
            octoprint_emit(self, "on_print_paused", s);
    }

    /* Update cache */
    g_free(self->cur.state);
    g_free(self->cur.job_name);
    self->cur.state      = g_strdup(s->state);
    self->cur.job_name   = g_strdup(s->job_name != NULL ? s->job_name : "");
    self->cur.completion = s->completion;
    self->cur.time_left  = s->time_left;
    self->have_state     = TRUE;
}

/* ------------------------------------------------------------------ */
/* HTTP query                                                         */
/* ------------------------------------------------------------------ */

static void
octoprint_cb(GObject *src, GAsyncResult *res, gpointer user_data)
{
    PodOctoprintModule *self = POD_OCTOPRINT_MODULE(user_data);
    GBytes             *body;
    OctoStatus          s   = { NULL, NULL, 0.0, -1 };
    const gchar        *data;
    gsize               len;

    body = pod_http_send_and_read_finish(SOUP_SESSION(src), res, NULL);
    if (body == NULL)
        return;

    data = g_bytes_get_data(body, &len);
    if (pod_octoprint_parse(data, len, &s))
        pod_octoprint_apply(self, &s, TRUE);
    g_free(s.state);
    g_free(s.job_name);
    g_bytes_unref(body);
}

void
pod_octoprint_query(PodOctoprintModule *self)
{
    SoupMessage *msg;
    gchar       *url;

    if (self->base_url == NULL || self->base_url[0] == '\0')
    {
        g_warning("OctoPrint: base_url is not set, skipping poll");
        return;
    }

    if (self->session == NULL)
        self->session = soup_session_new();

    url = g_strdup_printf("%s/api/job", self->base_url);
    msg = pod_http_message_new("GET", url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(url);
    if (msg == NULL)
        return;

    if (self->api_key != NULL && self->api_key[0] != '\0')
        soup_message_headers_append(soup_message_get_request_headers(msg),
                                    "X-Api-Key", self->api_key);

    soup_session_send_and_read_async(self->session, msg, G_PRIORITY_DEFAULT,
                                     NULL, octoprint_cb, self);
    g_object_unref(msg);
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
octoprint_poll_cb(gpointer user_data)
{
    PodOctoprintModule *self = POD_OCTOPRINT_MODULE(user_data);
    if (!self->monitoring)
        return G_SOURCE_REMOVE;
    pod_octoprint_query(self);
    return G_SOURCE_CONTINUE;
}

static gboolean
pod_octoprint_module_start(PodEventSource *source,
                           GMainContext   *context,
                           GError        **error)
{
    PodOctoprintModule *self = POD_OCTOPRINT_MODULE(source);

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;
    pod_octoprint_query(self);   /* initial fetch */

    self->poll_source = g_timeout_source_new_seconds(self->poll_seconds);
    g_source_set_callback(self->poll_source, octoprint_poll_cb, self, NULL);
    g_source_attach(self->poll_source,
                    context != NULL ? context : g_main_context_default());

    self->monitoring = TRUE;
    g_message("OctoPrint: monitoring %s every %u s",
              self->base_url != NULL ? self->base_url : "(unset)",
              self->poll_seconds);
    return TRUE;
}

static void
pod_octoprint_module_stop(PodEventSource *source)
{
    PodOctoprintModule *self = POD_OCTOPRINT_MODULE(source);

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;
    if (self->poll_source != NULL)
    {
        g_source_destroy(self->poll_source);
        g_source_unref(self->poll_source);
        self->poll_source = NULL;
    }
    g_message("OctoPrint: stopped monitoring");
}

static PodEventKind
pod_octoprint_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_OCTOPRINT;
}

static const gchar *const *
pod_octoprint_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static const PodEventDataFieldInfo *
pod_octoprint_module_get_event_data_fields(PodEventSource *source,
                                           const gchar    *event_name,
                                           guint          *n_fields)
{
    static const PodEventDataFieldInfo fields[] = {
        { "state",      "string",  "Printer state string from OctoPrint" },
        { "job",        "string",  "Current print file name"             },
        { "completion", "number",  "Print completion percentage (0-100)" },
        { "time_left",  "integer", "Estimated seconds remaining (-1 if unknown)" }
    };
    (void)source;
    (void)event_name;
    *n_fields = G_N_ELEMENTS(fields);
    return fields;
}

void
pod_octoprint_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_octoprint_module_start;
    iface->stop                  = pod_octoprint_module_stop;
    iface->get_event_kind        = pod_octoprint_module_get_event_kind;
    iface->get_supported_events  = pod_octoprint_module_get_supported_events;
    iface->get_event_data_fields = pod_octoprint_module_get_event_data_fields;
}
