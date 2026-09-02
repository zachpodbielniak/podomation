/*
 * test-handler-failure-path.c - What the dispatch path owes a handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * Every consumer of a handler's outcome -- the circuit breaker, retry,
 * try/on_error, the handlers_failed counter, the ::handler-failed signal
 * and "stop the remaining bindings" -- reads one boolean out of
 * dispatch_binding_with_timeout(). The synchronous path (which is what
 * `handler_timeout_seconds: 0` selects, and what the shipped example
 * config asked for) discarded the handler's return and answered a
 * constant TRUE, so all six were fed success for a handler that had just
 * refused.
 *
 * The tests run the same DSL down both paths and assert the two agree.
 * A test written against only one of them cannot see this: the async
 * path was always right.
 *
 * The file also covers the other half of that contract: a module a
 * binding resolved to must be *activated* before it is called. A
 * handler-only module is not in the engine's pod_instances -- nothing
 * declared a `pod` for it -- so it reached dispatch inactive, and the
 * engine carried three inline patches for the three cases somebody hit.
 */

#include <podomation.h>

/* ================================================================== */
/* A source that fires on demand                                       */
/* ================================================================== */

#define TEST_TYPE_FAIL_SOURCE (test_fail_source_get_type())

G_DECLARE_FINAL_TYPE(TestFailSource, test_fail_source,
                     TEST, FAIL_SOURCE, PodModule)

struct _TestFailSource
{
    PodModule parent_instance;
};

static gboolean
fail_source_start(PodEventSource  *self,
                  GMainContext    *context,
                  GError         **error)
{
    (void)self;
    (void)context;
    (void)error;

    return TRUE;
}

static void
fail_source_stop(PodEventSource *self)
{
    (void)self;
}

static PodEventKind
fail_source_get_event_kind(PodEventSource *self)
{
    (void)self;

    return POD_EVENT_KIND_CUSTOM;
}

static const gchar *const *
fail_source_get_supported_events(PodEventSource *self)
{
    static const gchar *events[] = { "*", NULL };

    (void)self;

    return events;
}

static void
test_fail_source_iface_init(PodEventSourceInterface *iface)
{
    iface->start                = fail_source_start;
    iface->stop                 = fail_source_stop;
    iface->get_event_kind       = fail_source_get_event_kind;
    iface->get_supported_events = fail_source_get_supported_events;
}

G_DEFINE_FINAL_TYPE_WITH_CODE(TestFailSource, test_fail_source,
                              POD_TYPE_MODULE,
                              G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                                                    test_fail_source_iface_init))

static const gchar *
fail_source_get_name(PodModule *module)
{
    (void)module;

    return "fail_source";
}

static const gchar *
fail_source_get_description(PodModule *module)
{
    (void)module;

    return "Fires an event on demand";
}

static gboolean
fail_source_activate(PodModule *module)
{
    (void)module;

    return TRUE;
}

static void
fail_source_deactivate(PodModule *module)
{
    (void)module;
}

static PodModule *
fail_source_create_instance(PodModule   *self,
                            const gchar *constructor_name,
                            GPtrArray   *constructor_args)
{
    (void)self;
    (void)constructor_name;
    (void)constructor_args;

    return POD_MODULE(g_object_new(TEST_TYPE_FAIL_SOURCE, NULL));
}

static void
test_fail_source_class_init(TestFailSourceClass *klass)
{
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    module_class->get_name        = fail_source_get_name;
    module_class->get_description = fail_source_get_description;
    module_class->activate        = fail_source_activate;
    module_class->deactivate      = fail_source_deactivate;
    module_class->create_instance = fail_source_create_instance;
}

static void
test_fail_source_init(TestFailSource *self)
{
    (void)self;
}

/* ================================================================== */
/* A handler with one function that refuses and one that succeeds      */
/* ================================================================== */

#define TEST_TYPE_FAIL_HANDLER (test_fail_handler_get_type())

G_DECLARE_FINAL_TYPE(TestFailHandler, test_fail_handler,
                     TEST, FAIL_HANDLER, PodModule)

struct _TestFailHandler
{
    PodModule parent_instance;

    guint boom_calls;
    guint after_calls;

    /* Whether the module was active at the time it was called. */
    gboolean active_when_called;
};

static gboolean
fail_handler_handle_event(PodEventHandler  *handler,
                          const gchar      *event_name,
                          GVariant         *event_data,
                          GVariant         *params,
                          GVariant        **result)
{
    TestFailHandler *self = TEST_FAIL_HANDLER(handler);

    (void)event_data;
    (void)params;

    if (result != NULL)
        *result = NULL;

    self->active_when_called =
        pod_module_is_active(POD_MODULE(handler));

    if (g_strcmp0(event_name, "boom") == 0)
    {
        self->boom_calls++;
        return FALSE;
    }

    self->after_calls++;
    return TRUE;
}

static const gchar *const *
fail_handler_get_supported(PodEventHandler *handler)
{
    static const gchar *handlers[] = { "*", NULL };

    (void)handler;

    return handlers;
}

