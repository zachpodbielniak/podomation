/*
 * test-context-module.c - Unit tests for PodContextModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The state machine is tested directly via pod_context_apply() and the
 * set_context handler; no external backend is required.
 */

#include <podomation.h>
#include <string.h>

#include "../modules/context/pod-context-source.c"
#include "../modules/context/pod-context-handler.c"
#include "../modules/context/pod-context-module.c"

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

static guint
strv_count(const gchar *const *a)
{
    guint i = 0;
    if (!a) return 0;
    while (a[i]) i++;
    return i;
}

static gboolean
strv_has(const gchar *const *a, const gchar *n)
{
    guint i;
    if (!a) return FALSE;
    for (i = 0; a[i]; i++)
        if (!g_strcmp0(a[i], n)) return TRUE;
    return FALSE;
}

/* Build a one-element string tuple suitable as params. */
static GVariant *
make_string_params(const gchar *val)
{
    return g_variant_new("(s)", val);
}

/* ------------------------------------------------------------------ */
/* EventLog recorder                                                  */
/* ------------------------------------------------------------------ */

typedef struct { GPtrArray *names; } EventLog;

static void
on_event_log(PodEventSource *s, const gchar *name, GVariant *d, gpointer ud)
{
    EventLog *l = ud;
    (void)s;
    (void)d;
    g_ptr_array_add(l->names, g_strdup(name));
}

static guint
log_count(EventLog *l, const gchar *n)
{
    guint i;
    guint c = 0;
    for (i = 0; i < l->names->len; i++)
        if (!g_strcmp0(g_ptr_array_index(l->names, i), n)) c++;
    return c;
}

static void
log_clear(EventLog *l)
{
    g_ptr_array_set_size(l->names, 0);
}

static PodContextModule *
ctx_new_log(EventLog *log, gulong *id)
{
    PodContextModule *m = g_object_new(POD_TYPE_CONTEXT_MODULE, NULL);
    log->names = g_ptr_array_new_with_free_func(g_free);
    *id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), log);
    return m;
}

static void
ctx_free_log(PodContextModule *m, EventLog *log, gulong id)
{
    g_signal_handler_disconnect(m, id);
    g_ptr_array_unref(log->names);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Introspection tests                                                */
/* ------------------------------------------------------------------ */

static void
test_context_type(void)
{
    g_assert_cmpstr(g_type_name(pod_context_module_get_type()), ==,
                    "PodContextModule");
    g_assert_true(pod_module_register() == POD_TYPE_CONTEXT_MODULE);
    g_assert_true(g_type_parent(POD_TYPE_CONTEXT_MODULE) == POD_TYPE_MODULE);
}

static void
test_context_interfaces(void)
{
    PodContextModule *m = g_object_new(POD_TYPE_CONTEXT_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "context");
    g_object_unref(m);
}

static void
test_context_events(void)
{
    PodContextModule   *m;
    const gchar *const *e;
    guint               n = 0;

    m = g_object_new(POD_TYPE_CONTEXT_MODULE, NULL);
    e = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    g_assert_cmpuint(strv_count(e), ==, 3);
    g_assert_true(strv_has(e, "on_context"));
    g_assert_true(strv_has(e, "on_enter_context"));
    g_assert_true(strv_has(e, "on_leave_context"));

    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)), ==,
                    POD_EVENT_KIND_CONTEXT);

    g_assert_nonnull(pod_event_source_get_event_data_fields(
                         POD_EVENT_SOURCE(m), "on_context", &n));
    g_assert_cmpuint(n, ==, 2);

    g_object_unref(m);
}

static void
test_context_handlers(void)
{
    PodContextModule           *m;
    const gchar *const         *h;
    const PodHandlerParamInfo  *p;
    const PodHandlerReturnInfo *r;
    guint                       n = 0;

    m = g_object_new(POD_TYPE_CONTEXT_MODULE, NULL);
    h = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    g_assert_cmpuint(strv_count(h), ==, 2);
    g_assert_true(strv_has(h, "set_context"));
    g_assert_true(strv_has(h, "get_context"));

    /* set_context: 1 required param "name" */
    p = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                             "set_context", &n);
    g_assert_nonnull(p);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(p[0].name, ==, "name");
    g_assert_true(p[0].required);

    /* get_context: 0 params */
    n = 99;
    pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                         "get_context", &n);
    g_assert_cmpuint(n, ==, 0);

    /* set_context returns: ok, state */
    r = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m),
                                                    "set_context", &n);
    g_assert_nonnull(r);
    g_assert_cmpuint(n, ==, 2);

    /* get_context returns: state */
    r = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m),
                                                    "get_context", &n);
    g_assert_nonnull(r);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(r[0].name, ==, "state");

    g_object_unref(m);
}

