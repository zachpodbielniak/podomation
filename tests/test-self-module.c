/*
 * test-self-module.c - Unit tests for the built-in `self` module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

/*
 * Build a positional parameter tuple, the shape the engine produces for
 * self->set("k", "v").
 */
static GVariant *
make_positional(const gchar *first, ...)
{
    GVariantBuilder  builder;
    va_list          args;
    const gchar     *arg;

    g_variant_builder_init(&builder, G_VARIANT_TYPE_TUPLE);

    if (first != NULL)
    {
        g_variant_builder_add_value(&builder, g_variant_new_string(first));

        va_start(args, first);
        while ((arg = va_arg(args, const gchar *)) != NULL)
            g_variant_builder_add_value(&builder, g_variant_new_string(arg));
        va_end(args);
    }

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * Build an a{sv} parameter dict, the shape the engine produces for
 * self->set(key: "k", value: "v"). Both shapes must work: the DSL lets
 * an author pick either, and pod_params_* is what smooths that over.
 */
static GVariant *
make_kwargs(const gchar *first_key, ...)
{
    GVariantBuilder  builder;
    va_list          args;
    const gchar     *key;
    const gchar     *value;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    if (first_key != NULL)
    {
        va_start(args, first_key);

        key   = first_key;
        value = va_arg(args, const gchar *);

        while (key != NULL && value != NULL)
        {
            g_variant_builder_add(&builder, "{sv}", key,
                                  g_variant_new_string(value));

            key = va_arg(args, const gchar *);
            if (key == NULL)
                break;
            value = va_arg(args, const gchar *);
        }

        va_end(args);
    }

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * Read one string field out of an a{sv} result.
 */
static gchar *
result_field(GVariant *result, const gchar *name)
{
    const gchar *value = NULL;

    if (result == NULL)
        return NULL;

    if (!g_variant_lookup(result, name, "&s", &value))
        return NULL;

    return g_strdup(value);
}

/*
 * Read a key out of one of the nested store dicts in a self info variant.
 */
static gchar *
info_store_value(GVariant    *info,
                 const gchar *store,
                 const gchar *key)
{
    g_autoptr(GVariant) dict = NULL;
    const gchar        *value = NULL;

    dict = g_variant_lookup_value(info, store, G_VARIANT_TYPE("a{sv}"));
    if (dict == NULL)
        return NULL;

    {
        g_autoptr(GVariant) entry = NULL;

        entry = g_variant_lookup_value(dict, key, G_VARIANT_TYPE_STRING);
        if (entry == NULL)
            return NULL;

        value = g_variant_get_string(entry, NULL);

        return g_strdup(value);
    }
}

/* ------------------------------------------------------------------ */
/* Registration and identity                                           */
/* ------------------------------------------------------------------ */

static void
test_self_registered_by_default(void)
{
    g_autoptr(PodModuleManager) mgr = NULL;
    PodModule                  *mod;

    /* self is built into the library, so it must be present in a manager
     * that has never been pointed at a module directory. */
    mgr = pod_module_manager_new();

    mod = pod_module_manager_get_module(mgr, "self");
    g_assert_nonnull(mod);
    g_assert_true(POD_IS_SELF_MODULE(mod));
    g_assert_cmpstr(pod_module_get_name(mod), ==, "self");
    g_assert_nonnull(pod_module_get_description(mod));
}

static void
test_self_is_handler_only(void)
{
    g_autoptr(PodSelfModule) mod = NULL;

    mod = pod_self_module_new();

    /* Handler-only: self answers calls, it never emits events, so it can
     * never appear on the left of '=>'. */
    g_assert_true(POD_IS_EVENT_HANDLER(mod));
    g_assert_false(POD_IS_EVENT_SOURCE(mod));
}

static void
test_self_help_sections(void)
{
    g_autoptr(PodSelfModule) mod = NULL;
    const gchar             *help;

    mod  = pod_self_module_new();
    help = pod_module_get_help(POD_MODULE(mod));

    g_assert_nonnull(help);
    g_assert_nonnull(strstr(help, "CONFIG"));
    g_assert_nonnull(strstr(help, "CONSTRUCTOR"));
    g_assert_nonnull(strstr(help, "EVENTS (source)"));
    g_assert_nonnull(strstr(help, "HANDLERS"));
    g_assert_nonnull(strstr(help, "EXAMPLES"));
    g_assert_nonnull(strstr(help, "NOTES"));

    g_assert_nonnull(pod_module_get_config_example(POD_MODULE(mod)));
}

/* ------------------------------------------------------------------ */
/* Introspection                                                       */
/* ------------------------------------------------------------------ */

static void
test_self_supported_handlers(void)
{
    g_autoptr(PodSelfModule) mod = NULL;
    const gchar *const      *handlers;
    guint                    n;

    mod      = pod_self_module_new();
    handlers = pod_event_handler_get_supported_handlers(
        POD_EVENT_HANDLER(mod));

    g_assert_nonnull(handlers);

    for (n = 0; handlers[n] != NULL; n++)
        ;

    g_assert_cmpuint(n, ==, 10);
    g_assert_cmpstr(handlers[0], ==, "set");
    g_assert_cmpstr(handlers[1], ==, "get");
    g_assert_cmpstr(handlers[9], ==, "step");
}

static void
test_self_handler_params(void)
{
    g_autoptr(PodSelfModule)   mod = NULL;
    const PodHandlerParamInfo *params;
    guint                      n = 0;

    mod = pod_self_module_new();

    /* The declared order is load-bearing: pod_params_get_string(params,
     * name, index) resolves a positional argument by that index. */
    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(mod),
                                                  "set", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 3);
    g_assert_cmpstr(params[0].name, ==, "key");
    g_assert_cmpstr(params[1].name, ==, "value");
    g_assert_cmpstr(params[2].name, ==, "scope");
    g_assert_true(params[0].required);
    g_assert_false(params[2].required);

    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(mod),
                                                  "get", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 3);
    g_assert_cmpstr(params[1].name, ==, "fallback");

    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(mod),
                                                  "step", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(params[0].name, ==, "index");

    /* info and history take nothing */
    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(mod),
                                                  "info", &n);
    g_assert_null(params);
    g_assert_cmpuint(n, ==, 0);
}

