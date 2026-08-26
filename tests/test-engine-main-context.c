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

    return g_test_run();
}