static void
test_context_help(void)
{
    PodContextModule *m = g_object_new(POD_TYPE_CONTEXT_MODULE, NULL);
    const gchar      *h = pod_module_get_help(POD_MODULE(m));

    g_assert_nonnull(h);
    g_assert_nonnull(strstr(h, "EVENTS"));
    g_assert_nonnull(strstr(h, "HANDLERS"));
    g_assert_nonnull(strstr(h, "on_enter_context"));
    g_assert_nonnull(strstr(h, "set_context"));
    g_assert_nonnull(
        strstr(pod_module_get_config_example(POD_MODULE(m)), "context:"));

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Constructor / create_instance                                      */
/* ------------------------------------------------------------------ */

static void
test_context_constructor_params(void)
{
    PodContextModule              *m = g_object_new(POD_TYPE_CONTEXT_MODULE, NULL);
    const PodConstructorParamInfo *p;
    guint                          n = 0;

    p = pod_module_get_constructor_params(POD_MODULE(m), &n);
    g_assert_nonnull(p);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(p[0].name, ==, "initial");
    g_assert_false(p[0].required);

    g_object_unref(m);
}

static void
test_context_create_instance(void)
{
    PodContextModule *factory;
    GPtrArray        *args;
    PodModule        *inst;
    gchar            *cur = NULL;

    factory = g_object_new(POD_TYPE_CONTEXT_MODULE, NULL);
    args    = g_ptr_array_new();
    g_ptr_array_add(args, (gpointer)"focus");

    inst = pod_module_create_instance(POD_MODULE(factory), "new", args);
    g_ptr_array_unref(args);

    g_assert_nonnull(inst);
    g_assert_true(POD_IS_CONTEXT_MODULE(inst));

    /* Start so current is seeded from initial. */
    pod_event_source_start(POD_EVENT_SOURCE(inst), NULL, NULL);
    g_object_get(inst, "initial", &cur, NULL);
    g_assert_cmpstr(cur, ==, "focus");
    g_free(cur);

    g_object_unref(inst);
    g_object_unref(factory);
}

/* ------------------------------------------------------------------ */
/* State machine — pod_context_apply directly                         */
/* ------------------------------------------------------------------ */

static void
test_context_first_set_no_leave(void)
{
    EventLog          log;
    gulong            id;
    PodContextModule *m = ctx_new_log(&log, &id);

    pod_event_source_start(POD_EVENT_SOURCE(m), NULL, NULL);
    g_assert_false(m->have_state);

    /* First apply: should fire enter + generic, NOT leave. */
    pod_context_apply(m, "away", TRUE);

    g_assert_cmpuint(log_count(&log, "on_enter_context"),      ==, 1);
    g_assert_cmpuint(log_count(&log, "on_enter_context(away)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_context"),             ==, 1);
    g_assert_cmpuint(log_count(&log, "on_leave_context"),       ==, 0);
    g_assert_cmpuint(log_count(&log, "on_leave_context(default)"), ==, 0);

    g_assert_true(m->have_state);
    g_assert_cmpstr(m->current, ==, "away");

    ctx_free_log(m, &log, id);
}

static void
test_context_second_set_has_leave(void)
{
    EventLog          log;
    gulong            id;
    PodContextModule *m = ctx_new_log(&log, &id);

    pod_event_source_start(POD_EVENT_SOURCE(m), NULL, NULL);
    pod_context_apply(m, "away", TRUE);
    log_clear(&log);

    /* Second apply: leave(away) + enter(home) + generic. */
    pod_context_apply(m, "home", TRUE);

    g_assert_cmpuint(log_count(&log, "on_leave_context"),       ==, 1);
    g_assert_cmpuint(log_count(&log, "on_leave_context(away)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_enter_context"),       ==, 1);
    g_assert_cmpuint(log_count(&log, "on_enter_context(home)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_context"),             ==, 1);
    g_assert_cmpstr(m->current, ==, "home");

    ctx_free_log(m, &log, id);
}

static void
test_context_no_change_no_emit(void)
{
    EventLog          log;
    gulong            id;
    PodContextModule *m = ctx_new_log(&log, &id);

    pod_event_source_start(POD_EVENT_SOURCE(m), NULL, NULL);
    pod_context_apply(m, "home", TRUE);
    log_clear(&log);

    /* Same value again: must emit nothing. */
    pod_context_apply(m, "home", TRUE);
    g_assert_cmpuint(log.names->len, ==, 0);

    ctx_free_log(m, &log, id);
}

static void
test_context_no_emit_flag(void)
{
    EventLog          log;
    gulong            id;
    PodContextModule *m = ctx_new_log(&log, &id);

    pod_event_source_start(POD_EVENT_SOURCE(m), NULL, NULL);

    /* emit=FALSE: state changes silently. */
    pod_context_apply(m, "focus", FALSE);
    g_assert_cmpuint(log.names->len, ==, 0);
    g_assert_cmpstr(m->current, ==, "focus");

    ctx_free_log(m, &log, id);
}

/* ------------------------------------------------------------------ */
/* Handler dispatch                                                   */
/* ------------------------------------------------------------------ */

static void
test_context_set_context_handler(void)
{
    EventLog          log;
    gulong            id;
    PodContextModule *m = ctx_new_log(&log, &id);
    GVariant         *params;
    GVariant         *res   = NULL;
    gboolean          ok;
    const gchar      *state = NULL;

    pod_event_source_start(POD_EVENT_SOURCE(m), NULL, NULL);

    /* First set via handler: "away". */
    params = make_string_params("away");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "set_context", NULL, params, &res);
    g_variant_unref(params);

    g_assert_true(ok);
    g_assert_nonnull(res);
    g_assert_true(g_variant_lookup(res, "ok", "&s", &state));
    g_assert_cmpstr(state, ==, "true");
    g_assert_true(g_variant_lookup(res, "state", "&s", &state));
    g_assert_cmpstr(state, ==, "away");
    g_variant_unref(res);
    res = NULL;

    /* Only enter, not leave, on first set. */
    g_assert_cmpuint(log_count(&log, "on_enter_context"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_leave_context"), ==, 0);
    log_clear(&log);

    /* Second set via handler: "home". */
    params = make_string_params("home");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "set_context", NULL, params, &res);
    g_variant_unref(params);

    g_assert_true(ok);
    g_assert_nonnull(res);
    g_variant_unref(res);
    res = NULL;

    g_assert_cmpuint(log_count(&log, "on_leave_context(away)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_enter_context(home)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_context"),             ==, 1);
    log_clear(&log);

    /* Duplicate set: state is unchanged, no events. */
    params = make_string_params("home");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "set_context", NULL, params, &res);
    g_variant_unref(params);
    g_assert_true(ok);
    if (res != NULL)
    {
        g_variant_unref(res);
        res = NULL;
    }
    g_assert_cmpuint(log.names->len, ==, 0);

    ctx_free_log(m, &log, id);
}

