/*
 * pod-receipt-handler.c - printing actions
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Each action builds a complete ESC/POS job and sends it in one connection.
 * Layout options default to the pod's own settings and may be overridden per
 * call with keyword arguments, so a pod can be configured once and still
 * print the occasional double-height banner.
 */

#include <podomation.h>

#include <string.h>

#include "pod-receipt-private.h"

static const gchar *const receipt_handlers[] = {
    "print_text",
    "print_qr",
    "print_barcode",
    "print_raw",
    "cut",
    "get_status",
    NULL
};

/*
 * Parameter order is load-bearing: the engine passes arguments as a tuple
 * ordered by these declarations and maps keyword arguments onto the same
 * order, so the index passed to pod_params_get_*() must match the position
 * here exactly.
 */
static const PodHandlerParamInfo print_text_params[] = {
    { "text",      "string",  "Body text to print",                                TRUE  },
    { "title",     "string",  "Bold centred title with a rule under it",           FALSE },
    { "timestamp", "boolean", "Print a timestamp line below the title",            FALSE },
    { "font",      "string",  "a (48 col), b (64 col) or auto",                    FALSE },
    { "align",     "string",  "left, center or right",                             FALSE },
    { "bold",      "boolean", "Print the body in bold",                            FALSE },
    { "double",    "boolean", "Print the body double height",                      FALSE },
    { "width",     "integer", "Override the column width",                         FALSE },
    { "feed",      "integer", "Blank lines fed before the end",                    FALSE },
    { "cut",       "boolean", "Cut the paper when done",                           FALSE },
    { "reflow",    "string",  "auto (skip for code), on or off",                   FALSE },
    { "wrap",      "boolean", "Wrap to the column width; false sends lines as-is", FALSE },
    { "codepage",  "string",  "cp1252, cp437 or cp858",                            FALSE },
    { "tabs",      "integer", "Tab expansion width",                               FALSE },
    { "qr",        "string",  "QR code printed below the body",                    FALSE },
    { "barcode",   "string",  "Barcode printed below the body",                    FALSE }
};

static const PodHandlerParamInfo print_qr_params[] = {
    { "data", "string",  "Text or URL to encode",           TRUE  },
    { "size", "integer", "QR module size, 1-16",            FALSE },
    { "cut",  "boolean", "Cut the paper when done",         FALSE }
};

static const PodHandlerParamInfo print_barcode_params[] = {
    { "data", "string",  "Barcode payload",                                        TRUE  },
    { "type", "string",  "code128, code39, ean13, ean8, upca, upce, itf, codabar", FALSE },
    { "cut",  "boolean", "Cut the paper when done",                                FALSE }
};

static const PodHandlerParamInfo print_raw_params[] = {
    { "data", "string", "Raw ESC/POS bytes, sent verbatim", TRUE }
};

static const PodHandlerParamInfo cut_params[] = {
    { "feed", "integer", "Blank lines fed before the cut", FALSE }
};

static const PodHandlerReturnInfo send_returns[] = {
    { "sent",  "boolean", "\"true\" if the job reached the printer" },
    { "bytes", "integer", "Size of the ESC/POS payload sent" },
    { "host",  "string",  "Printer this pod targets" },
    { "port",  "integer", "Raw ESC/POS port" }
};

static const PodHandlerReturnInfo status_returns[] = {
    { "sent",      "boolean", "\"true\" if the query completed" },
    { "reachable", "boolean", "\"true\" if the printer accepted a connection" },
    { "online",    "boolean", "\"true\" if the printer reports itself online" },
    { "paper",     "string",  "Paper sensor: ok, near_end, out or unknown" },
    { "host",      "string",  "Printer this pod targets" },
    { "port",      "integer", "Raw ESC/POS port" }
};

/* --- result helpers --- */

static GVariant *
receipt_result(PodReceiptModule *self, gboolean sent, gsize bytes)
{
    GVariantBuilder builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "sent",
        pod_variant_new_string_lossy(sent ? "true" : "false"));
    g_variant_builder_add(&builder, "{sv}", "bytes",
        g_variant_new_int32((gint32)bytes));
    g_variant_builder_add(&builder, "{sv}", "host",
        pod_variant_new_string_lossy(self->host != NULL ? self->host : ""));
    g_variant_builder_add(&builder, "{sv}", "port",
        g_variant_new_int32((gint32)self->port));

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * Send a built job and turn the outcome into a handler result. Failures are
 * logged and reported as sent="false" rather than aborting the binding: a
 * printer that is switched off should not take the engine down with it.
 */
static gboolean
receipt_dispatch_job(PodReceiptModule  *self,
                     GBytes            *payload,
                     GVariant         **result,
                     GError            *build_error)
{
    GError   *error = NULL;
    gboolean  sent  = FALSE;
    gsize     size  = 0;

    if (payload == NULL)
    {
        g_warning("receipt: could not build job: %s",
                  build_error != NULL ? build_error->message : "unknown error");
        g_clear_error(&build_error);

        if (result != NULL)
            *result = receipt_result(self, FALSE, 0);
        return TRUE;
    }

    (void)g_bytes_get_data(payload, &size);

    sent = pod_receipt_send(self, payload, &error);
    if (!sent)
    {
        g_warning("receipt: send to %s:%u failed: %s",
                  self->host != NULL ? self->host : "(unset)", self->port,
                  error != NULL ? error->message : "unknown error");
        g_clear_error(&error);
    }

    g_bytes_unref(payload);

    if (result != NULL)
        *result = receipt_result(self, sent, sent ? size : 0);

    return TRUE;
}

