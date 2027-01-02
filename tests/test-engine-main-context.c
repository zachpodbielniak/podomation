/*
 * test-engine-main-context.c - The engine runs on the context it was given
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Every other test in this suite runs on the default GMainContext, and
 * tests/test-integration.c sets handler_timeout_seconds to 0 so it
 * never takes the async dispatch path at all. Between them those two
 * facts hid a deadlock for the whole life of the engine: an embedding
 * application that runs its own GMainContext -- which is the only
 * reason pod_engine_start_embedded() exists -- had
 * dispatch_binding_with_timeout() block in a nested GMainLoop created
 * on the *default* context, with the rescue timeout queued on the same
 * unattended context. Nothing iterated either, so the emitting thread
 * never came back.
 *
 * A test on the default context passes against that code, because
 * there the two contexts are the same object. So this one pushes a
 * context of its own, and it is bounded by a subprocess timeout rather
 * than left to hang the suite when it regresses.
 */

#include <podomation.h>
#include <string.h>

#include "mock-event-source.h"
#include "mock-event-handler.h"

/* Long enough that a working dispatch never reaches it, short enough
 * that a regression is a failed test rather than a coffee break. */
#define DISPATCH_TRAP_TIMEOUT_US (15 * G_USEC_PER_SEC)

/* The engine's own handler timeout, in seconds. Deliberately shorter
 * than the trap: if the timeout machinery works, a wedged handler ends
 * the dispatch itself and the trap never fires. */
#define ENGINE_HANDLER_TIMEOUT (3)

static const gchar dsl_text[] =
    "pod my_pod = mock_source->New();\n"
    "my_pod->on_test => mock_handler->do_thing(\"arg\");\n";

/*
 * An engine wired to the mocks, with the async dispatch path switched
 * on. Everything here happens under whatever context the caller has
 * pushed, which is the point.
 */
static PodEngine *
build_engine(void)
{
    PodEngine           *engine;
    PodModuleManager    *mgr;
    PodMockEventSource  *source;
    PodMockEventHandler *handler;
    PodConfig           *config;
    GError              *error = NULL;

    engine = pod_engine_new();
    g_assert_nonnull(engine);

    /*
     * Non-zero, so the dispatch goes through the nested-main-loop
     * bridge rather than straight down the synchronous path. This one
     * line is the difference between a test that exercises the bug and
     * one that cannot see it.
     */
    config = pod_engine_get_config(engine);
    pod_config_set_handler_timeout_seconds(config, ENGINE_HANDLER_TIMEOUT);

    mgr = pod_engine_get_module_manager(engine);

    source = pod_mock_event_source_new();
    g_assert_true(pod_module_manager_register(mgr, POD_MODULE(source)));

    handler = pod_mock_event_handler_new();
    g_assert_true(pod_module_manager_register(mgr, POD_MODULE(handler)));

    g_assert_true(pod_engine_parse_dsl(engine, dsl_text, &error));
    g_assert_no_error(error);

    return engine;
}

static PodMockEventSource *
source_of(PodEngine *engine)
{
    PodPod    *pod;
    PodModule *source;

    pod = pod_engine_get_pod(engine, "my_pod");
    g_assert_nonnull(pod);

    source = pod_pod_get_source(pod);
    g_assert_nonnull(source);
    g_assert_true(POD_IS_MOCK_EVENT_SOURCE(source));

    return POD_MOCK_EVENT_SOURCE(source);
}

static PodMockEventHandler *
handler_of(PodEngine *engine)
{
    PodModuleManager *mgr;
    PodModule        *module;

    mgr = pod_engine_get_module_manager(engine);
    module = pod_module_manager_get_module(mgr, "mock_handler");
    g_assert_nonnull(module);

    return POD_MOCK_EVENT_HANDLER(module);
}

/* ------------------------------------------------------------------ */
/* The engine keeps the context it was built under                     */
/* ------------------------------------------------------------------ */

static void
test_engine_takes_the_thread_default_context(void)
{
    GMainContext *pushed;
    PodEngine    *engine;

    pushed = g_main_context_new();
    g_main_context_push_thread_default(pushed);

    engine = pod_engine_new();

    g_assert_true(pod_engine_get_main_context(engine) == pushed);
    g_assert_true(pod_engine_get_main_context(engine) !=
                  g_main_context_default());

    g_object_unref(engine);
    g_main_context_pop_thread_default(pushed);
    g_main_context_unref(pushed);
}

/*
 * An embedder that builds the engine on one thread and drives it from
 * a context pushed somewhere else has to be able to say so.
 */
