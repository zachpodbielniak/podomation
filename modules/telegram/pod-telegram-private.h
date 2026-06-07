/*
 * pod-telegram-private.h - Shared internals for the telegram module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>
#include <libsoup/soup.h>

#include "pod-telegram-module.h"

#define TELEGRAM_API_BASE  "https://api.telegram.org/bot"
#define TELEGRAM_POLL_TIMEOUT  20   /* seconds — long-poll timeout */

struct _PodTelegramModule
{
    PodModule parent_instance;

    gchar       *token;        /* Bot API token from @BotFather */
    gint64       offset;       /* next update_id to request */
    gchar       *last_chat_id; /* chat_id of the last received message */

    gboolean      monitoring;
    GMainContext *context;
    SoupSession  *session;
};

/* ---- Shared helpers (pod-telegram-module.c) ---- */
GVariant *pod_telegram_message_data(const gchar *chat_id, const gchar *text,
                                    const gchar *from, const gchar *command);

/* ---- Source helpers (pod-telegram-source.c) ---- */
void pod_telegram_handle_updates(PodTelegramModule *self, const gchar *json,
                                 gsize len, gboolean emit);
void pod_telegram_poll(PodTelegramModule *self);

/* ---- Interface inits ---- */
void pod_telegram_module_event_source_init (PodEventSourceInterface  *iface);
void pod_telegram_module_event_handler_init(PodEventHandlerInterface *iface);