/* --- actions --- */

static gboolean
receipt_do_print_text(PodReceiptModule *self, GVariant *params, GVariant **result)
{
    PodReceiptLayout  layout;
    GBytes           *payload;
    GError           *error = NULL;
    const gchar      *text;
    const gchar      *reflow;

    pod_receipt_layout_defaults(self, &layout);

    text = pod_params_get_string_or(params, "text", 0, "");

    layout.title     = pod_params_get_string_or(params, "title", 1, NULL);
    layout.timestamp = pod_params_get_boolean(params, "timestamp", 2, FALSE);
    layout.font      = pod_params_get_string_or(params, "font", 3, layout.font);
    layout.align     = pod_params_get_string_or(params, "align", 4, layout.align);
    layout.bold      = pod_params_get_boolean(params, "bold", 5, layout.bold);
    layout.double_height =
        pod_params_get_boolean(params, "double", 6, layout.double_height);
    layout.width     = (guint)pod_params_get_int64(params, "width", 7, layout.width);
    layout.feed      = (guint)pod_params_get_int64(params, "feed", 8, layout.feed);
    layout.cut       = pod_params_get_boolean(params, "cut", 9, layout.cut);

    reflow = pod_params_get_string(params, "reflow", 10);
    if (reflow != NULL && reflow[0] != '\0')
    {
        if (g_strcmp0(reflow, "on") == 0 || g_strcmp0(reflow, "true") == 0)
            layout.reflow = POD_RECEIPT_REFLOW_ON;
        else if (g_strcmp0(reflow, "off") == 0 || g_strcmp0(reflow, "false") == 0)
            layout.reflow = POD_RECEIPT_REFLOW_OFF;
        else
            layout.reflow = POD_RECEIPT_REFLOW_AUTO;
    }

    layout.wrap         = pod_params_get_boolean(params, "wrap", 11, layout.wrap);
    layout.codepage     = pod_params_get_string_or(params, "codepage", 12, layout.codepage);
    layout.tabs         = (guint)pod_params_get_int64(params, "tabs", 13, layout.tabs);
    layout.qr           = pod_params_get_string_or(params, "qr", 14, NULL);
    layout.barcode      = pod_params_get_string_or(params, "barcode", 15, NULL);

    payload = pod_receipt_build_job(text, &layout, &error);

    return receipt_dispatch_job(self, payload, result, error);
}

static gboolean
receipt_do_print_qr(PodReceiptModule *self, GVariant *params, GVariant **result)
{
    PodReceiptLayout  layout;
    GBytes           *payload;
    GError           *error = NULL;

    pod_receipt_layout_defaults(self, &layout);

    layout.qr      = pod_params_get_string_or(params, "data", 0, "");
    layout.qr_size = (guint)pod_params_get_int64(params, "size", 1, layout.qr_size);
    layout.cut     = pod_params_get_boolean(params, "cut", 2, layout.cut);

    payload = pod_receipt_build_job(NULL, &layout, &error);

    return receipt_dispatch_job(self, payload, result, error);
}

static gboolean
receipt_do_print_barcode(PodReceiptModule *self, GVariant *params, GVariant **result)
{
    PodReceiptLayout  layout;
    GBytes           *payload;
    GError           *error = NULL;

    pod_receipt_layout_defaults(self, &layout);

    layout.barcode      = pod_params_get_string_or(params, "data", 0, "");
    layout.barcode_type =
        pod_params_get_string_or(params, "type", 1, layout.barcode_type);
    layout.cut          = pod_params_get_boolean(params, "cut", 2, layout.cut);

    payload = pod_receipt_build_job(NULL, &layout, &error);

    return receipt_dispatch_job(self, payload, result, error);
}

/*
 * Raw passthrough. Nothing here is escaped, sanitised or framed -- that is
 * the entire point, so that hand-built ESC/POS can be sent for anything this
 * module does not model.
 */
static gboolean
receipt_do_print_raw(PodReceiptModule *self, GVariant *params, GVariant **result)
{
    const gchar *data;
    GBytes      *payload;

    data = pod_params_get_string_or(params, "data", 0, "");
    payload = g_bytes_new(data, strlen(data));

    return receipt_dispatch_job(self, payload, result, NULL);
}

static gboolean
receipt_do_cut(PodReceiptModule *self, GVariant *params, GVariant **result)
{
    GBytes *payload;
    guint   feed;

    feed = (guint)pod_params_get_int64(params, "feed", 0, self->feed);
    payload = pod_receipt_build_cut(feed);

    return receipt_dispatch_job(self, payload, result, NULL);
}