static void
test_the_context_can_be_named_explicitly(void)
{
    GMainContext *other;
    PodEngine    *engine;

    engine = pod_engine_new();
    g_assert_true(pod_engine_get_main_context(engine) ==
                  g_main_context_default());

    other = g_main_context_new();
    pod_engine_set_main_context(engine, other);
    g_assert_true(pod_engine_get_main_context(engine) == other);

    /* NULL means the default context, not "no context". */
    pod_engine_set_main_context(engine, NULL);
    g_assert_true(pod_engine_get_main_context(engine) ==
                  g_main_context_default());

    g_object_unref(engine);
    g_main_context_unref(other);
}

/* ------------------------------------------------------------------ */
/* The dispatch returns when the engine is not on the default context  */
/*                                                                     */
/* This is the deadlock. Firing the event calls straight into          */
/* on_event_fired_cb on this thread, exactly the way an embedding      */
/* daemon's bus emit does, so a dispatch that does not come back never */
/* returns from the fire() below.                                      */
/* ------------------------------------------------------------------ */

static void
dispatch_off_the_default_context(void)
{
    GMainContext        *pushed;
    PodEngine           *engine;
    PodMockEventSource  *source;
    PodMockEventHandler *handler;
    GPtrArray           *calls;
    GError              *error = NULL;

    pushed = g_main_context_new();
    g_main_context_push_thread_default(pushed);

    g_assert_true(pushed != g_main_context_default());

    engine = build_engine();
    g_assert_true(pod_engine_get_main_context(engine) == pushed);

    g_assert_true(pod_engine_start_embedded(engine, &error));
    g_assert_no_error(error);

    source = source_of(engine);
    handler = handler_of(engine);

    /* The line that used to never return. */
    pod_mock_event_source_fire(POD_MOCK_EVENT_SOURCE(source), "on_test", NULL);

    calls = pod_mock_event_handler_get_calls(handler);
    g_assert_cmpuint(calls->len, ==, 1);

    pod_engine_stop(engine);
    g_object_unref(engine);

    g_main_context_pop_thread_default(pushed);
    g_main_context_unref(pushed);
}

static void
test_dispatch_returns_off_the_default_context(void)
{
    if (g_test_subprocess())
    {
        dispatch_off_the_default_context();
        return;
    }

    /*
     * In a subprocess with a deadline, because the failure mode being
     * tested is a hang: asserting on it from this process would wedge
     * the suite instead of failing it.
     */
    g_test_trap_subprocess(NULL, DISPATCH_TRAP_TIMEOUT_US, 0);
    g_test_trap_assert_passed();
}

/*
 * The same dispatch on the default context, which is the case that has
 * always worked. It is here so that a failure in the test above can be
 * read as "the pushed context is the problem" rather than "the mocks
 * or the DSL are broken" -- if both fail, the fault is elsewhere.
 */
static void
dispatch_on_the_default_context(void)
{
    PodEngine           *engine;
    PodMockEventSource  *source;
    PodMockEventHandler *handler;
    GPtrArray           *calls;
    GError              *error = NULL;

    engine = build_engine();
    g_assert_true(pod_engine_get_main_context(engine) ==
                  g_main_context_default());

    g_assert_true(pod_engine_start_embedded(engine, &error));
    g_assert_no_error(error);

    source = source_of(engine);
    handler = handler_of(engine);

    pod_mock_event_source_fire(POD_MOCK_EVENT_SOURCE(source), "on_test", NULL);

    calls = pod_mock_event_handler_get_calls(handler);
    g_assert_cmpuint(calls->len, ==, 1);

    pod_engine_stop(engine);
    g_object_unref(engine);
}

static void
test_dispatch_returns_on_the_default_context(void)
{
    if (g_test_subprocess())
    {
        dispatch_on_the_default_context();
        return;
    }

    g_test_trap_subprocess(NULL, DISPATCH_TRAP_TIMEOUT_US, 0);
    g_test_trap_assert_passed();
}

/* ------------------------------------------------------------------ */
/* A context named and never pushed (VENTURE #854)                     */
/*                                                                     */
/* The test above pushes its context, and so did every embedder the    */
/* engine had been tried with. clawtilla's automation does not: it     */
/* names its daemon's context with pod_engine_set_main_context() and   */
/* leaves the thread-default alone. The handler's GTask then delivered */
/* its completion to the thread-default -- the global default here --  */
/* while the dispatch waited in a loop on the named context, so the    */
/* first handler dispatch never came back.                             */
/* ------------------------------------------------------------------ */

