/*
 * test-pending.c - A handler that answers later parks its pipe
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * pod-pending.h: a handler may ask for a pending answer, start its work,
 * and wait; the engine parks the pipe on the dispatch's own stack and the
 * thread goes back to whoever fired the event. These tests hold that:
 *
 *   - the pipe resumes when the work completes, and its next step sees
 *     the answer ({pipe->...}) exactly as if it had come at once;
 *   - while it is parked the firing call has returned, and events fired
 *     meanwhile are queued and dispatched in order afterwards;
 *   - an embedder's resume function is the one that resumes it;
 *   - stopping the engine fails a parked pipe (G_IO_ERROR_CANCELLED),
 *     skips its remaining steps and lets go of it, and a late answer
 *     after that changes nothing;
 *   - a deadline fails it with G_IO_ERROR_TIMED_OUT;
 *   - a synchronous handler is unchanged, and pod_pending_begin() outside
 *     a dispatch answers NULL.
 *
 * Nothing here iterates a nested loop: each test fires from its own body
 * and then runs the default context until what it waits for has happened,
 * bounded, so a regression fails instead of hanging.
 */

#include <podomation.h>
#include <string.h>

#include "mock-event-source.h"

/* ------------------------------------------------------------------ */
/* A handler module: later() parks, record() keeps what it is given     */
/* ------------------------------------------------------------------ */

#define TEST_TYPE_PEND_HANDLER (test_pend_handler_get_type())

G_DECLARE_FINAL_TYPE(TestPendHandler, test_pend_handler,
                     TEST, PEND_HANDLER, PodModule)

struct _TestPendHandler
{
    PodModule  parent_instance;

    /* The test's latch: later()'s workers answer once it is released. */
    GMutex     lock;
    GCond      cond;
    gboolean   released;
    GPtrArray *workers;      /* GThread* to join */

    guint      deadline_ms;  /* later()'s pod_pending_begin() timeout */
    gboolean   last_parked;  /* later() got a pending answer */
    GError    *last_error;   /* what its wait answered */
    GPtrArray *recorded;     /* gchar*: record()'s argument, in order */
};

static void test_pend_handler_iface_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(TestPendHandler, test_pend_handler,
                              POD_TYPE_MODULE,
                              G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                                                    test_pend_handler_iface_init))

typedef struct
{
    TestPendHandler *handler;
    PodPending      *pending;   /* the completer's reference */
    gchar           *text;
} PendWork;

/* On a worker thread: waits for the latch, then answers. */
static gpointer
pend_work_thread(gpointer data)
{
    PendWork        *work = data;
    TestPendHandler *self = work->handler;
    GVariantBuilder  builder;
    gchar           *upper;

    g_mutex_lock(&self->lock);
    while (!self->released)
        g_cond_wait(&self->cond, &self->lock);
    g_mutex_unlock(&self->lock);

    upper = g_ascii_strup(work->text, -1);
    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "text",
                          g_variant_new_string(upper));
    g_variant_builder_add(&builder, "{sv}", "count",
                          g_variant_new_int64(7));
    pod_pending_complete(work->pending, g_variant_builder_end(&builder),
                         NULL);

    g_free(upper);
    g_free(work->text);
    g_free(work);
    return NULL;
}

static gboolean
pend_handle_event(PodEventHandler  *handler,
                  const gchar      *event_name,
                  GVariant         *event_data,
                  GVariant         *params,
                  GVariant        **result)
{
    TestPendHandler *self = TEST_PEND_HANDLER(handler);
    GVariant        *child = NULL;
    const gchar     *arg = "";

    (void)event_data;

    if (params != NULL && g_variant_n_children(params) > 0)
    {
        child = g_variant_get_child_value(params, 0);
        arg = g_variant_get_string(child, NULL);
    }

    if (g_strcmp0(event_name, "record") == 0)
    {
        g_ptr_array_add(self->recorded, g_strdup(arg));
        g_clear_pointer(&child, g_variant_unref);
        return TRUE;
    }

    if (g_strcmp0(event_name, "later") == 0)
    {
        PodPending *pending;
        PendWork   *work;
        gboolean    ok;

        pending = pod_pending_begin(self->deadline_ms);
        self->last_parked = pending != NULL;
        g_clear_error(&self->last_error);
        if (pending == NULL)
        {
            g_clear_pointer(&child, g_variant_unref);
            return FALSE;
        }

        /* begin() handed over two references: the completer's goes to
         * the worker, the waiter's to pod_pending_wait(). */
        work = g_new0(PendWork, 1);
        work->handler = self;
        work->pending = pending;
        work->text    = g_strdup(arg);
        g_ptr_array_add(self->workers,
                        g_thread_new("pend-work", pend_work_thread, work));

        g_clear_pointer(&child, g_variant_unref);
        ok = pod_pending_wait(pending, result, &self->last_error);
        return ok;
    }

    g_clear_pointer(&child, g_variant_unref);
    return FALSE;
}