static void
test_self_handler_return_fields(void)
{
    g_autoptr(PodSelfModule)    mod = NULL;
    const PodHandlerReturnInfo *fields;
    guint                       n = 0;
    guint                       i;
    gboolean                    saw_trace_id = FALSE;

    mod = pod_self_module_new();

    fields = pod_event_handler_get_handler_return_fields(
        POD_EVENT_HANDLER(mod), "get", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 4);

    /* info's return fields double as the named-entity list the language
     * server completes for {self->...}, so event_trace_id must be there. */
    fields = pod_event_handler_get_handler_return_fields(
        POD_EVENT_HANDLER(mod), "info", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, >, 0);

    for (i = 0; i < n; i++)
    {
        if (g_strcmp0(fields[i].name, "event_trace_id") == 0)
            saw_trace_id = TRUE;
    }
    g_assert_true(saw_trace_id);

    fields = pod_event_handler_get_handler_return_fields(
        POD_EVENT_HANDLER(mod), "nope", &n);
    g_assert_null(fields);
    g_assert_cmpuint(n, ==, 0);
}

/* ------------------------------------------------------------------ */
/* Context: identity and lifespan                                      */
/* ------------------------------------------------------------------ */

static void
test_context_trace_ids_are_unique(void)
{
    PodSelfPodStates *states;
    PodSelfContext   *a;
    PodSelfContext   *b;

    states = pod_self_pod_states_new();
    a = pod_self_context_new("on_tick", "timer", 1, states);
    b = pod_self_context_new("on_tick", "timer", 2, states);

    g_assert_nonnull(pod_self_context_get_event_trace_id(a));
    g_assert_cmpstr(pod_self_context_get_event_trace_id(a), !=, "");
    g_assert_cmpstr(pod_self_context_get_event_trace_id(a), !=,
                    pod_self_context_get_event_trace_id(b));

    pod_self_context_unref(a);
    pod_self_context_unref(b);
    pod_self_pod_states_free(states);
}

static void
test_pod_ids_are_stable_and_distinct(void)
{
    PodSelfPodStates *states;
    g_autofree gchar *first = NULL;

    states = pod_self_pod_states_new();

    first = g_strdup(pod_self_pod_states_get_id(states, "a"));

    g_assert_nonnull(first);
    g_assert_cmpstr(first, ==, pod_self_pod_states_get_id(states, "a"));
    g_assert_cmpstr(first, !=, pod_self_pod_states_get_id(states, "b"));

    pod_self_pod_states_free(states);
}

