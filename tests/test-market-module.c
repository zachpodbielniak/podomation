/*
 * test-market-module.c - Unit tests for PodMarketModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <podomation.h>
#include <string.h>

#include "../modules/market/pod-market-source.c"
#include "../modules/market/pod-market-handler.c"
#include "../modules/market/pod-market-module.c"

static guint strv_count(const gchar *const *a)
{ guint i = 0; if (!a) return 0; while (a[i]) i++; return i; }
static gboolean strv_has(const gchar *const *a, const gchar *n)
{ guint i; if (!a) return FALSE; for (i = 0; a[i]; i++) if (!g_strcmp0(a[i], n)) return TRUE; return FALSE; }

typedef struct { GPtrArray *names; } EventLog;
static void on_event_log(PodEventSource *s, const gchar *name, GVariant *d, gpointer ud)
{ EventLog *l = ud; (void)s; (void)d; g_ptr_array_add(l->names, g_strdup(name)); }
static guint log_count(EventLog *l, const gchar *n)
{ guint i, c = 0; for (i = 0; i < l->names->len; i++) if (!g_strcmp0(g_ptr_array_index(l->names, i), n)) c++; return c; }
static void log_clear(EventLog *l) { g_ptr_array_set_size(l->names, 0); }

static PodMarketModule *
mkt_new_log(EventLog *log, gulong *id)
{
    PodMarketModule *m = g_object_new(POD_TYPE_MARKET_MODULE, NULL);
    log->names = g_ptr_array_new_with_free_func(g_free);
    *id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), log);
    return m;
}
static void mkt_free_log(PodMarketModule *m, EventLog *log, gulong id)
{ g_signal_handler_disconnect(m, id); g_ptr_array_unref(log->names); g_object_unref(m); }

static void
do_watch(PodMarketModule *m, const gchar *sym, const gchar *op, const gchar *val)
{
    GVariant *p = g_variant_ref_sink(g_variant_new("(sss)", sym, op, val));
    pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "watch", NULL, p, NULL);
    g_variant_unref(p);
}

/* ----- introspection ----- */

static void test_mkt_type(void)
{
    g_assert_cmpstr(g_type_name(pod_market_module_get_type()), ==, "PodMarketModule");
    g_assert_true(pod_module_register() == POD_TYPE_MARKET_MODULE);
    g_assert_true(g_type_parent(POD_TYPE_MARKET_MODULE) == POD_TYPE_MODULE);
}

static void test_mkt_interfaces(void)
{
    PodMarketModule *m = g_object_new(POD_TYPE_MARKET_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "market");
    g_object_unref(m);
}

static void test_mkt_events_handlers(void)
{
    PodMarketModule *m = g_object_new(POD_TYPE_MARKET_MODULE, NULL);
    const gchar *const *e = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    const gchar *const *h = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    guint n = 0;
    g_assert_cmpuint(strv_count(e), ==, 3);
    g_assert_true(strv_has(e, "on_price"));
    g_assert_true(strv_has(e, "on_alert"));
    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)), ==,
                    POD_EVENT_KIND_MARKET);
    g_assert_nonnull(pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                     "on_price", &n));
    g_assert_cmpuint(n, ==, 4);
    g_assert_cmpuint(strv_count(h), ==, 2);
    g_assert_true(strv_has(h, "watch"));
    g_object_unref(m);
}

static void test_mkt_constructor(void)
{
    PodMarketModule *t = g_object_new(POD_TYPE_MARKET_MODULE, NULL);
    const PodConstructorParamInfo *p;
    guint n = 0;
    GPtrArray *args;
    PodModule *inst;
    gchar *ids = NULL;
    guint poll = 0;

    p = pod_module_get_constructor_params(POD_MODULE(t), &n);
    g_assert_cmpuint(n, ==, 2);
    g_assert_cmpstr(p[0].name, ==, "ids");

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("bitcoin,ethereum"));
    g_ptr_array_add(args, g_strdup("10"));
    inst = pod_module_create_instance(POD_MODULE(t), "new", args);
    g_object_get(inst, "ids", &ids, "poll-min", &poll, NULL);
    g_assert_cmpstr(ids, ==, "bitcoin,ethereum");
    g_assert_cmpuint(poll, ==, 10);
    g_free(ids);
    g_object_unref(inst);
    g_ptr_array_unref(args);
    g_object_unref(t);
}

static void test_mkt_help(void)
{
    PodMarketModule *m = g_object_new(POD_TYPE_MARKET_MODULE, NULL);
    const gchar *h = pod_module_get_help(POD_MODULE(m));
    g_assert_true(strstr(h, "EVENTS") != NULL);
    g_assert_true(strstr(h, "on_alert") != NULL);
    g_assert_true(strstr(pod_module_get_config_example(POD_MODULE(m)), "market:") != NULL);
    g_object_unref(m);
}