static gboolean
receipt_do_get_status(PodReceiptModule *self, GVariant **result)
{
    GVariantBuilder  builder;
    GError          *error     = NULL;
    gboolean         online    = FALSE;
    PodReceiptPaper  paper     = POD_RECEIPT_PAPER_UNKNOWN;
    gboolean         reachable;

    reachable = pod_receipt_query_status(self, &online, &paper, &error);
    if (!reachable)
    {
        g_debug("receipt: status query of %s:%u failed: %s",
                self->host != NULL ? self->host : "(unset)", self->port,
                error != NULL ? error->message : "unknown error");
        g_clear_error(&error);
    }

    if (result == NULL)
        return TRUE;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "sent",
        pod_variant_new_string_lossy(reachable ? "true" : "false"));
    g_variant_builder_add(&builder, "{sv}", "reachable",
        pod_variant_new_string_lossy(reachable ? "true" : "false"));
    g_variant_builder_add(&builder, "{sv}", "online",
        pod_variant_new_string_lossy((reachable && online) ? "true" : "false"));
    g_variant_builder_add(&builder, "{sv}", "paper",
        pod_variant_new_string_lossy(pod_receipt_paper_string(paper)));
    g_variant_builder_add(&builder, "{sv}", "host",
        pod_variant_new_string_lossy(self->host != NULL ? self->host : ""));
    g_variant_builder_add(&builder, "{sv}", "port",
        g_variant_new_int32((gint32)self->port));

    *result = g_variant_ref_sink(g_variant_builder_end(&builder));

    return TRUE;
}

/* --- PodEventHandler --- */

static gboolean
pod_receipt_handler_handle_event(PodEventHandler  *handler,
                                 const gchar      *event_name,
                                 GVariant         *event_data,
                                 GVariant         *params,
                                 GVariant        **result)
{
    PodReceiptModule *self = POD_RECEIPT_MODULE(handler);

    (void)event_data;

    if (g_strcmp0(event_name, "print_text") == 0)
        return receipt_do_print_text(self, params, result);

    if (g_strcmp0(event_name, "print_qr") == 0)
        return receipt_do_print_qr(self, params, result);

    if (g_strcmp0(event_name, "print_barcode") == 0)
        return receipt_do_print_barcode(self, params, result);

    if (g_strcmp0(event_name, "print_raw") == 0)
        return receipt_do_print_raw(self, params, result);

    if (g_strcmp0(event_name, "cut") == 0)
        return receipt_do_cut(self, params, result);

    if (g_strcmp0(event_name, "get_status") == 0)
        return receipt_do_get_status(self, result);

    g_warning("receipt: unknown handler action '%s'",
              event_name != NULL ? event_name : "(null)");

    return FALSE;
}

static const gchar *const *
pod_receipt_handler_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return receipt_handlers;
}

static const PodHandlerParamInfo *
pod_receipt_handler_get_handler_params(PodEventHandler *handler,
                                       const gchar     *handler_name,
                                       guint           *n_params)
{
    (void)handler;

    if (handler_name == NULL || n_params == NULL)
        return NULL;

    if (g_strcmp0(handler_name, "print_text") == 0)
    {
        *n_params = G_N_ELEMENTS(print_text_params);
        return print_text_params;
    }
    if (g_strcmp0(handler_name, "print_qr") == 0)
    {
        *n_params = G_N_ELEMENTS(print_qr_params);
        return print_qr_params;
    }
    if (g_strcmp0(handler_name, "print_barcode") == 0)
    {
        *n_params = G_N_ELEMENTS(print_barcode_params);
        return print_barcode_params;
    }
    if (g_strcmp0(handler_name, "print_raw") == 0)
    {
        *n_params = G_N_ELEMENTS(print_raw_params);
        return print_raw_params;
    }
    if (g_strcmp0(handler_name, "cut") == 0)
    {
        *n_params = G_N_ELEMENTS(cut_params);
        return cut_params;
    }

    /* get_status takes no parameters. */
    return NULL;
}

static const PodHandlerReturnInfo *
pod_receipt_handler_get_handler_return_fields(PodEventHandler *handler,
                                              const gchar     *handler_name,
                                              guint           *n_fields)
{
    (void)handler;

    if (handler_name == NULL || n_fields == NULL)
        return NULL;

    if (g_strcmp0(handler_name, "get_status") == 0)
    {
        *n_fields = G_N_ELEMENTS(status_returns);
        return status_returns;
    }

    if (g_strcmp0(handler_name, "print_text") == 0 ||
        g_strcmp0(handler_name, "print_qr") == 0 ||
        g_strcmp0(handler_name, "print_barcode") == 0 ||
        g_strcmp0(handler_name, "print_raw") == 0 ||
        g_strcmp0(handler_name, "cut") == 0)
    {
        *n_fields = G_N_ELEMENTS(send_returns);
        return send_returns;
    }

    return NULL;
}

void
pod_receipt_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_receipt_handler_handle_event;
    iface->get_supported_handlers    = pod_receipt_handler_get_supported_handlers;
    iface->get_handler_params        = pod_receipt_handler_get_handler_params;
    iface->get_handler_return_fields = pod_receipt_handler_get_handler_return_fields;
}