static void
test_chain_store_dies_with_the_chain(void)
{
    PodSelfPodStates *states;
    PodSelfContext   *first;
    PodSelfContext   *second;

    states = pod_self_pod_states_new();

    first = pod_self_context_new("on_tick", "timer", 1, states);
    pod_self_context_set_pod(first, "a");
    pod_self_context_store_set(first, POD_SELF_STORE_CHAIN, "k", "v");
    pod_self_context_store_set(first, POD_SELF_STORE_POD, "p", "kept");
    g_assert_cmpstr(
        pod_self_context_store_get(first, POD_SELF_STORE_CHAIN, "k"),
        ==, "v");
    pod_self_context_unref(first);

    /* A new chain for the same pod: the chain store is gone, the pod
     * store is not. That difference is the whole point of the split. */
    second = pod_self_context_new("on_tick", "timer", 2, states);
    pod_self_context_set_pod(second, "a");
    g_assert_null(
        pod_self_context_store_get(second, POD_SELF_STORE_CHAIN, "k"));
    g_assert_cmpstr(
        pod_self_context_store_get(second, POD_SELF_STORE_POD, "p"),
        ==, "kept");

    pod_self_context_unref(second);
    pod_self_pod_states_free(states);
}

static void
test_pod_stores_are_isolated(void)
{
    PodSelfPodStates *states;
    PodSelfContext   *ctx;

    states = pod_self_pod_states_new();
    ctx    = pod_self_context_new("on_tick", "timer", 1, states);

    /* One chain can move between pods when the DSL uses statement-based
     * dispatch, so the pod store is resolved through the current pod
     * name on every access rather than captured once. */
    pod_self_context_set_pod(ctx, "a");
    pod_self_context_store_set(ctx, POD_SELF_STORE_POD, "n", "1");

    pod_self_context_set_pod(ctx, "b");
    g_assert_null(pod_self_context_store_get(ctx, POD_SELF_STORE_POD, "n"));
    pod_self_context_store_set(ctx, POD_SELF_STORE_POD, "n", "99");

    pod_self_context_set_pod(ctx, "a");
    g_assert_cmpstr(
        pod_self_context_store_get(ctx, POD_SELF_STORE_POD, "n"), ==, "1");

    /* The chain store, by contrast, is shared across the whole chain. */
    pod_self_context_set_pod(ctx, "a");
    pod_self_context_store_set(ctx, POD_SELF_STORE_CHAIN, "shared", "yes");
    pod_self_context_set_pod(ctx, "b");
    g_assert_cmpstr(
        pod_self_context_store_get(ctx, POD_SELF_STORE_CHAIN, "shared"),
        ==, "yes");

    pod_self_context_unref(ctx);
    pod_self_pod_states_free(states);
}

static void
test_store_unset_clear_and_keys(void)
{
    PodSelfPodStates *states;
    PodSelfContext   *ctx;
    g_auto(GStrv)     keys = NULL;

    states = pod_self_pod_states_new();
    ctx    = pod_self_context_new("on_tick", "timer", 1, states);

    pod_self_context_store_set(ctx, POD_SELF_STORE_CHAIN, "zebra", "1");
    pod_self_context_store_set(ctx, POD_SELF_STORE_CHAIN, "alpha", "2");
    pod_self_context_store_set(ctx, POD_SELF_STORE_CHAIN, "mango", "3");

    /* Keys come back sorted, so output is reproducible between runs. */
    keys = pod_self_context_store_keys(ctx, POD_SELF_STORE_CHAIN);
    g_assert_cmpuint(g_strv_length(keys), ==, 3);
    g_assert_cmpstr(keys[0], ==, "alpha");
    g_assert_cmpstr(keys[1], ==, "mango");
    g_assert_cmpstr(keys[2], ==, "zebra");

    g_assert_true(
        pod_self_context_store_unset(ctx, POD_SELF_STORE_CHAIN, "mango"));
    g_assert_false(
        pod_self_context_store_unset(ctx, POD_SELF_STORE_CHAIN, "mango"));

    g_assert_cmpuint(
        pod_self_context_store_clear(ctx, POD_SELF_STORE_CHAIN), ==, 2);
    g_assert_cmpuint(
        pod_self_context_store_clear(ctx, POD_SELF_STORE_CHAIN), ==, 0);

    pod_self_context_unref(ctx);
    pod_self_pod_states_free(states);
}

/* ------------------------------------------------------------------ */
/* Step history                                                        */
/* ------------------------------------------------------------------ */

static GVariant *
make_step_result(const gchar *field, const gchar *value)
{
    GVariantBuilder builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", field,
                          g_variant_new_string(value));

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