static const gchar *const *
pend_supported(PodEventHandler *handler)
{
    static const gchar *names[] = { "later", "record", NULL };

    (void)handler;
    return names;
}

static const gchar *
pend_get_name(PodModule *module)
{
    (void)module;
    return "pend";
}

static gboolean
pend_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pend_deactivate(PodModule *module)
{
    (void)module;
}

static void
test_pend_handler_finalize(GObject *object)
{
    TestPendHandler *self = TEST_PEND_HANDLER(object);

    g_ptr_array_unref(self->workers);
    g_ptr_array_unref(self->recorded);
    g_clear_error(&self->last_error);
    g_mutex_clear(&self->lock);
    g_cond_clear(&self->cond);
    G_OBJECT_CLASS(test_pend_handler_parent_class)->finalize(object);
}

static void
test_pend_handler_class_init(TestPendHandlerClass *klass)
{
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    G_OBJECT_CLASS(klass)->finalize = test_pend_handler_finalize;
    module_class->get_name   = pend_get_name;
    module_class->activate   = pend_activate;
    module_class->deactivate = pend_deactivate;
}

static void
test_pend_handler_iface_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pend_handle_event;
    iface->get_supported_handlers = pend_supported;
}

static void
test_pend_handler_init(TestPendHandler *self)
{
    g_mutex_init(&self->lock);
    g_cond_init(&self->cond);
    self->workers  = g_ptr_array_new();
    self->recorded = g_ptr_array_new_with_free_func(g_free);
}

/* Lets later()'s workers answer, and waits for them to have. */
static void
pend_release(TestPendHandler *self)
{
    guint i;

    g_mutex_lock(&self->lock);
    self->released = TRUE;
    g_cond_broadcast(&self->cond);
    g_mutex_unlock(&self->lock);
    for (i = 0; i < self->workers->len; i++)
        g_thread_join(g_ptr_array_index(self->workers, i));
    g_ptr_array_set_size(self->workers, 0);
}

/* ------------------------------------------------------------------ */
/* Fixture                                                             */
/* ------------------------------------------------------------------ */

static const gchar pipe_dsl[] =
    "pod p = mock_source->New();\n"
    "p->on_test => pend->later(\"{event->word}\") "
    "| pend->record(\"{pipe->text} {pipe->count}\");\n";

typedef struct
{
    PodEngine          *engine;
    TestPendHandler    *handler;
    PodMockEventSource *source;
    guint               resumes;   /* the resume function's calls */
} Fixture;

static void
fixture_set_up(Fixture       *f,
               gconstpointer  data)
{
    PodModuleManager   *mgr;
    PodMockEventSource *source;
    GError             *error = NULL;

    (void)data;
    f->engine = pod_engine_new();
    pod_config_set_handler_timeout_seconds(pod_engine_get_config(f->engine),
                                           0);
    mgr = pod_engine_get_module_manager(f->engine);
    source = pod_mock_event_source_new();
    g_assert_true(pod_module_manager_register(mgr, POD_MODULE(source)));
    f->handler = g_object_new(TEST_TYPE_PEND_HANDLER, NULL);
    g_assert_true(pod_module_manager_register(mgr,
                                              POD_MODULE(f->handler)));
    g_assert_true(pod_engine_parse_dsl(f->engine, pipe_dsl, &error));
    g_assert_no_error(error);
    g_assert_true(pod_engine_start_embedded(f->engine, &error));
    g_assert_no_error(error);
    f->source = POD_MOCK_EVENT_SOURCE(
        pod_pod_get_source(pod_engine_get_pod(f->engine, "p")));
}

