/*
 * pod-receipt-private.h - shared state and helpers for the receipt module
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#pragma once

#include <glib-object.h>
#include <gio/gio.h>

#include "pod-receipt-module.h"

G_BEGIN_DECLS

/*
 * Paper sensor state, decoded from the `DLE EOT 4` real-time reply.
 * UNKNOWN covers both "printer did not answer" and "we have not asked yet".
 */
typedef enum
{
    POD_RECEIPT_PAPER_UNKNOWN = 0,
    POD_RECEIPT_PAPER_OK,
    POD_RECEIPT_PAPER_NEAR_END,
    POD_RECEIPT_PAPER_OUT
} PodReceiptPaper;

/*
 * Reflow mode. AUTO runs the paragraph reflow for prose but skips it for
 * anything that looks like source code, matching the default behaviour of
 * the receipt-print script.
 */
typedef enum
{
    POD_RECEIPT_REFLOW_OFF = 0,
    POD_RECEIPT_REFLOW_ON,
    POD_RECEIPT_REFLOW_AUTO
} PodReceiptReflow;

/*
 * Everything the ESC/POS builder needs to lay a job out. A pod supplies the
 * defaults and an individual handler call may override any of them, so this
 * is filled fresh per call rather than read from the module.
 */
typedef struct
{
    const gchar      *codepage;       /* cp1252 | cp437 | cp858 */
    const gchar      *font;           /* a | b | auto */
    const gchar      *align;          /* left | center | right */
    guint             width;          /* 0 = derive from the font */
    guint             tabs;
    guint             feed;
    gboolean          bold;
    gboolean          double_height;
    gboolean          cut;
    PodReceiptReflow  reflow;
    gboolean          wrap;
    const gchar      *title;          /* NULL or "" for none */
    gboolean          timestamp;
    const gchar      *qr;             /* NULL or "" for none */
    guint             qr_size;
    const gchar      *barcode;        /* NULL or "" for none */
    const gchar      *barcode_type;
} PodReceiptLayout;

struct _PodReceiptModule
{
    PodModule parent_instance;

    /* Connection, per pod. */
    gchar    *host;
    guint     port;
    guint     timeout_ms;

    /* Layout defaults, per pod; overridable on each handler call. */
    gchar    *codepage;
    gchar    *font;
    gchar    *align;
    gchar    *barcode_type;
    guint     width;
    guint     tabs;
    guint     feed;
    guint     qr_size;
    gboolean  bold;
    gboolean  double_height;
    gboolean  cut;
    gboolean  wrap;
    gchar    *reflow;                 /* auto | on | off */

    /* Status polling (event source side). */
    guint         poll_interval_ms;
    gboolean      monitoring;
    GMainContext *context;
    GSource      *poll_source;
    GSource      *initial_source;

    /* Last observed state, for edge-triggered emission. */
    gboolean        have_state;
    gboolean        reachable;
    gboolean        online;
    PodReceiptPaper paper;
};

/* --- ESC/POS assembly (pod-receipt-escpos.c) --- */

/*
 * Build a complete print job: framing, optional title/timestamp, the laid-out
 * body, optional QR and barcode, then feed and cut. Returns NULL with @error
 * set if the layout names an unknown codepage or barcode type, or if a QR or
 * barcode payload is out of range.
 */
GBytes *pod_receipt_build_job(const gchar             *text,
                              const PodReceiptLayout  *layout,
                              GError                 **error);

/* Feed and cut with nothing printed, for `cut()`. */
GBytes *pod_receipt_build_cut(guint feed);

/* Column count for font "a" or "b"; used by --font auto and by the tests. */
guint pod_receipt_font_width(const gchar *font);

/* Exposed for white-box tests. */
gchar    *pod_receipt_strip_ansi(const gchar *text);
gchar    *pod_receipt_to_codepage(const gchar *text, const gchar *charset);
gchar    *pod_receipt_sanitize_controls(const gchar *text);
gchar    *pod_receipt_expand_tabs(const gchar *text, guint tabs);
gboolean  pod_receipt_looks_like_code(const gchar *text);
guint     pod_receipt_longest_line(const gchar *text);
gchar    *pod_receipt_format_text(const gchar *text, guint width, gboolean reflow);
gboolean  pod_receipt_codepage_id(const gchar *name, guint *id, const gchar **charset);
gboolean  pod_receipt_barcode_id(const gchar *name, guint *id);

/* --- Transport (pod-receipt-module.c) --- */

/*
 * Send @payload to the pod's printer over raw TCP. Returns FALSE with @error
 * set on connect, write or timeout failure.
 */
gboolean pod_receipt_send(PodReceiptModule  *self,
                          GBytes            *payload,
                          GError           **error);

/*
 * Query printer and paper status with `DLE EOT 1` / `DLE EOT 4`. On success
 * @online and @paper describe the printer. A printer that connects but does
 * not answer yields online=TRUE and paper=UNKNOWN.
 */
gboolean pod_receipt_query_status(PodReceiptModule  *self,
                                  gboolean          *online,
                                  PodReceiptPaper   *paper,
                                  GError           **error);

/* Fill @layout from the pod's configured defaults. */
void pod_receipt_layout_defaults(PodReceiptModule *self, PodReceiptLayout *layout);

const gchar *pod_receipt_paper_string(PodReceiptPaper paper);

/* --- Interface inits --- */

void pod_receipt_module_event_source_init  (PodEventSourceInterface  *iface);
void pod_receipt_module_event_handler_init (PodEventHandlerInterface *iface);

G_END_DECLS