static void
test_step_history_records_and_indexes(void)
{
    PodSelfPodStates    *states;
    PodSelfContext      *ctx;
    g_autoptr(GVariant)  r1 = NULL;
    g_autoptr(GVariant)  r2 = NULL;
    g_autoptr(GVariant)  step = NULL;
    g_autofree gchar    *handler = NULL;
    g_autofree gchar    *found = NULL;

    states = pod_self_pod_states_new();
    ctx    = pod_self_context_new("on_tick", "timer", 1, states);
    pod_self_context_set_pod(ctx, "a");

    r1 = make_step_result("value", "one");
    r2 = make_step_result("status_code", "200");

    pod_self_context_record_step(ctx, "a", "on_tick", "text", "word_count",
                                 TRUE, 120, r1);
    pod_self_context_record_step(ctx, "a", "on_tick", "network", "http_get",
                                 TRUE, 4500, r2);

    g_assert_cmpuint(pod_self_context_get_step_count(ctx), ==, 2);

    /* Positive index counts forward from the first step. */
    step = pod_self_context_build_step(ctx, 0);
    g_variant_ref_sink(step);
    handler = result_field(step, "handler");
    g_assert_cmpstr(handler, ==, "word_count");
    g_clear_pointer(&handler, g_free);
    g_clear_pointer(&step, g_variant_unref);

    /* -1 is the newest step, which is how {self->last[...]} is defined. */
    step = pod_self_context_build_step(ctx, -1);
    g_variant_ref_sink(step);
    handler = result_field(step, "handler");
    g_assert_cmpstr(handler, ==, "http_get");
    g_clear_pointer(&handler, g_free);
    g_clear_pointer(&step, g_variant_unref);

    /* Out of range reports found=false rather than failing. */
    step = pod_self_context_build_step(ctx, 42);
    g_variant_ref_sink(step);
    found = result_field(step, "found");
    g_assert_cmpstr(found, ==, "false");

    pod_self_context_unref(ctx);
    pod_self_pod_states_free(states);
}

static void
test_step_history_respects_the_cap(void)
{
    PodSelfPodStates    *states;
    PodSelfContext      *ctx;
    g_autofree gchar    *json = NULL;
    guint                i;

    states = pod_self_pod_states_new();
    ctx    = pod_self_context_new("on_tick", "timer", 1, states);
    pod_self_context_set_max_history(ctx, 2);

    for (i = 0; i < 5; i++)
        pod_self_context_record_step(ctx, "a", "on_tick", "log",
                                     "write_info", TRUE, 10, NULL);

    /* The count keeps going past the cap so the number stays honest;
     * only the retained history is bounded. */
    g_assert_cmpuint(pod_self_context_get_step_count(ctx), ==, 5);

    json = pod_self_context_build_history_json(ctx);
    g_assert_nonnull(json);
    g_assert_nonnull(strstr(json, "\"index\":0"));
    g_assert_nonnull(strstr(json, "\"index\":1"));
    g_assert_null(strstr(json, "\"index\":2"));

    pod_self_context_unref(ctx);
    pod_self_pod_states_free(states);
}

/* ------------------------------------------------------------------ */
/* Scope integration                                                   */
/* ------------------------------------------------------------------ */

static void
test_sync_scope_injects_self_and_aliases(void)
{
    PodSelfPodStates *states;
    PodSelfContext   *ctx;
    GHashTable       *scope;
    GVariant         *self_var;
    g_autofree gchar *interpolated = NULL;
    g_autofree gchar *aliased = NULL;

    states = pod_self_pod_states_new();
    ctx    = pod_self_context_new("on_tick", "timer", 7, states);
    pod_self_context_set_pod(ctx, "a");
    pod_self_context_store_set(ctx, POD_SELF_STORE_CHAIN, "stage", "done");
    pod_self_context_store_set(ctx, POD_SELF_STORE_POD, "n", "3");

    scope = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
                                  (GDestroyNotify)g_variant_unref);

    pod_self_context_sync_scope(ctx, scope);

    self_var = g_hash_table_lookup(scope, "self");
    g_assert_nonnull(self_var);
    g_assert_nonnull(g_hash_table_lookup(scope, "self_chain"));
    g_assert_nonnull(g_hash_table_lookup(scope, "self_pod"));

    /* The nested form is what interpolation reads. */
    interpolated = pod_interpolate_string(
        "{self->event_name}/{self->pod_name}/{self->event_seq}/"
        "{self->chain[stage]}/{self->pod[n]}", scope);
    g_assert_cmpstr(interpolated, ==, "on_tick/a/7/done/3");

    /* The flat aliases exist because a `where` guard compares a single
     * name->property pair and has no index operator. */
    aliased = pod_interpolate_string("{self_chain->stage}/{self_pod->n}",
                                     scope);
    g_assert_cmpstr(aliased, ==, "done/3");

    g_hash_table_unref(scope);
    pod_self_context_unref(ctx);
    pod_self_pod_states_free(states);
}

