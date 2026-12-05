/*
 * pod-market-module.c - Market module: helpers + GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Polls CoinGecko simple prices (no API key) and emits price + change events;
 * supports named price-threshold alerts.
 *
 * Source logic:  pod-market-source.c
 * Handler logic: pod-market-handler.c
 */

#include <podomation.h>
#include <string.h>

#include "pod-market-private.h"

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

void
pod_market_price_free(gpointer data)
{
    g_free(data);   /* gdouble* */
}

void
pod_market_alert_free(gpointer data)
{
    MktAlert *a = data;
    if (a == NULL)
        return;
    g_free(a->name);
    g_free(a->symbol);
    g_free(a);
}

GVariant *
pod_market_price_data(const gchar *symbol, gdouble price, gdouble change,
                      gdouble previous)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "symbol",
                          pod_variant_new_string_lossy(symbol != NULL ? symbol : ""));
    g_variant_builder_add(&b, "{sv}", "price", g_variant_new_double(price));
    g_variant_builder_add(&b, "{sv}", "change_24h",
                          g_variant_new_double(change));
    g_variant_builder_add(&b, "{sv}", "previous",
                          g_variant_new_double(previous));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodMarketModule, pod_market_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_market_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_market_module_event_handler_init))

enum
{
    PROP_0,
    PROP_IDS,
    PROP_POLL_MIN,
    N_MARKET_PROPERTIES
};

static GParamSpec *market_properties[N_MARKET_PROPERTIES] = { NULL };

static const gchar *
pod_market_module_get_name(PodModule *module)
{
    (void)module;
    return "market";
}

static const gchar *
pod_market_module_get_description(PodModule *module)
{
    (void)module;
    return "Crypto/market price source + handler (CoinGecko, no API key)";
}

static const gchar *
pod_market_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  market:\n"
        "    enabled: true\n";
}

static const gchar *
pod_market_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  market:\n"
        "    enabled: true\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new(ids, [poll_min])   Create a market source + handler\n"
        "    ids (string, required): comma-separated CoinGecko ids\n"
        "      (e.g. \"bitcoin,ethereum\")\n"
        "    poll_min (integer, optional): poll cadence. Default: 5 minutes.\n"
        "\n"
        "BACKEND\n"
        "  CoinGecko simple/price (no key). Prices are in USD.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_price          Per symbol, every poll\n"
        "  on_change         A symbol's price changed since the last poll\n"
        "  on_alert          A watched threshold was crossed\n"
        "  on_alert(SYMBOL)  ... for a specific symbol\n"
        "    Data: symbol, price, change_24h, previous\n"
        "\n"
        "HANDLERS\n"
        "  get_price   Return a symbol's cached price\n"
        "    Params: symbol (string, required)\n"
        "  watch       Register a price-threshold alert\n"
        "    Params: symbol (string), op (below|above), value (string)\n"
        "\n"
        "EXAMPLES\n"
        "  pod mkt = market->new(\"bitcoin,ethereum\");\n"
        "  start->on_tick => market->watch(\"bitcoin\", \"below\", \"50000\");\n"
        "  mkt->on_alert(\"bitcoin\") => ntfy->publish(\"BTC {mkt->price}\");\n"
        "  mkt->on_price where event->symbol == \"ethereum\"\n"
        "      => log->write_info(\"ETH {event->price}\");\n"
        "\n"
        "NOTES\n"
        "  - Arbitrary price thresholds use a where clause on on_price, or the\n"
        "    watch handler for named edge-triggered alerts (re-arm on recross).\n";
}