static void
test_context_get_context_handler(void)
{
    PodContextModule *m     = g_object_new(POD_TYPE_CONTEXT_MODULE, NULL);
    GVariant         *res   = NULL;
    GVariant         *params;
    gboolean          ok;
    const gchar      *state = NULL;

    pod_event_source_start(POD_EVENT_SOURCE(m), NULL, NULL);

    /* Set a context first. */
    params = make_string_params("home");
    pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                   "set_context", NULL, params, NULL);
    g_variant_unref(params);

    /* get_context must return it. */
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "get_context", NULL, NULL, &res);
    g_assert_true(ok);
    g_assert_nonnull(res);
    g_assert_true(g_variant_lookup(res, "state", "&s", &state));
    g_assert_cmpstr(state, ==, "home");
    g_variant_unref(res);

    g_object_unref(m);
}

static void
test_context_set_context_no_name(void)
{
    PodContextModule *m  = g_object_new(POD_TYPE_CONTEXT_MODULE, NULL);
    gboolean          ok;

    pod_event_source_start(POD_EVENT_SOURCE(m), NULL, NULL);

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*non-empty 'name'*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "set_context", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);

    g_object_unref(m);
}

static void
test_context_unknown_handler(void)
{
    PodContextModule *m  = g_object_new(POD_TYPE_CONTEXT_MODULE, NULL);
    gboolean          ok;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*unsupported handler*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "frobnicate", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                               */
/* ------------------------------------------------------------------ */

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/context/type",                 test_context_type);
    g_test_add_func("/context/interfaces",           test_context_interfaces);
    g_test_add_func("/context/events",               test_context_events);
    g_test_add_func("/context/handlers",             test_context_handlers);
    g_test_add_func("/context/help",                 test_context_help);
    g_test_add_func("/context/constructor-params",   test_context_constructor_params);
    g_test_add_func("/context/create-instance",      test_context_create_instance);
    g_test_add_func("/context/first-set-no-leave",   test_context_first_set_no_leave);
    g_test_add_func("/context/second-set-has-leave", test_context_second_set_has_leave);
    g_test_add_func("/context/no-change-no-emit",    test_context_no_change_no_emit);
    g_test_add_func("/context/no-emit-flag",         test_context_no_emit_flag);
    g_test_add_func("/context/set-context-handler",  test_context_set_context_handler);
    g_test_add_func("/context/get-context-handler",  test_context_get_context_handler);
    g_test_add_func("/context/set-context-no-name",  test_context_set_context_no_name);
    g_test_add_func("/context/unknown-handler",      test_context_unknown_handler);

    return g_test_run();
}