static void
test_sync_scope_sees_later_writes(void)
{
    PodSelfPodStates *states;
    PodSelfContext   *ctx;
    GHashTable       *scope;
    g_autofree gchar *before = NULL;
    g_autofree gchar *after = NULL;

    states = pod_self_pod_states_new();
    ctx    = pod_self_context_new("on_tick", "timer", 1, states);
    pod_self_context_set_pod(ctx, "a");

    scope = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
                                  (GDestroyNotify)g_variant_unref);

    pod_self_context_sync_scope(ctx, scope);
    pod_self_context_store_set(ctx, POD_SELF_STORE_CHAIN, "k", "v");

    /* A GVariant is a snapshot, so the stale scope still shows nothing.
     * This is exactly why the engine re-syncs before every binding, pipe
     * stage and statement rather than injecting once per event. */
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*");
    before = pod_interpolate_string("{self->chain[k]}", scope);
    g_test_assert_expected_messages();
    g_assert_cmpstr(before, ==, "");

    pod_self_context_sync_scope(ctx, scope);
    after = pod_interpolate_string("{self->chain[k]}", scope);
    g_assert_cmpstr(after, ==, "v");

    g_hash_table_unref(scope);
    pod_self_context_unref(ctx);
    pod_self_pod_states_free(states);
}

static void
test_build_info_reports_last_step(void)
{
    PodSelfPodStates    *states;
    PodSelfContext      *ctx;
    g_autoptr(GVariant)  result = NULL;
    g_autoptr(GVariant)  info = NULL;
    g_autofree gchar    *last_handler = NULL;
    g_autofree gchar    *last_field = NULL;
    g_autofree gchar    *pod_id = NULL;

    states = pod_self_pod_states_new();
    ctx    = pod_self_context_new("on_tick", "timer", 1, states);
    pod_self_context_set_pod(ctx, "a");

    result = make_step_result("status_code", "204");
    pod_self_context_record_step(ctx, "a", "on_tick", "network", "http_get",
                                 TRUE, 900, result);

    info = g_variant_ref_sink(pod_self_context_build_info(ctx));

    last_handler = result_field(info, "last_handler");
    g_assert_cmpstr(last_handler, ==, "network->http_get");

    /* {self->last[field]} reaches the previous handler's output without
     * having to name its result variable. */
    last_field = info_store_value(info, "last", "status_code");
    g_assert_cmpstr(last_field, ==, "204");

    pod_id = result_field(info, "pod_id");
    g_assert_cmpstr(pod_id, ==, pod_self_pod_states_get_id(states, "a"));

    pod_self_context_unref(ctx);
    pod_self_pod_states_free(states);
}

/* ------------------------------------------------------------------ */
/* Handler dispatch                                                    */
/* ------------------------------------------------------------------ */

static void
test_invoke_set_and_get(void)
{
    g_autoptr(PodSelfModule) mod = NULL;
    PodSelfPodStates        *states;
    PodSelfContext          *ctx;
    g_autoptr(GVariant)      params = NULL;
    g_autoptr(GVariant)      params2 = NULL;
    g_autoptr(GVariant)      params3 = NULL;
    GVariant                *result = NULL;
    g_autofree gchar        *field = NULL;

    mod    = pod_self_module_new();
    states = pod_self_pod_states_new();
    ctx    = pod_self_context_new("on_tick", "timer", 1, states);
    pod_self_context_set_pod(ctx, "a");

    /* Keyword form */
    params = make_kwargs("key", "stage", "value", "one", NULL);
    g_assert_true(pod_self_module_invoke(mod, ctx, "set", params, &result));

    field = result_field(result, "replaced");
    g_assert_cmpstr(field, ==, "false");
    g_clear_pointer(&field, g_free);
    g_clear_pointer(&result, g_variant_unref);

    /* Positional form must behave identically */
    params2 = make_positional("stage", "two", NULL);
    g_assert_true(pod_self_module_invoke(mod, ctx, "set", params2, &result));

    field = result_field(result, "previous");
    g_assert_cmpstr(field, ==, "one");
    g_clear_pointer(&field, g_free);
    field = result_field(result, "replaced");
    g_assert_cmpstr(field, ==, "true");
    g_clear_pointer(&field, g_free);
    g_clear_pointer(&result, g_variant_unref);

    params3 = make_kwargs("key", "stage", NULL);
    g_assert_true(pod_self_module_invoke(mod, ctx, "get", params3, &result));

    field = result_field(result, "value");
    g_assert_cmpstr(field, ==, "two");
    g_clear_pointer(&field, g_free);
    field = result_field(result, "found");
    g_assert_cmpstr(field, ==, "true");
    g_clear_pointer(&result, g_variant_unref);

    pod_self_context_unref(ctx);
    pod_self_pod_states_free(states);
}