static void
dispatch_on_a_named_unpushed_context(void)
{
    GMainContext        *named;
    PodEngine           *engine;
    PodMockEventSource  *source;
    PodMockEventHandler *handler;
    GPtrArray           *calls;
    GError              *error = NULL;

    engine = build_engine();

    named = g_main_context_new();
    pod_engine_set_main_context(engine, named);

    /* Nothing pushed: the thread-default is still the global default. */
    g_assert_true(g_main_context_get_thread_default() == NULL);

    g_assert_true(pod_engine_start_embedded(engine, &error));
    g_assert_no_error(error);

    source = source_of(engine);
    handler = handler_of(engine);

    pod_mock_event_source_fire(POD_MOCK_EVENT_SOURCE(source), "on_test", NULL);

    calls = pod_mock_event_handler_get_calls(handler);
    g_assert_cmpuint(calls->len, ==, 1);
    g_assert_cmpuint(pod_engine_get_stats(engine)->handler_timeouts, ==, 0);

    pod_engine_stop(engine);
    g_object_unref(engine);
    g_main_context_unref(named);
}

static void
test_dispatch_returns_on_a_named_unpushed_context(void)
{
    if (g_test_subprocess())
    {
        dispatch_on_a_named_unpushed_context();
        return;
    }

    g_test_trap_subprocess(NULL, DISPATCH_TRAP_TIMEOUT_US, 0);
    g_test_trap_assert_passed();
}

/* ------------------------------------------------------------------ */
/* The handler timeout ends the dispatch (VENTURE #855)                */
/*                                                                     */
/* The header of this file promised "a wedged handler ends the         */
/* dispatch itself", and nothing tested it. It did not: the timeout    */
/* only cancelled, the dispatch waited for the worker to finish, and   */
/* then reported the handler -- which had succeeded -- as timed out.   */
/* ------------------------------------------------------------------ */

#define SLOW_HANDLER_TIMEOUT_S (1)
#define SLOW_HANDLER_DELAY_MS  (5000)

static gboolean
on_drain_ceiling(gpointer user_data)
{
    gboolean *reached = user_data;

    *reached = TRUE;
    return G_SOURCE_REMOVE;
}

static void
timeout_ends_a_slow_dispatch(void)
{
    GMainContext        *pushed;
    PodEngine           *engine;
    PodMockEventSource  *source;
    PodMockEventHandler *handler;
    GSource             *ceiling;
    GError              *error = NULL;
    gint64               t0;
    gint64               elapsed_us;
    gint64               deadline;
    gboolean             reached = FALSE;

    /* The timeout is reported as a warning, which is what is expected. */
    g_log_set_always_fatal(G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);

    pushed = g_main_context_new();
    g_main_context_push_thread_default(pushed);

    engine = build_engine();
    pod_config_set_handler_timeout_seconds(pod_engine_get_config(engine),
                                           SLOW_HANDLER_TIMEOUT_S);

    g_assert_true(pod_engine_start_embedded(engine, &error));
    g_assert_no_error(error);

    source = source_of(engine);
    handler = handler_of(engine);
    pod_mock_event_handler_set_delay_ms(handler, SLOW_HANDLER_DELAY_MS);

    t0 = g_get_monotonic_time();
    pod_mock_event_source_fire(POD_MOCK_EVENT_SOURCE(source), "on_test", NULL);
    elapsed_us = g_get_monotonic_time() - t0;

    /*
     * The dispatch came back at the deadline, not when the handler
     * finished. The bound is generous for a loaded machine and still
     * well short of the handler's own five seconds.
     */
    g_assert_cmpint(elapsed_us, <, (SLOW_HANDLER_DELAY_MS - 1500) * 1000);
    g_assert_cmpuint(pod_mock_event_handler_get_finished(handler), ==, 0);
    g_assert_cmpuint(pod_engine_get_stats(engine)->handler_timeouts, ==, 1);

    /*
     * The abandoned handler still finishes, and its completion lands on
     * the engine's context. Wait for it (bounded by the subprocess
     * trap), then drain the context so the late completion runs and
     * frees what it holds -- the ASan build checks that it does.
     */
    deadline = g_get_monotonic_time() + 20 * G_USEC_PER_SEC;
    while (pod_mock_event_handler_get_finished(handler) == 0 &&
           g_get_monotonic_time() < deadline)
    {
        g_usleep(50 * 1000);
    }
    g_assert_cmpuint(pod_mock_event_handler_get_finished(handler), ==, 1);

    ceiling = g_timeout_source_new(500);
    g_source_set_callback(ceiling, on_drain_ceiling, &reached, NULL);
    g_source_attach(ceiling, pushed);
    while (!reached)
        g_main_context_iteration(pushed, TRUE);
    g_source_destroy(ceiling);
    g_source_unref(ceiling);

    /* A late finish is not a second timeout, and not a success. */
    g_assert_cmpuint(pod_engine_get_stats(engine)->handler_timeouts, ==, 1);

    pod_engine_stop(engine);
    g_object_unref(engine);

    g_main_context_pop_thread_default(pushed);
    g_main_context_unref(pushed);
}