/* ----- JSON ----- */

static void test_mkt_handle_json(void)
{
    EventLog log; gulong id;
    PodMarketModule *m = mkt_new_log(&log, &id);
    const gchar *json =
        "{\"bitcoin\":{\"usd\":50000.0,\"usd_24h_change\":2.5},"
        "\"ethereum\":{\"usd\":3000.0,\"usd_24h_change\":-1.0}}";

    pod_market_handle_json(m, json, strlen(json), TRUE);
    g_assert_cmpuint(log_count(&log, "on_price"), ==, 2);   /* two symbols */
    g_assert_cmpuint(log_count(&log, "on_change"), ==, 0);  /* first time */

    mkt_free_log(m, &log, id);
}

/* ----- price/change state machine ----- */

static void test_mkt_change(void)
{
    EventLog log; gulong id;
    PodMarketModule *m = mkt_new_log(&log, &id);

    pod_market_apply_price(m, "bitcoin", 50000, 2.5, TRUE);
    g_assert_cmpuint(log_count(&log, "on_price"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_change"), ==, 0);

    log_clear(&log);
    pod_market_apply_price(m, "bitcoin", 51000, 2.5, TRUE);
    g_assert_cmpuint(log_count(&log, "on_change"), ==, 1);

    log_clear(&log);
    pod_market_apply_price(m, "bitcoin", 51000, 2.5, TRUE);   /* unchanged */
    g_assert_cmpuint(log_count(&log, "on_change"), ==, 0);

    mkt_free_log(m, &log, id);
}

/* ----- alerts ----- */

static void test_mkt_alert(void)
{
    EventLog log; gulong id;
    PodMarketModule *m = mkt_new_log(&log, &id);

    do_watch(m, "bitcoin", "below", "50000");

    pod_market_apply_price(m, "bitcoin", 51000, 0, TRUE);   /* above => no alert */
    g_assert_cmpuint(log_count(&log, "on_alert"), ==, 0);

    pod_market_apply_price(m, "bitcoin", 49000, 0, TRUE);   /* crossed below */
    g_assert_cmpuint(log_count(&log, "on_alert"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_alert(bitcoin)"), ==, 1);

    pod_market_apply_price(m, "bitcoin", 48000, 0, TRUE);   /* still below */
    g_assert_cmpuint(log_count(&log, "on_alert"), ==, 1);   /* no re-fire */

    /* recross up then back down => re-arm */
    pod_market_apply_price(m, "bitcoin", 52000, 0, TRUE);
    pod_market_apply_price(m, "bitcoin", 49000, 0, TRUE);
    g_assert_cmpuint(log_count(&log, "on_alert"), ==, 2);

    mkt_free_log(m, &log, id);
}

/* ----- handler ----- */

static void test_mkt_get_price(void)
{
    PodMarketModule *m = g_object_new(POD_TYPE_MARKET_MODULE, NULL);
    GVariant *p = g_variant_ref_sink(g_variant_new("(s)", "bitcoin"));
    GVariant *res = NULL;
    gdouble price = -1;
    gboolean ok;

    pod_market_apply_price(m, "bitcoin", 42000, 0, FALSE);
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "get_price",
                                        NULL, p, &res);
    g_assert_true(ok);
    g_assert_true(g_variant_lookup(res, "price", "d", &price));
    g_assert_cmpfloat(price, ==, 42000.0);
    g_variant_unref(res);
    g_variant_unref(p);
    g_object_unref(m);
}

static void test_mkt_watch_missing_arg(void)
{
    PodMarketModule *m = g_object_new(POD_TYPE_MARKET_MODULE, NULL);
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*requires*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "watch", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

static void test_mkt_unknown_handler(void)
{
    PodMarketModule *m = g_object_new(POD_TYPE_MARKET_MODULE, NULL);
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*unsupported*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "nope", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/market/type", test_mkt_type);
    g_test_add_func("/market/interfaces", test_mkt_interfaces);
    g_test_add_func("/market/events-handlers", test_mkt_events_handlers);
    g_test_add_func("/market/constructor", test_mkt_constructor);
    g_test_add_func("/market/help", test_mkt_help);
    g_test_add_func("/market/handle-json", test_mkt_handle_json);
    g_test_add_func("/market/change", test_mkt_change);
    g_test_add_func("/market/alert", test_mkt_alert);
    g_test_add_func("/market/get-price", test_mkt_get_price);
    g_test_add_func("/market/watch-missing-arg", test_mkt_watch_missing_arg);
    g_test_add_func("/market/unknown-handler", test_mkt_unknown_handler);
    return g_test_run();
}