static void
test_invoke_get_falls_back(void)
{
    g_autoptr(PodSelfModule) mod = NULL;
    PodSelfPodStates        *states;
    PodSelfContext          *ctx;
    g_autoptr(GVariant)      params = NULL;
    GVariant                *result = NULL;
    g_autofree gchar        *value = NULL;
    g_autofree gchar        *found = NULL;

    mod    = pod_self_module_new();
    states = pod_self_pod_states_new();
    ctx    = pod_self_context_new("on_tick", "timer", 1, states);

    params = make_kwargs("key", "missing", "fallback", "default", NULL);
    g_assert_true(pod_self_module_invoke(mod, ctx, "get", params, &result));

    value = result_field(result, "value");
    found = result_field(result, "found");
    g_assert_cmpstr(value, ==, "default");
    g_assert_cmpstr(found, ==, "false");

    g_variant_unref(result);
    pod_self_context_unref(ctx);
    pod_self_pod_states_free(states);
}

static void
test_invoke_incr(void)
{
    g_autoptr(PodSelfModule) mod = NULL;
    PodSelfPodStates        *states;
    PodSelfContext          *ctx;
    g_autoptr(GVariant)      once = NULL;
    g_autoptr(GVariant)      by_five = NULL;
    GVariant                *result = NULL;
    g_autofree gchar        *value = NULL;
    g_autofree gchar        *previous = NULL;

    mod    = pod_self_module_new();
    states = pod_self_pod_states_new();
    ctx    = pod_self_context_new("on_tick", "timer", 1, states);
    pod_self_context_set_pod(ctx, "a");

    /* An unset counter starts at zero, so no priming step is needed. */
    once = make_kwargs("key", "n", NULL);
    g_assert_true(pod_self_module_invoke(mod, ctx, "incr", once, &result));
    value = result_field(result, "value");
    previous = result_field(result, "previous");
    g_assert_cmpstr(value, ==, "1");
    g_assert_cmpstr(previous, ==, "0");
    g_clear_pointer(&value, g_free);
    g_clear_pointer(&previous, g_free);
    g_clear_pointer(&result, g_variant_unref);

    by_five = make_kwargs("key", "n", "by", "5", "scope", "chain", NULL);
    g_assert_true(pod_self_module_invoke(mod, ctx, "incr", by_five, &result));
    value = result_field(result, "value");
    previous = result_field(result, "previous");
    g_assert_cmpstr(value, ==, "6");
    g_assert_cmpstr(previous, ==, "1");
    g_variant_unref(result);

    pod_self_context_unref(ctx);
    pod_self_pod_states_free(states);
}

static void
test_invoke_scope_routes_to_the_right_store(void)
{
    g_autoptr(PodSelfModule) mod = NULL;
    PodSelfPodStates        *states;
    PodSelfContext          *ctx;
    g_autoptr(GVariant)      params = NULL;
    GVariant                *result = NULL;

    mod    = pod_self_module_new();
    states = pod_self_pod_states_new();
    ctx    = pod_self_context_new("on_tick", "timer", 1, states);
    pod_self_context_set_pod(ctx, "a");

    params = make_kwargs("key", "k", "value", "v", "scope", "pod", NULL);
    g_assert_true(pod_self_module_invoke(mod, ctx, "set", params, &result));
    g_variant_unref(result);

    g_assert_cmpstr(pod_self_context_store_get(ctx, POD_SELF_STORE_POD, "k"),
                    ==, "v");
    g_assert_null(
        pod_self_context_store_get(ctx, POD_SELF_STORE_CHAIN, "k"));

    pod_self_context_unref(ctx);
    pod_self_pod_states_free(states);
}

static void
test_invoke_rejects_bad_input(void)
{
    g_autoptr(PodSelfModule) mod = NULL;
    PodSelfPodStates        *states;
    PodSelfContext          *ctx;
    g_autoptr(GVariant)      bad_scope = NULL;
    g_autoptr(GVariant)      no_key = NULL;
    g_autoptr(GVariant)      ok_params = NULL;

    mod    = pod_self_module_new();
    states = pod_self_pod_states_new();
    ctx    = pod_self_context_new("on_tick", "timer", 1, states);

    /* A typo'd scope would otherwise write to the wrong lifespan and go
     * unnoticed, so it fails the call instead of guessing. */
    bad_scope = make_kwargs("key", "k", "value", "v", "scope", "poddd", NULL);
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*unknown scope*");
    g_assert_false(pod_self_module_invoke(mod, ctx, "set", bad_scope, NULL));
    g_test_assert_expected_messages();

    no_key = make_kwargs("value", "v", NULL);
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*requires a key*");
    g_assert_false(pod_self_module_invoke(mod, ctx, "set", no_key, NULL));
    g_test_assert_expected_messages();

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*unknown handler*");
    g_assert_false(pod_self_module_invoke(mod, ctx, "nope", NULL, NULL));
    g_test_assert_expected_messages();

    /* No chain means no engine dispatch in progress. */
    ok_params = make_kwargs("key", "k", "value", "v", NULL);
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*no active event chain*");
    g_assert_false(pod_self_module_invoke(mod, NULL, "set", ok_params, NULL));
    g_test_assert_expected_messages();

    pod_self_context_unref(ctx);
    pod_self_pod_states_free(states);
}