static void
fixture_tear_down(Fixture       *f,
                  gconstpointer  data)
{
    (void)data;
    pod_engine_stop(f->engine);
    /* Any worker still waiting answers into a failed pending. */
    pend_release(f->handler);
    /* A resume scheduled for a pipe already gone finds nothing to do. */
    while (g_main_context_iteration(NULL, FALSE))
        ;
    g_object_unref(f->engine);
}

static void
fire(Fixture     *f,
     const gchar *word)
{
    GVariantBuilder builder;
    GVariant       *data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "word",
                          g_variant_new_string(word));
    data = g_variant_ref_sink(g_variant_builder_end(&builder));
    pod_mock_event_source_fire(f->source, "on_test", data);
    g_variant_unref(data);
}

/* Runs the default context until @n things are recorded, at most 10 s. */
static void
run_until_recorded(Fixture *f,
                   guint    n)
{
    gint64 end = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;

    while (f->handler->recorded->len < n && g_get_monotonic_time() < end)
        g_main_context_iteration(NULL, TRUE);
    g_assert_cmpuint(f->handler->recorded->len, ==, n);
}

static void
run_until_unparked(Fixture *f)
{
    gint64 end = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;

    while (pod_engine_has_parked_pipe(f->engine) &&
           g_get_monotonic_time() < end)
        g_main_context_iteration(NULL, TRUE);
    g_assert_false(pod_engine_has_parked_pipe(f->engine));
}

/* ------------------------------------------------------------------ */
/* Tests                                                               */
/* ------------------------------------------------------------------ */

/*
 * Breaks if a pending handler blocks the thread that fired the event, if
 * the pipe's next step does not see the answer, or if events fired while
 * it is parked are lost, run beside it, or run out of order.
 */
static void
test_pending_resumes_pipe(Fixture       *f,
                          gconstpointer  data)
{
    (void)data;

    fire(f, "hello");
    /* The firing call came back with the work still outstanding. */
    g_assert_true(f->handler->last_parked);
    g_assert_true(pod_engine_has_parked_pipe(f->engine));
    g_assert_cmpuint(f->handler->recorded->len, ==, 0);

    /* Fired meanwhile: waits its turn rather than running beside it. */
    fire(f, "second");
    g_assert_cmpuint(pod_engine_get_queued_event_count(f->engine), ==, 1);
    g_assert_cmpuint(f->handler->recorded->len, ==, 0);

    pend_release(f->handler);
    run_until_recorded(f, 2);
    g_assert_cmpstr(g_ptr_array_index(f->handler->recorded, 0), ==,
                    "HELLO 7");
    g_assert_cmpstr(g_ptr_array_index(f->handler->recorded, 1), ==,
                    "SECOND 7");
    g_assert_cmpuint(pod_engine_get_queued_event_count(f->engine), ==, 0);
    g_assert_false(pod_engine_has_parked_pipe(f->engine));
}

static void
counting_resume(PodEngine         *engine,
                PodResumeCallback  resume,
                gpointer           resume_data,
                gpointer           user_data)
{
    Fixture *f = user_data;

    g_assert_true(engine == f->engine);
    f->resumes++;
    resume(resume_data);
}

/* Breaks if the engine resumes a pipe without the embedder's function. */
static void
test_pending_resume_func(Fixture       *f,
                         gconstpointer  data)
{
    (void)data;

    pod_engine_set_resume_func(f->engine, counting_resume, f, NULL);
    fire(f, "via");
    g_assert_true(pod_engine_has_parked_pipe(f->engine));
    pend_release(f->handler);
    run_until_recorded(f, 1);
    g_assert_cmpstr(g_ptr_array_index(f->handler->recorded, 0), ==, "VIA 7");
    g_assert_cmpuint(f->resumes, ==, 1);
}

/*
 * Breaks if stopping the engine leaves a parked pipe behind, runs its
 * remaining steps, or answers it with anything but a cancellation; and
 * if the late answer from the work, after that, touches anything.
 */
