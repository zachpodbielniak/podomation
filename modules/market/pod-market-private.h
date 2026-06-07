/*
 * pod-market-private.h - Shared internals for the market module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>
#include <libsoup/soup.h>

#include "pod-market-module.h"

#define MARKET_CG_URL  "https://api.coingecko.com/api/v3/simple/price"
#define MARKET_DEFAULT_POLL_MIN  5

typedef enum
{
    MKT_BELOW = 0,
    MKT_ABOVE
} MktOp;

typedef struct
{
    gchar   *name;     /* equals symbol */
    gchar   *symbol;
    MktOp    op;
    gdouble  value;
    gboolean triggered;
} MktAlert;

struct _PodMarketModule
{
    PodModule parent_instance;

    gchar    *ids;        /* comma-separated CoinGecko ids */
    gchar    *currency;   /* e.g. "usd" */
    guint     poll_min;

    gboolean      monitoring;
    GMainContext *context;
    SoupSession  *session;
    GSource      *poll_source;

    GHashTable *prices;   /* id -> gdouble* (last price) */
    GHashTable *alerts;   /* name -> MktAlert* */
};

/* ---- Shared helpers (pod-market-module.c) ---- */
void      pod_market_price_free(gpointer data);
void      pod_market_alert_free(gpointer data);
GVariant *pod_market_price_data(const gchar *symbol, gdouble price,
                                gdouble change, gdouble previous);

/* ---- Source helpers (pod-market-source.c) ---- */
void pod_market_apply_price(PodMarketModule *self, const gchar *symbol,
                            gdouble price, gdouble change, gboolean emit);
void pod_market_handle_json(PodMarketModule *self, const gchar *json,
                            gsize len, gboolean emit);
void pod_market_query(PodMarketModule *self);

/* ---- Interface inits ---- */
void pod_market_module_event_source_init (PodEventSourceInterface  *iface);
void pod_market_module_event_handler_init(PodEventHandlerInterface *iface);