static void
test_invoke_keys_clear_and_dump(void)
{
    g_autoptr(PodSelfModule) mod = NULL;
    PodSelfPodStates        *states;
    PodSelfContext          *ctx;
    g_autoptr(GVariant)      empty = NULL;
    GVariant                *result = NULL;
    g_autofree gchar        *keys = NULL;
    g_autofree gchar        *count = NULL;
    g_autofree gchar        *json = NULL;

    mod    = pod_self_module_new();
    states = pod_self_pod_states_new();
    ctx    = pod_self_context_new("on_tick", "timer", 1, states);

    pod_self_context_store_set(ctx, POD_SELF_STORE_CHAIN, "b", "2");
    pod_self_context_store_set(ctx, POD_SELF_STORE_CHAIN, "a", "1");

    empty = make_kwargs(NULL);

    g_assert_true(pod_self_module_invoke(mod, ctx, "keys", empty, &result));
    keys  = result_field(result, "keys");
    count = result_field(result, "count");
    g_assert_cmpstr(keys, ==, "a,b");
    g_assert_cmpstr(count, ==, "2");
    g_clear_pointer(&count, g_free);
    g_clear_pointer(&result, g_variant_unref);

    g_assert_true(pod_self_module_invoke(mod, ctx, "dump", empty, &result));
    json = result_field(result, "json");
    g_assert_nonnull(json);
    g_assert_nonnull(strstr(json, "\"a\""));
    g_assert_nonnull(strstr(json, "\"b\""));
    g_clear_pointer(&result, g_variant_unref);

    g_assert_true(pod_self_module_invoke(mod, ctx, "clear", empty, &result));
    count = result_field(result, "count");
    g_assert_cmpstr(count, ==, "2");
    g_variant_unref(result);

    pod_self_context_unref(ctx);
    pod_self_pod_states_free(states);
}

static void
test_invoke_info_and_history(void)
{
    g_autoptr(PodSelfModule) mod = NULL;
    PodSelfPodStates        *states;
    PodSelfContext          *ctx;
    g_autoptr(GVariant)      empty = NULL;
    GVariant                *result = NULL;
    g_autofree gchar        *trace_id = NULL;
    g_autofree gchar        *count = NULL;

    mod    = pod_self_module_new();
    states = pod_self_pod_states_new();
    ctx    = pod_self_context_new("on_boot", "engine", 3, states);
    pod_self_context_set_pod(ctx, "a");
    pod_self_context_record_step(ctx, "a", "on_boot", "log", "write_info",
                                 TRUE, 5, NULL);

    empty = make_kwargs(NULL);

    g_assert_true(pod_self_module_invoke(mod, ctx, "info", empty, &result));
    trace_id = result_field(result, "event_trace_id");
    g_assert_cmpstr(trace_id, ==,
                    pod_self_context_get_event_trace_id(ctx));
    g_clear_pointer(&result, g_variant_unref);

    g_assert_true(pod_self_module_invoke(mod, ctx, "history", empty,
                                         &result));
    count = result_field(result, "count");
    g_assert_cmpstr(count, ==, "1");
    g_variant_unref(result);

    pod_self_context_unref(ctx);
    pod_self_pod_states_free(states);
}

static void
test_invoke_step(void)
{
    g_autoptr(PodSelfModule) mod = NULL;
    PodSelfPodStates        *states;
    PodSelfContext          *ctx;
    g_autoptr(GVariant)      step_result = NULL;
    g_autoptr(GVariant)      params = NULL;
    GVariant                *result = NULL;
    g_autofree gchar        *handler = NULL;
    g_autofree gchar        *ok = NULL;

    mod    = pod_self_module_new();
    states = pod_self_pod_states_new();
    ctx    = pod_self_context_new("on_tick", "timer", 1, states);

    step_result = make_step_result("value", "42");
    pod_self_context_record_step(ctx, "a", "on_tick", "text", "word_count",
                                 TRUE, 10, step_result);

    params = make_kwargs("index", "-1", NULL);
    g_assert_true(pod_self_module_invoke(mod, ctx, "step", params, &result));

    handler = result_field(result, "handler");
    ok      = result_field(result, "ok");
    g_assert_cmpstr(handler, ==, "word_count");
    g_assert_cmpstr(ok, ==, "true");

    g_variant_unref(result);
    pod_self_context_unref(ctx);
    pod_self_pod_states_free(states);
}