static gboolean
pod_market_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_market_module_deactivate(PodModule *module)
{
    PodMarketModule *self = POD_MARKET_MODULE(module);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_market_module_configure(PodModule *module, gpointer config)
{
    (void)module;
    (void)config;
}

static PodModule *
pod_market_module_create_instance(PodModule   *self,
                                  const gchar *constructor_name,
                                  GPtrArray   *constructor_args)
{
    const gchar *ids = "bitcoin";
    guint        poll = MARKET_DEFAULT_POLL_MIN;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
        ids = g_ptr_array_index(constructor_args, 0);
    if (constructor_args != NULL && constructor_args->len > 1)
    {
        guint64 v = g_ascii_strtoull(g_ptr_array_index(constructor_args, 1),
                                     NULL, 10);
        if (v > 0 && v <= G_MAXUINT)
            poll = (guint)v;
    }

    return POD_MODULE(g_object_new(POD_TYPE_MARKET_MODULE,
                                   "ids", ids, "poll-min", poll, NULL));
}

static const PodConstructorParamInfo market_constructor_params[] = {
    { "ids", "string", "Comma-separated CoinGecko ids", TRUE },
    { "poll_min", "integer", "Poll cadence in minutes. Default: 5.", FALSE }
};

static const PodConstructorParamInfo *
pod_market_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(market_constructor_params);
    return market_constructor_params;
}

static void
pod_market_module_get_property(GObject *object, guint prop_id,
                               GValue *value, GParamSpec *pspec)
{
    PodMarketModule *self = POD_MARKET_MODULE(object);
    switch (prop_id)
    {
    case PROP_IDS:      g_value_set_string(value, self->ids); break;
    case PROP_POLL_MIN: g_value_set_uint(value, self->poll_min); break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_market_module_set_property(GObject *object, guint prop_id,
                               const GValue *value, GParamSpec *pspec)
{
    PodMarketModule *self = POD_MARKET_MODULE(object);
    switch (prop_id)
    {
    case PROP_IDS:
        g_free(self->ids);
        self->ids = g_value_dup_string(value);
        break;
    case PROP_POLL_MIN:
        self->poll_min = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_market_module_dispose(GObject *object)
{
    PodMarketModule *self = POD_MARKET_MODULE(object);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
    g_clear_object(&self->session);
    g_clear_pointer(&self->ids, g_free);
    g_clear_pointer(&self->currency, g_free);
    g_clear_pointer(&self->prices, g_hash_table_unref);
    g_clear_pointer(&self->alerts, g_hash_table_unref);
    G_OBJECT_CLASS(pod_market_module_parent_class)->dispose(object);
}

static void
pod_market_module_class_init(PodMarketModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_market_module_get_property;
    object_class->set_property = pod_market_module_set_property;
    object_class->dispose      = pod_market_module_dispose;

    module_class->get_name           = pod_market_module_get_name;
    module_class->get_description    = pod_market_module_get_description;
    module_class->get_config_example = pod_market_module_get_config_example;
    module_class->get_help           = pod_market_module_get_help;
    module_class->activate           = pod_market_module_activate;
    module_class->deactivate         = pod_market_module_deactivate;
    module_class->configure          = pod_market_module_configure;
    module_class->create_instance    = pod_market_module_create_instance;
    module_class->get_constructor_params =
        pod_market_module_get_constructor_params;

    market_properties[PROP_IDS] =
        g_param_spec_string("ids", "Ids", "CoinGecko ids", "bitcoin",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);
    market_properties[PROP_POLL_MIN] =
        g_param_spec_uint("poll-min", "Poll minutes", "Poll cadence (minutes)",
                          1, G_MAXUINT, MARKET_DEFAULT_POLL_MIN,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_MARKET_PROPERTIES,
                                      market_properties);
}

static void
pod_market_module_init(PodMarketModule *self)
{
    self->ids         = g_strdup("bitcoin");
    self->currency    = g_strdup("usd");
    self->poll_min    = MARKET_DEFAULT_POLL_MIN;
    self->monitoring  = FALSE;
    self->context     = NULL;
    self->session     = NULL;
    self->poll_source = NULL;
    self->prices = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
                                         pod_market_price_free);
    self->alerts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
                                         pod_market_alert_free);
}

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_MARKET_MODULE;
}
