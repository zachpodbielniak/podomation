/*
 * pod-telegram-private.h - Shared internals for the telegram module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>
#include <libsoup/soup.h>

#include <core/pod-json-private.h>

#include "pod-telegram-module.h"

#define TELEGRAM_API_BASE  "https://api.telegram.org/bot"
#define TELEGRAM_POLL_TIMEOUT  20   /* seconds — long-poll timeout */
/* The most of one answer: a hundred updates are far less. */
#define TELEGRAM_MAX_ANSWER    ((gsize)8 * 1024 * 1024)
/* After a failed poll: the first wait, doubled up to the most. */
#define TELEGRAM_RETRY_FIRST_MS (5 * 1000)
#define TELEGRAM_RETRY_MOST_MS  (5 * 60 * 1000)
/* The most that a server's retry_after is waited for. */
/* libsoup 3 has no name for it. */
#define TELEGRAM_STATUS_TOO_MANY    (429)
#define TELEGRAM_RETRY_AFTER_MOST_S (60 * 60)
/* The most of an error answer that is read for its retry_after. */
#define TELEGRAM_MAX_ERROR_ANSWER   ((gsize)4096)

struct _PodTelegramModule
{
    PodModule parent_instance;

    gchar       *token;        /* Bot API token from @BotFather */
    gint64       offset;       /* next update_id to request */
    gchar       *last_chat_id; /* chat_id of the last received message */

    gboolean      monitoring;
    GMainContext *context;
    SoupSession  *session;

    gchar        *api_base;     /* TELEGRAM_API_BASE; a test's own server */
    gboolean      one_at_a_time; /* an answer was refused: find which */
    GSource      *retry_source;  /* the next poll, if it has to wait */
    PodLogLimit   refused_log;

    GCancellable *cancellable;   /* this start()'s polls; NULL when stopped */
    guint         retry_first_ms; /* TELEGRAM_RETRY_FIRST_MS; a test's own */
    guint         retry_most_ms;  /* TELEGRAM_RETRY_MOST_MS; a test's own */
    guint         backoff_ms;     /* the last wait of the doubling, or 0 */
    guint         wait_ms;        /* the last wait asked for */
    PodLogLimit   failed_log;
};

/* ---- Shared helpers (pod-telegram-module.c) ---- */
GVariant *pod_telegram_message_data(const gchar *chat_id, const gchar *text,
                                    const gchar *from, const gchar *command);

/* ---- Source helpers (pod-telegram-source.c) ---- */
gboolean pod_telegram_handle_updates(PodTelegramModule *self, const gchar *json,
                                 gsize len, gboolean emit);
void pod_telegram_poll(PodTelegramModule *self);

/* ---- Interface inits ---- */
void pod_telegram_module_event_source_init (PodEventSourceInterface  *iface);
void pod_telegram_module_event_handler_init(PodEventHandlerInterface *iface);
