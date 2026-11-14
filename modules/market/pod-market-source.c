/*
 * pod-market-source.c - Market PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Polls CoinGecko and emits per-symbol price / change / alert events.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <json-glib/json-glib.h>
#include <string.h>

#include "pod-market-private.h"

static const gchar *const supported_events[] = {
    "on_price",
    "on_change",
    "on_alert",
    NULL
};

static void
market_check_alerts(PodMarketModule *self, const gchar *symbol, gdouble price,
                    gboolean emit)
{
    GHashTableIter it;
    gpointer       val;

    g_hash_table_iter_init(&it, self->alerts);
    while (g_hash_table_iter_next(&it, NULL, &val))
    {
        MktAlert *a = val;
        gboolean  crossed;

        if (g_strcmp0(a->symbol, symbol) != 0)
            continue;

        crossed = (a->op == MKT_BELOW) ? (price <= a->value)
                                       : (price >= a->value);
        if (emit && crossed && !a->triggered)
        {
            gchar    *name = g_strdup_printf("on_alert(%s)", a->name);
            GVariant *d = pod_market_price_data(symbol, price, 0.0, a->value);
            g_signal_emit_by_name(self, "event-fired", "on_alert", d);
            g_signal_emit_by_name(self, "event-fired", name, d);
            g_variant_unref(d);
            g_free(name);
            a->triggered = TRUE;
        }
        if (!crossed)
            a->triggered = FALSE;
    }
}

void
pod_market_apply_price(PodMarketModule *self, const gchar *symbol,
                       gdouble price, gdouble change, gboolean emit)
{
    gdouble *old = g_hash_table_lookup(self->prices, symbol);
    gboolean had = (old != NULL);
    gdouble  old_price = had ? *old : 0.0;

    if (emit)
    {
        GVariant *d = pod_market_price_data(symbol, price, change, old_price);
        g_signal_emit_by_name(self, "event-fired", "on_price", d);
        if (had && price != old_price)
            g_signal_emit_by_name(self, "event-fired", "on_change", d);
        g_variant_unref(d);
    }

    market_check_alerts(self, symbol, price, emit);

    if (had)
        *old = price;
    else
    {
        gdouble *p = g_new(gdouble, 1);
        *p = price;
        g_hash_table_insert(self->prices, g_strdup(symbol), p);
    }
}

void
pod_market_handle_json(PodMarketModule *self, const gchar *json, gsize len,
                       gboolean emit)
{
    JsonParser *parser = json_parser_new();

    if (json_parser_load_from_data(parser, json, (gssize)len, NULL))
    {
        JsonNode *root = json_parser_get_root(parser);
        if (root != NULL && JSON_NODE_HOLDS_OBJECT(root))
        {
            JsonObject *o = json_node_get_object(root);
            GList      *ids = json_object_get_members(o);
            GList      *l;
            gchar      *change_key = g_strdup_printf("%s_24h_change",
                                                     self->currency);

            for (l = ids; l != NULL; l = l->next)
            {
                const gchar *id = l->data;
                JsonObject  *po = json_object_get_object_member(o, id);
                gdouble      price;
                gdouble      change;
                if (po == NULL)
                    continue;
                price = json_object_get_double_member_with_default(
                    po, self->currency, 0.0);
                change = json_object_get_double_member_with_default(
                    po, change_key, 0.0);
                pod_market_apply_price(self, id, price, change, emit);
            }
            g_free(change_key);
            g_list_free(ids);
        }
    }
    g_object_unref(parser);
}

static void
market_cb(GObject *src, GAsyncResult *res, gpointer user_data)
{
    PodMarketModule *self = POD_MARKET_MODULE(user_data);
    GBytes          *body;
    const gchar     *data;
    gsize            len;

    body = pod_http_send_and_read_finish(SOUP_SESSION(src), res, NULL);
    if (body == NULL)
        return;
    data = g_bytes_get_data(body, &len);
    pod_market_handle_json(self, data, len, TRUE);
    g_bytes_unref(body);
}

void
pod_market_query(PodMarketModule *self)
{
    SoupMessage *msg;
    gchar       *url;

    if (self->session == NULL)
        self->session = soup_session_new();

    url = g_strdup_printf("%s?ids=%s&vs_currencies=%s&include_24hr_change=true",
                          MARKET_CG_URL, self->ids, self->currency);
    msg = pod_http_message_new("GET", url, POD_HTTP_NO_CREDENTIALS);
    g_free(url);
    if (msg == NULL)
        return;
    soup_session_send_and_read_async(self->session, msg, G_PRIORITY_DEFAULT,
                                     NULL, market_cb, self);
    g_object_unref(msg);
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
market_poll_cb(gpointer user_data)
{
    PodMarketModule *self = POD_MARKET_MODULE(user_data);
    if (!self->monitoring)
        return G_SOURCE_REMOVE;
    pod_market_query(self);
    return G_SOURCE_CONTINUE;
}

static gboolean
pod_market_module_start(PodEventSource  *source,
                        GMainContext    *context,
                        GError         **error)
{
    PodMarketModule *self = POD_MARKET_MODULE(source);

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;
    pod_market_query(self);

    self->poll_source = g_timeout_source_new_seconds(self->poll_min * 60);
    g_source_set_callback(self->poll_source, market_poll_cb, self, NULL);
    g_source_attach(self->poll_source,
                    context != NULL ? context : g_main_context_default());

    self->monitoring = TRUE;
    g_message("Market: monitoring %s every %u min", self->ids, self->poll_min);
    return TRUE;
}

static void
pod_market_module_stop(PodEventSource *source)
{
    PodMarketModule *self = POD_MARKET_MODULE(source);

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;
    if (self->poll_source != NULL)
    {
        g_source_destroy(self->poll_source);
        g_source_unref(self->poll_source);
        self->poll_source = NULL;
    }
    g_message("Market: stopped monitoring");
}

static PodEventKind
pod_market_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_MARKET;
}

static const gchar *const *
pod_market_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static const PodEventDataFieldInfo *
pod_market_module_get_event_data_fields(PodEventSource *source,
                                        const gchar    *event_name,
                                        guint          *n_fields)
{
    static const PodEventDataFieldInfo fields[] = {
        { "symbol",     "string", "CoinGecko id" },
        { "price",      "number", "Current price (USD)" },
        { "change_24h", "number", "24h change percent" },
        { "previous",   "number", "Previous polled price" }
    };
    (void)source;
    (void)event_name;
    *n_fields = G_N_ELEMENTS(fields);
    return fields;
}

void
pod_market_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_market_module_start;
    iface->stop                  = pod_market_module_stop;
    iface->get_event_kind        = pod_market_module_get_event_kind;
    iface->get_supported_events  = pod_market_module_get_supported_events;
    iface->get_event_data_fields = pod_market_module_get_event_data_fields;
}
