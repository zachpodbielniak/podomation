/*
 * pod-market-handler.c - Market PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <podomation.h>
#include <string.h>

#include "pod-market-private.h"

static const gchar *const supported_handlers[] = {
    "get_price",
    "watch",
    NULL
};

static gchar *
market_string_arg(GVariant *params, gsize index)
{
    gchar *result = NULL;
    if (params != NULL &&
        g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > index)
    {
        GVariant *v = g_variant_get_child_value(params, index);
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
            result = g_variant_dup_string(v, NULL);
        g_variant_unref(v);
    }
    return result;
}

static gboolean
pod_market_module_handle_event(PodEventHandler  *handler,
                               const gchar      *event_name,
                               GVariant         *event_data,
                               GVariant         *params,
                               GVariant        **result)
{
    PodMarketModule *self = POD_MARKET_MODULE(handler);

    (void)event_data;
    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "get_price") == 0)
    {
        gchar   *sym = market_string_arg(params, 0);
        gdouble *p;
        if (sym == NULL || sym[0] == '\0')
        {
            g_warning("Market: get_price requires a symbol");
            g_free(sym);
            return FALSE;
        }
        p = g_hash_table_lookup(self->prices, sym);
        if (result != NULL)
            *result = pod_market_price_data(sym, p != NULL ? *p : 0.0, 0.0, 0.0);
        g_free(sym);
        return TRUE;
    }

    if (g_strcmp0(event_name, "watch") == 0)
    {
        gchar    *sym = market_string_arg(params, 0);
        gchar    *op  = market_string_arg(params, 1);
        gchar    *val = market_string_arg(params, 2);
        MktAlert *a;

        if (sym == NULL || op == NULL || val == NULL)
        {
            g_warning("Market: watch requires symbol, op, value");
            g_free(sym); g_free(op); g_free(val);
            return FALSE;
        }
        a = g_new0(MktAlert, 1);
        a->name   = g_strdup(sym);
        a->symbol = g_strdup(sym);
        a->op     = (g_ascii_strcasecmp(op, "above") == 0) ? MKT_ABOVE
                                                           : MKT_BELOW;
        a->value  = g_ascii_strtod(val, NULL);
        a->triggered = FALSE;
        g_hash_table_insert(self->alerts, g_strdup(sym), a);

        g_message("Market: watch %s %s %.2f", sym,
                  a->op == MKT_ABOVE ? "above" : "below", a->value);
        if (result != NULL)
        {
            GVariantBuilder rb;
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "ok",
                                  g_variant_new_string("true"));
            g_variant_builder_add(&rb, "{sv}", "symbol",
                                  pod_variant_new_string_lossy(sym));
            *result = g_variant_ref_sink(g_variant_builder_end(&rb));
        }
        g_free(sym); g_free(op); g_free(val);
        return TRUE;
    }

    g_warning("Market: unsupported handler event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_market_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_market_module_get_handler_params(PodEventHandler *self,
                                     const gchar     *handler_name,
                                     guint           *n_params)
{
    static const PodHandlerParamInfo price_params[] = {
        { "symbol", "string", "CoinGecko id", TRUE }
    };
    static const PodHandlerParamInfo watch_params[] = {
        { "symbol", "string", "CoinGecko id", TRUE },
        { "op",     "string", "below|above", TRUE },
        { "value",  "string", "Threshold price", TRUE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "get_price") == 0)
    {
        *n_params = G_N_ELEMENTS(price_params);
        return price_params;
    }
    if (g_strcmp0(handler_name, "watch") == 0)
    {
        *n_params = G_N_ELEMENTS(watch_params);
        return watch_params;
    }
    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_market_module_get_handler_return_fields(PodEventHandler *self,
                                            const gchar     *handler_name,
                                            guint           *n_fields)
{
    static const PodHandlerReturnInfo price_fields[] = {
        { "symbol",     "string", "CoinGecko id" },
        { "price",      "number", "Cached price" },
        { "change_24h", "number", "24h change" },
        { "previous",   "number", "Previous price" }
    };
    static const PodHandlerReturnInfo ok_fields[] = {
        { "ok",     "string", "\"true\" on success" },
        { "symbol", "string", "The watched symbol" }
    };

    (void)self;

    if (g_strcmp0(handler_name, "get_price") == 0)
    {
        *n_fields = G_N_ELEMENTS(price_fields);
        return price_fields;
    }
    *n_fields = G_N_ELEMENTS(ok_fields);
    return ok_fields;
}

void
pod_market_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_market_module_handle_event;
    iface->get_supported_handlers    = pod_market_module_get_supported_handlers;
    iface->get_handler_params        = pod_market_module_get_handler_params;
    iface->get_handler_return_fields = pod_market_module_get_handler_return_fields;
}