static void
test_fail_handler_iface_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = fail_handler_handle_event;
    iface->get_supported_handlers = fail_handler_get_supported;
}

G_DEFINE_FINAL_TYPE_WITH_CODE(TestFailHandler, test_fail_handler,
                              POD_TYPE_MODULE,
                              G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                                                    test_fail_handler_iface_init))

static const gchar *
fail_handler_get_name(PodModule *module)
{
    (void)module;

    return "fail_handler";
}

static const gchar *
fail_handler_get_description(PodModule *module)
{
    (void)module;

    return "Refuses 'boom', accepts everything else";
}

static gboolean
fail_handler_activate(PodModule *module)
{
    (void)module;

    return TRUE;
}

static void
fail_handler_deactivate(PodModule *module)
{
    (void)module;
}

static void
test_fail_handler_class_init(TestFailHandlerClass *klass)
{
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    module_class->get_name        = fail_handler_get_name;
    module_class->get_description = fail_handler_get_description;
    module_class->activate        = fail_handler_activate;
    module_class->deactivate      = fail_handler_deactivate;
}

static void
test_fail_handler_init(TestFailHandler *self)
{
    self->boom_calls          = 0;
    self->after_calls         = 0;
    self->active_when_called  = FALSE;
}

/* ================================================================== */
/* Harness                                                             */
/* ================================================================== */

typedef struct
{
    PodEngine  *engine;
    PodModule  *source;
    const gchar *event_name;
} FireCtx;

static gboolean
fire_and_stop(gpointer data)
{
    FireCtx *ctx = data;

    g_signal_emit_by_name(ctx->source, "event-fired",
                          ctx->event_name, NULL);
    pod_engine_stop(ctx->engine);

    return G_SOURCE_REMOVE;
}

typedef struct
{
    guint completed;
    guint failed;
} SignalCounts;

static void
on_handler_completed(PodEngine   *engine,
                     const gchar *pod_name,
                     const gchar *handler,
                     gint64       duration_us,
                     gpointer     user_data)
{
    SignalCounts *counts = user_data;

    (void)engine;
    (void)pod_name;
    (void)handler;
    (void)duration_us;

    counts->completed++;
}

static void
on_handler_failed(PodEngine   *engine,
                  const gchar *pod_name,
                  const gchar *handler,
                  const gchar *message,
                  gpointer     user_data)
{
    SignalCounts *counts = user_data;

    (void)engine;
    (void)pod_name;
    (void)handler;
    (void)message;

    counts->failed++;
}

/*
 * A refusing handler is meant to produce a warning, and the engine logs
 * several more around it. g_test_init() makes every warning fatal, so
 * the run is bracketed by a swallowing handler and a relaxed fatal mask
 * -- restored afterwards, since a warning outside the run is still a
 * finding.
 */
static void
swallow_log(const gchar    *domain,
            GLogLevelFlags  level,
            const gchar    *message,
            gpointer        user_data)
{
    (void)domain;
    (void)level;
    (void)message;
    (void)user_data;
}

static void
run_case(guint             timeout_seconds,
         const gchar      *dsl,
         PodEngineStats   *out_stats,
         SignalCounts     *out_counts,
         TestFailHandler **out_handler)
{
    PodEngine        *engine;
    PodModuleManager *mgr;
    PodModule        *source_template;
    PodModule        *handler;
    PodPod           *pod;
    PodModule        *pod_source;
    FireCtx           ctx;
    GError           *error = NULL;
    gboolean          ok;

    engine = pod_engine_new();
    g_assert_nonnull(engine);

    pod_config_set_handler_timeout_seconds(pod_engine_get_config(engine),
                                           timeout_seconds);

    mgr = pod_engine_get_module_manager(engine);

    source_template = POD_MODULE(g_object_new(TEST_TYPE_FAIL_SOURCE, NULL));
    g_assert_true(pod_module_manager_register(mgr, source_template));

    handler = POD_MODULE(g_object_new(TEST_TYPE_FAIL_HANDLER, NULL));
    g_assert_true(pod_module_manager_register(mgr, handler));

    ok = pod_engine_parse_dsl(engine, dsl, &error);
    g_assert_no_error(error);
    g_assert_true(ok);

    g_signal_connect(engine, "handler-completed",
                     G_CALLBACK(on_handler_completed), out_counts);
    g_signal_connect(engine, "handler-failed",
                     G_CALLBACK(on_handler_failed), out_counts);

    pod = pod_engine_get_pod(engine, "p");
    g_assert_nonnull(pod);
    pod_source = pod_pod_get_source(pod);
    g_assert_nonnull(pod_source);

    ctx.engine     = engine;
    ctx.source     = pod_source;
    ctx.event_name = "on_test";

    {
        GLogFunc       prev_handler;
        GLogLevelFlags prev_fatal;

        prev_handler = g_log_set_default_handler(swallow_log, NULL);
        prev_fatal   = g_log_set_always_fatal(
            (GLogLevelFlags)G_LOG_FATAL_MASK);

        g_idle_add(fire_and_stop, &ctx);
        pod_engine_start(engine, &error);

        g_log_set_always_fatal(prev_fatal);
        g_log_set_default_handler(prev_handler, NULL);
    }

    g_assert_no_error(error);

    *out_stats   = *pod_engine_get_stats(engine);
    *out_handler = TEST_FAIL_HANDLER(handler);

    g_object_ref(handler);
    g_object_unref(engine);
}