static void
test_handle_event_uses_the_context_stack(void)
{
    g_autoptr(PodSelfModule) mod = NULL;
    PodSelfPodStates        *states;
    PodSelfContext          *outer;
    PodSelfContext          *inner;
    g_autoptr(GVariant)      params = NULL;

    mod    = pod_self_module_new();
    states = pod_self_pod_states_new();
    outer  = pod_self_context_new("on_tick", "timer", 1, states);
    inner  = pod_self_context_new("on_tick", "timer", 2, states);

    g_assert_null(pod_self_module_get_context(mod));

    /* Contexts nest because a handler can emit an event that dispatches
     * a whole second chain; the inner one must not clobber the outer. */
    pod_self_module_push_context(mod, outer);
    g_assert_true(pod_self_module_get_context(mod) == outer);

    pod_self_module_push_context(mod, inner);
    g_assert_true(pod_self_module_get_context(mod) == inner);

    params = make_kwargs("key", "k", "value", "inner", NULL);
    g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(mod),
                                                 "set", NULL, params, NULL));
    g_assert_cmpstr(
        pod_self_context_store_get(inner, POD_SELF_STORE_CHAIN, "k"),
        ==, "inner");
    g_assert_null(
        pod_self_context_store_get(outer, POD_SELF_STORE_CHAIN, "k"));

    pod_self_module_pop_context(mod);
    g_assert_true(pod_self_module_get_context(mod) == outer);

    pod_self_module_pop_context(mod);
    g_assert_null(pod_self_module_get_context(mod));

    /* Popping an empty stack is a no-op rather than an error. */
    pod_self_module_pop_context(mod);

    pod_self_context_unref(outer);
    pod_self_context_unref(inner);
    pod_self_pod_states_free(states);
}

/* ------------------------------------------------------------------ */

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/self/registered-by-default",
                    test_self_registered_by_default);
    g_test_add_func("/self/handler-only", test_self_is_handler_only);
    g_test_add_func("/self/help-sections", test_self_help_sections);
    g_test_add_func("/self/supported-handlers",
                    test_self_supported_handlers);
    g_test_add_func("/self/handler-params", test_self_handler_params);
    g_test_add_func("/self/handler-return-fields",
                    test_self_handler_return_fields);

    g_test_add_func("/self/trace-ids-unique",
                    test_context_trace_ids_are_unique);
    g_test_add_func("/self/pod-ids-stable",
                    test_pod_ids_are_stable_and_distinct);
    g_test_add_func("/self/chain-store-lifespan",
                    test_chain_store_dies_with_the_chain);
    g_test_add_func("/self/pod-store-isolation",
                    test_pod_stores_are_isolated);
    g_test_add_func("/self/store-unset-clear-keys",
                    test_store_unset_clear_and_keys);

    g_test_add_func("/self/step-history",
                    test_step_history_records_and_indexes);
    g_test_add_func("/self/step-history-cap",
                    test_step_history_respects_the_cap);

    g_test_add_func("/self/sync-scope",
                    test_sync_scope_injects_self_and_aliases);
    g_test_add_func("/self/sync-scope-refresh",
                    test_sync_scope_sees_later_writes);
    g_test_add_func("/self/build-info-last-step",
                    test_build_info_reports_last_step);

    g_test_add_func("/self/invoke-set-get", test_invoke_set_and_get);
    g_test_add_func("/self/invoke-get-fallback", test_invoke_get_falls_back);
    g_test_add_func("/self/invoke-incr", test_invoke_incr);
    g_test_add_func("/self/invoke-scope-routing",
                    test_invoke_scope_routes_to_the_right_store);
    g_test_add_func("/self/invoke-bad-input", test_invoke_rejects_bad_input);
    g_test_add_func("/self/invoke-keys-clear-dump",
                    test_invoke_keys_clear_and_dump);
    g_test_add_func("/self/invoke-info-history",
                    test_invoke_info_and_history);
    g_test_add_func("/self/invoke-step", test_invoke_step);
    g_test_add_func("/self/context-stack",
                    test_handle_event_uses_the_context_stack);

    return g_test_run();
}