static void
test_timeout_ends_a_slow_dispatch(void)
{
    if (g_test_subprocess())
    {
        timeout_ends_a_slow_dispatch();
        return;
    }

    g_test_trap_subprocess(NULL, 40 * G_USEC_PER_SEC, 0);
    g_test_trap_assert_passed();
}

/* ------------------------------------------------------------------ */
/* A timed-out handler is not retried (VENTURE #855)                   */
/*                                                                     */
/* The timeout abandons a handler that cannot stop, and it may still   */
/* be acting. A retry {} block ran it again -- a second create, a       */
/* second message -- so the block skips its retries when an attempt     */
/* abandoned a handler, and says why ({error}, and a warning).          */
/* ------------------------------------------------------------------ */

static const gchar retry_dsl_text[] =
    "pod my_pod = mock_source->New();\n"
    "retry(3) {\n"
    "    my_pod->on_test => mock_handler->slow_thing(\"x\");\n"
    "} on_failure => mock_handler->failed(\"{error->message}\");\n"
    "my_pod->on_test => mock_handler->after(\"y\");\n";

/* The first argument of every call to @name, in order. */
static GPtrArray *
calls_named(PodMockEventHandler *handler,
            const gchar         *name)
{
    GPtrArray *calls = pod_mock_event_handler_get_calls(handler);
    GPtrArray *out = g_ptr_array_new_with_free_func(g_free);
    guint      i;

    for (i = 0; i < calls->len; i++)
    {
        PodMockHandlerCall *call = g_ptr_array_index(calls, i);

        if (g_strcmp0(call->handler_name, name) == 0)
        {
            GVariant *v0 = g_variant_get_child_value(call->params, 0);

            g_ptr_array_add(out, g_variant_dup_string(v0, NULL));
            g_variant_unref(v0);
        }
    }

    return out;
}

static void
timed_out_handler_is_not_retried(void)
{
    GMainContext        *pushed;
    PodEngine           *engine;
    PodModuleManager    *mgr;
    PodMockEventSource  *source;
    PodMockEventHandler *handler;
    GPtrArray           *slow;
    GPtrArray           *failed;
    GPtrArray           *after;
    GError              *error = NULL;
    GSource             *ceiling;
    gboolean             reached = FALSE;
    gint64               deadline;

    g_log_set_always_fatal(G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);

    pushed = g_main_context_new();
    g_main_context_push_thread_default(pushed);

    engine = pod_engine_new();
    pod_config_set_handler_timeout_seconds(pod_engine_get_config(engine), 1);
    mgr = pod_engine_get_module_manager(engine);
    source = pod_mock_event_source_new();
    g_assert_true(pod_module_manager_register(mgr, POD_MODULE(source)));
    handler = pod_mock_event_handler_new();
    g_assert_true(pod_module_manager_register(mgr, POD_MODULE(handler)));
    pod_mock_event_handler_set_delay_for(handler, "slow_thing", 2500);

    g_assert_true(pod_engine_parse_dsl(engine, retry_dsl_text, &error));
    g_assert_no_error(error);
    g_assert_true(pod_engine_start_embedded(engine, &error));
    g_assert_no_error(error);

    pod_mock_event_source_fire(source_of(engine), "on_test", NULL);

    /*
     * Wait (bounded) for every slow call that was started to finish,
     * then a little longer, so a retry that ran would be counted.
     */
    deadline = g_get_monotonic_time() + 15 * G_USEC_PER_SEC;
    while (pod_mock_event_handler_get_finished(handler) < 1 &&
           g_get_monotonic_time() < deadline)
        g_usleep(50 * 1000);
    g_usleep(4000 * 1000);

    ceiling = g_timeout_source_new(300);
    g_source_set_callback(ceiling, on_drain_ceiling, &reached, NULL);
    g_source_attach(ceiling, pushed);
    while (!reached)
        g_main_context_iteration(pushed, TRUE);
    g_source_destroy(ceiling);
    g_source_unref(ceiling);

    slow   = calls_named(handler, "slow_thing");
    failed = calls_named(handler, "failed");
    after  = calls_named(handler, "after");

    /* One attempt, not four. */
    g_assert_cmpuint(slow->len, ==, 1);

    /* on_failure ran, and says why (VENTURE #855). */
    g_assert_cmpuint(failed->len, ==, 1);
    g_assert_nonnull(strstr(g_ptr_array_index(failed, 0),
                            "may still be acting"));

    /* And the chain carried on after the block, as an exhausted one does. */
    g_assert_cmpuint(after->len, ==, 1);

    g_ptr_array_unref(slow);
    g_ptr_array_unref(failed);
    g_ptr_array_unref(after);

    pod_engine_stop(engine);
    g_object_unref(engine);
    g_main_context_pop_thread_default(pushed);
    g_main_context_unref(pushed);
}