/* ================================================================== */
/* Tests                                                               */
/* ================================================================== */

static const gchar *const DSL_TWO_BINDINGS =
    "pod p = fail_source->new();\n"
    "p->on_test => fail_handler->boom();\n"
    "p->on_test => fail_handler->after();\n";

/*
 * The synchronous path -- what handler_timeout_seconds: 0 selects.
 */
static void
test_sync_path_reports_failure(void)
{
    PodEngineStats   stats;
    SignalCounts     counts;
    TestFailHandler *handler = NULL;

    counts.completed = 0;
    counts.failed    = 0;

    run_case(0, DSL_TWO_BINDINGS, &stats, &counts, &handler);

    g_assert_cmpuint(handler->boom_calls, ==, 1);

    /* The refusal must reach the counters... */
    g_assert_cmpuint((guint)stats.handlers_failed, ==, 1);
    g_assert_cmpuint((guint)stats.handlers_succeeded, ==, 0);

    /* ...the signal... */
    g_assert_cmpuint(counts.failed, ==, 1);
    g_assert_cmpuint(counts.completed, ==, 0);

    /* ...and the remaining bindings must not run. */
    g_assert_cmpuint(handler->after_calls, ==, 0);

    g_object_unref(handler);
}

/*
 * The async path, which was always right. It is here as the control: the
 * two paths differ only in whether a timeout is armed, so any outcome
 * they disagree about is a bug in one of them.
 */
static void
test_async_path_reports_failure(void)
{
    PodEngineStats   stats;
    SignalCounts     counts;
    TestFailHandler *handler = NULL;

    counts.completed = 0;
    counts.failed    = 0;

    run_case(30, DSL_TWO_BINDINGS, &stats, &counts, &handler);

    g_assert_cmpuint(handler->boom_calls, ==, 1);
    g_assert_cmpuint((guint)stats.handlers_failed, ==, 1);
    g_assert_cmpuint((guint)stats.handlers_succeeded, ==, 0);
    g_assert_cmpuint(counts.failed, ==, 1);
    g_assert_cmpuint(counts.completed, ==, 0);
    g_assert_cmpuint(handler->after_calls, ==, 0);

    g_object_unref(handler);
}

/*
 * A handler that succeeds must still be reported as succeeding on the
 * synchronous path -- the fix must not turn every dispatch into a
 * failure.
 */
static void
test_sync_path_reports_success(void)
{
    PodEngineStats   stats;
    SignalCounts     counts;
    TestFailHandler *handler = NULL;
    const gchar     *dsl =
        "pod p = fail_source->new();\n"
        "p->on_test => fail_handler->after();\n";

    counts.completed = 0;
    counts.failed    = 0;

    run_case(0, dsl, &stats, &counts, &handler);

    g_assert_cmpuint(handler->after_calls, ==, 1);
    g_assert_cmpuint((guint)stats.handlers_failed, ==, 0);
    g_assert_cmpuint((guint)stats.handlers_succeeded, ==, 1);
    g_assert_cmpuint(counts.failed, ==, 0);
    g_assert_cmpuint(counts.completed, ==, 1);

    g_object_unref(handler);
}

/*
 * A handler-only module is resolved from the module manager's template,
 * which is in no pod and in no pod_instances array. Nothing activated
 * it: the engine patched around that at three inline-code call sites
 * and left the dispatcher alone, so `crispy->run_file` from a binding
 * emitted criticals per event while the same call worked in the REPL --
 * where pod_module_manager_activate_all() had run.
 */
static void
test_binding_handler_is_activated(void)
{
    PodEngineStats   stats;
    SignalCounts     counts;
    TestFailHandler *handler = NULL;
    const gchar     *dsl =
        "pod p = fail_source->new();\n"
        "p->on_test => fail_handler->after();\n";

    counts.completed = 0;
    counts.failed    = 0;

    run_case(0, dsl, &stats, &counts, &handler);

    g_assert_cmpuint(handler->after_calls, ==, 1);
    g_assert_true(handler->active_when_called);

    g_object_unref(handler);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/handler-failure/sync-path-reports-failure",
                    test_sync_path_reports_failure);
    g_test_add_func("/handler-failure/async-path-reports-failure",
                    test_async_path_reports_failure);
    g_test_add_func("/handler-failure/sync-path-reports-success",
                    test_sync_path_reports_success);
    g_test_add_func("/handler-dispatch/binding-handler-is-activated",
                    test_binding_handler_is_activated);

    return g_test_run();
}