static void
test_pending_stop_fails_parked(Fixture       *f,
                               gconstpointer  data)
{
    (void)data;

    fire(f, "doomed");
    g_assert_true(pod_engine_has_parked_pipe(f->engine));

    /* The engine says what it fails, then that the handler failed, as
     * for any failed handler. */
    g_test_expect_message("Podomation", G_LOG_LEVEL_MESSAGE,
                          "*failing the pipe parked on 'on_test'*");
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*handler 'later' failed*");
    pod_engine_stop(f->engine);
    g_test_assert_expected_messages();
    g_assert_false(pod_engine_has_parked_pipe(f->engine));
    g_assert_error(f->handler->last_error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
    g_assert_cmpuint(f->handler->recorded->len, ==, 0);

    /* The work answers after all: nobody is waiting, nothing runs. */
    pend_release(f->handler);
    while (g_main_context_iteration(NULL, FALSE))
        ;
    g_assert_cmpuint(f->handler->recorded->len, ==, 0);
}

/* Breaks if a parked pipe outlives its deadline. */
static void
test_pending_deadline(Fixture       *f,
                      gconstpointer  data)
{
    (void)data;

    f->handler->deadline_ms = 50;
    fire(f, "slow");
    g_assert_true(pod_engine_has_parked_pipe(f->engine));
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*handler 'later' failed*");
    run_until_unparked(f);
    g_test_assert_expected_messages();
    g_assert_error(f->handler->last_error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT);
    g_assert_cmpuint(f->handler->recorded->len, ==, 0);
}

/* Breaks if pod_pending_begin() answers outside any dispatch. */
static void
test_pending_outside_dispatch(void)
{
    g_assert_null(pod_pending_begin(0));
}

/*
 * Breaks if a handler that answers at once behaves differently now that
 * every dispatch has a stack of its own: a pipe of synchronous steps runs
 * to its end inside the firing call, as before.
 */
static void
test_synchronous_unchanged(void)
{
    static const gchar sync_dsl[] =
        "pod p = mock_source->New();\n"
        "p->on_test => pend->record(\"{event->word}\") "
        "| pend->record(\"again\");\n";
    PodEngine          *engine;
    PodModuleManager   *mgr;
    TestPendHandler    *handler;
    PodMockEventSource *source;
    GVariantBuilder     builder;
    GVariant           *word;
    GError             *error = NULL;

    engine = pod_engine_new();
    pod_config_set_handler_timeout_seconds(pod_engine_get_config(engine), 0);
    mgr = pod_engine_get_module_manager(engine);
    g_assert_true(pod_module_manager_register(mgr,
        POD_MODULE(pod_mock_event_source_new())));
    handler = g_object_new(TEST_TYPE_PEND_HANDLER, NULL);
    g_assert_true(pod_module_manager_register(mgr, POD_MODULE(handler)));
    g_assert_true(pod_engine_parse_dsl(engine, sync_dsl, &error));
    g_assert_no_error(error);
    g_assert_true(pod_engine_start_embedded(engine, &error));
    g_assert_no_error(error);
    source = POD_MOCK_EVENT_SOURCE(
        pod_pod_get_source(pod_engine_get_pod(engine, "p")));

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "word",
                          g_variant_new_string("now"));
    word = g_variant_ref_sink(g_variant_builder_end(&builder));
    pod_mock_event_source_fire(source, "on_test", word);
    g_variant_unref(word);

    g_assert_cmpuint(handler->recorded->len, ==, 2);
    g_assert_cmpstr(g_ptr_array_index(handler->recorded, 0), ==, "now");
    g_assert_false(pod_engine_has_parked_pipe(engine));
    g_assert_false(pod_engine_is_dispatching_here(engine));

    pod_engine_stop(engine);
    g_object_unref(engine);
}

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add("/pending/resumes-pipe", Fixture, NULL, fixture_set_up,
               test_pending_resumes_pipe, fixture_tear_down);
    g_test_add("/pending/resume-func", Fixture, NULL, fixture_set_up,
               test_pending_resume_func, fixture_tear_down);
    g_test_add("/pending/stop-fails-parked", Fixture, NULL, fixture_set_up,
               test_pending_stop_fails_parked, fixture_tear_down);
    g_test_add("/pending/deadline", Fixture, NULL, fixture_set_up,
               test_pending_deadline, fixture_tear_down);
    g_test_add_func("/pending/outside-dispatch",
                    test_pending_outside_dispatch);
    g_test_add_func("/pending/synchronous-unchanged",
                    test_synchronous_unchanged);

    return g_test_run();
}