static void
test_timed_out_handler_is_not_retried(void)
{
    if (g_test_subprocess())
    {
        timed_out_handler_is_not_retried();
        return;
    }

    g_test_trap_subprocess(NULL, 60 * G_USEC_PER_SEC, 0);
    g_test_trap_assert_passed();

    /* And the event fails saying why the retry did not run. */
    g_test_trap_assert_stderr("*retry skipped*may still be acting*");
}

/*
 * The other half: a handler that returned a failure in time is retried
 * as it always was. Only an abandoned one is not.
 */
static void
test_failed_handler_is_still_retried(void)
{
    PodEngine           *engine;
    PodModuleManager    *mgr;
    PodMockEventSource  *source;
    PodMockEventHandler *handler;
    GPtrArray           *calls;
    GError              *error = NULL;
    GLogLevelFlags       fatal;
    const gchar          dsl[] =
        "pod my_pod = mock_source->New();\n"
        "retry(2) {\n"
        "    my_pod->on_test => mock_handler->bad(\"x\");\n"
        "} on_failure => mock_handler->gave_up(\"{error->message}\");\n";

    engine = pod_engine_new();
    pod_config_set_handler_timeout_seconds(pod_engine_get_config(engine), 5);
    mgr = pod_engine_get_module_manager(engine);
    source = pod_mock_event_source_new();
    g_assert_true(pod_module_manager_register(mgr, POD_MODULE(source)));
    handler = pod_mock_event_handler_new();
    g_assert_true(pod_module_manager_register(mgr, POD_MODULE(handler)));
    pod_mock_event_handler_set_fail_for(handler, "bad");

    g_assert_true(pod_engine_parse_dsl(engine, dsl, &error));
    g_assert_no_error(error);
    g_assert_true(pod_engine_start_embedded(engine, &error));
    g_assert_no_error(error);

    /* each failed attempt is a warning, which is what is expected */
    fatal = g_log_set_always_fatal(G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);
    pod_mock_event_source_fire(source_of(engine), "on_test", NULL);
    /* The event is parked between the attempts. */
    while (pod_engine_has_parked_pipe(engine))
        g_main_context_iteration(NULL, TRUE);
    g_log_set_always_fatal(fatal);

    calls = calls_named(handler, "bad");
    g_assert_cmpuint(calls->len, ==, 3);
    g_ptr_array_unref(calls);
    g_assert_cmpuint(pod_engine_get_stats(engine)->retries_attempted, ==, 2);

    /*
     * on_failure runs with the exhausted message. It was silently dropped
     * unless a pod happened to be named after the handler's module.
     */
    calls = calls_named(handler, "gave_up");
    g_assert_cmpuint(calls->len, ==, 1);
    g_assert_cmpstr(g_ptr_array_index(calls, 0), ==, "retry exhausted");
    g_ptr_array_unref(calls);
    g_assert_cmpuint(pod_engine_get_stats(engine)->handler_timeouts, ==, 0);

    pod_engine_stop(engine);
    g_object_unref(engine);
}

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/engine/main-context/takes-the-thread-default",
                    test_engine_takes_the_thread_default_context);
    g_test_add_func("/engine/main-context/can-be-named-explicitly",
                    test_the_context_can_be_named_explicitly);
    g_test_add_func("/engine/main-context/dispatch-returns-off-the-default",
                    test_dispatch_returns_off_the_default_context);
    g_test_add_func("/engine/main-context/dispatch-returns-on-the-default",
                    test_dispatch_returns_on_the_default_context);
    g_test_add_func("/engine/main-context/dispatch-returns-on-a-named-unpushed",
                    test_dispatch_returns_on_a_named_unpushed_context);
    g_test_add_func("/engine/main-context/timed-out-handler-is-not-retried",
                    test_timed_out_handler_is_not_retried);
    g_test_add_func("/engine/main-context/failed-handler-is-still-retried",
                    test_failed_handler_is_still_retried);
    g_test_add_func("/engine/main-context/timeout-ends-a-slow-dispatch",
                    test_timeout_ends_a_slow_dispatch);

    return g_test_run();
}
