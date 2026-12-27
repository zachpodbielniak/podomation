/*
 * test-engine-flood.c - Events that arrive while a handler is waited for
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * A handler with a timeout runs on a worker while the engine waits in a
 * main loop. Every event that arrived meanwhile was dispatched inside that
 * wait, each in a deeper one, until the stack was gone. They queue now:
 * one is dispatched at a time, in the order they came, no more of them are
 * kept than fit, and a stop or a reload does not wait for all of them.
 */

#include <podomation.h>
#include <glib/gstdio.h>
#include <signal.h>
#include <string.h>

#include "mock-event-source.h"
#include "pod-test-quiet.h"

/* ------------------------------------------------------------------ */
/* A handler module: slow() waits for the test, record() keeps text    */
/* ------------------------------------------------------------------ */

#define TEST_TYPE_FLOOD_HANDLER (test_flood_handler_get_type())

G_DECLARE_FINAL_TYPE(TestFloodHandler, test_flood_handler,
                     TEST, FLOOD_HANDLER, PodModule)

struct _TestFloodHandler
{
    PodModule           parent_instance;

    GMutex              lock;        /* everything below */
    GCond               cond;
    gboolean            released;    /* slow() returns at once */
    guint               running;     /* slow()s that wait now */
    guint               most;        /* the most that ever did */
    GPtrArray          *recorded;    /* gchar*, in order */

    PodMockEventSource *bye;         /* fires on_bye when the engine stops */
};

static void flood_handler_iface_init(PodEventHandlerInterface *iface);
static void flood_hook_iface_init(PodLifecycleHookInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(TestFloodHandler, test_flood_handler,
                              POD_TYPE_MODULE,
                              G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                                                    flood_handler_iface_init)
                              G_IMPLEMENT_INTERFACE(POD_TYPE_LIFECYCLE_HOOK,
                                                    flood_hook_iface_init))

/* On a worker, as every handler with a timeout is. */
static gboolean
flood_handle_event(PodEventHandler  *handler,
                   const gchar      *event_name,
                   GVariant         *event_data,
                   GVariant         *params,
                   GVariant        **result)
{
    TestFloodHandler *self = TEST_FLOOD_HANDLER(handler);

    (void)event_data;
    (void)result;

    g_mutex_lock(&self->lock);
    if (g_strcmp0(event_name, "record") == 0)
    {
        gchar *text = NULL;

        g_variant_get_child(params, 0, "s", &text);
        g_ptr_array_add(self->recorded, text);
    }
    else
    {
        self->running++;
        self->most = MAX(self->most, self->running);
        while (!self->released)
            g_cond_wait(&self->cond, &self->lock);
        self->running--;
    }
    g_mutex_unlock(&self->lock);
    return TRUE;
}

static const gchar *const *
flood_supported(PodEventHandler *handler)
{
    static const gchar *names[] = { "slow", "record", NULL };

    (void)handler;
    return names;
}

static void
flood_release(TestFloodHandler *self,
              gboolean          released)
{
    g_mutex_lock(&self->lock);
    self->released = released;
    g_cond_broadcast(&self->cond);
    g_mutex_unlock(&self->lock);
}

/* What the engine's own on_shutdown event does; and the handler that is
 * waited for may finish now that the engine is stopping. */
static void
flood_engine_stop(PodLifecycleHook *hook)
{
    TestFloodHandler *self = TEST_FLOOD_HANDLER(hook);

    if (self->bye != NULL)
        pod_mock_event_source_fire(self->bye, "on_bye", NULL);
    flood_release(self, TRUE);
}

static const gchar *
flood_get_name(PodModule *module)
{
    (void)module;
    return "flood";
}

static gboolean
flood_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
flood_deactivate(PodModule *module)
{
    (void)module;
}

static void
test_flood_handler_finalize(GObject *object)
{
    TestFloodHandler *self = TEST_FLOOD_HANDLER(object);

    g_ptr_array_unref(self->recorded);
    g_mutex_clear(&self->lock);
    g_cond_clear(&self->cond);
    G_OBJECT_CLASS(test_flood_handler_parent_class)->finalize(object);
}

static void
test_flood_handler_class_init(TestFloodHandlerClass *klass)
{
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    G_OBJECT_CLASS(klass)->finalize = test_flood_handler_finalize;
    module_class->get_name   = flood_get_name;
    module_class->activate   = flood_activate;
    module_class->deactivate = flood_deactivate;
}

static void
flood_handler_iface_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = flood_handle_event;
    iface->get_supported_handlers = flood_supported;
}

static void
flood_hook_iface_init(PodLifecycleHookInterface *iface)
{
    iface->on_engine_stop = flood_engine_stop;
}

static void
test_flood_handler_init(TestFloodHandler *self)
{
    g_mutex_init(&self->lock);
    g_cond_init(&self->cond);
    self->recorded = g_ptr_array_new_with_free_func(g_free);
}

/* ------------------------------------------------------------------ */
/* Fixture                                                             */
/* ------------------------------------------------------------------ */

static const gchar flood_dsl[] =
    "pod p = mock_source->New();\n"
    "var v = \"{greeting}\";\n"
    "p->on_test => flood->slow() | flood->record(\"{v} {event->n}\");\n"
    "p->on_bye => flood->record(\"bye\");\n";

typedef struct
{
    PodEngine          *engine;
    TestFloodHandler   *handler;
    PodMockEventSource *source;
    gchar              *dir;
    gchar              *path;
    guint               fired;
    gsize               size;     /* bytes of padding in each event */
} Flood;

static void
flood_write_config(Flood       *f,
                   const gchar *greeting)
{
    g_autofree gchar *text = g_strdup_printf(
        "engine:\n  handler_timeout_seconds: 30\n"
        "  graceful_shutdown_timeout: 1\n"
        "variables:\n  global:\n    greeting: %s\n", greeting);

    g_assert_true(g_file_set_contents(f->path, text, -1, NULL));
}

static void
flood_set_up(Flood *f)
{
    PodModuleManager *mgr;
    GError           *error = NULL;

    memset(f, 0, sizeof *f);
    f->dir  = g_dir_make_tmp("pod-flood-XXXXXX", NULL);
    f->path = g_build_filename(f->dir, "config.yaml", NULL);
    flood_write_config(f, "one");

    f->engine = pod_engine_new();
    g_assert_true(pod_config_load_from_file(pod_engine_get_config(f->engine),
                                            f->path, &error));
    g_assert_no_error(error);
    mgr = pod_engine_get_module_manager(f->engine);
    g_assert_true(pod_module_manager_register(mgr,
        POD_MODULE(pod_mock_event_source_new())));
    f->handler = g_object_new(TEST_TYPE_FLOOD_HANDLER, NULL);
    g_assert_true(pod_module_manager_register(mgr, POD_MODULE(f->handler)));
    g_assert_true(pod_engine_parse_dsl(f->engine, flood_dsl, &error));
    g_assert_no_error(error);
    f->source = POD_MOCK_EVENT_SOURCE(
        pod_pod_get_source(pod_engine_get_pod(f->engine, "p")));
}

static void
flood_tear_down(Flood *f)
{
    pod_engine_stop(f->engine);
    while (g_main_context_iteration(NULL, FALSE))
        ;
    g_object_unref(f->engine);
    g_unlink(f->path);
    g_rmdir(f->dir);
    g_free(f->path);
    g_free(f->dir);
}

static void
flood_fire(Flood *f)
{
    GVariantBuilder    builder;
    g_autoptr(GVariant) data = NULL;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "n",
                          g_variant_new_take_string(
                              g_strdup_printf("%u", f->fired++)));
    if (f->size > 0)
        g_variant_builder_add(&builder, "{sv}", "padding",
                              g_variant_new_take_string(
                                  g_strnfill(f->size, 'x')));
    data = g_variant_ref_sink(g_variant_builder_end(&builder));
    pod_mock_event_source_fire(f->source, "on_test", data);
}

static gboolean
fire_cb(gpointer data)
{
    flood_fire(data);
    return G_SOURCE_REMOVE;
}

/* A source of its own per event, as a broker's client makes them. */
static void
flood_attach(Flood *f,
             guint  n)
{
    while (n-- > 0)
        g_idle_add_full(G_PRIORITY_DEFAULT, fire_cb, f, NULL);
}

static gboolean
release_cb(gpointer data)
{
    Flood *f = data;

    flood_release(f->handler, TRUE);
    return G_SOURCE_REMOVE;
}

/* Runs until nothing has waited and @n are recorded, at most 60 s. */
static void
run_until_recorded(Flood *f,
                   guint  n)
{
    gint64 end = g_get_monotonic_time() + 60 * G_TIME_SPAN_SECOND;

    while (f->handler->recorded->len < n && g_get_monotonic_time() < end)
        g_main_context_iteration(NULL, TRUE);
    g_assert_cmpuint(f->handler->recorded->len, ==, n);
}

/* ------------------------------------------------------------------ */
/* Tests                                                               */
/* ------------------------------------------------------------------ */

/*
 * Breaks if an event is dispatched inside the wait for another's handler,
 * if any is lost while there is room, if the order changes, or if more are
 * kept than the queue holds; and what was dropped has to be said, once.
 */
static void
test_flood_bounded(gconstpointer data)
{
    /* A great many small ones, or fewer that are a megabyte each. */
    gboolean          large = GPOINTER_TO_INT(data);
    guint             n     = large ? 100 : 25000;
    Flood             f;
    PodTestQuiet      quiet;
    g_autofree gchar *said = NULL;
    const gchar      *first;
    guint64           dropped;
    guint             i;

    flood_set_up(&f);
    f.size = large ? 1024 * 1024 : 0;
    g_assert_true(pod_engine_start_embedded(f.engine, NULL));

    pod_test_quiet_begin(&quiet);
    /* Behind all of them, on the same context. */
    flood_attach(&f, n);
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, release_cb, &f, NULL);
    while (f.fired < n || !f.handler->released)
        g_main_context_iteration(NULL, TRUE);

    dropped = pod_engine_get_stats(f.engine)->events_dropped;
    g_assert_cmpuint(dropped, >, 0);
    g_assert_cmpuint(n - dropped, >=, large ? 60 : 10000);
    g_assert_cmpuint(n - dropped, <=, large ? 65 : 10001);
    run_until_recorded(&f, n - (guint)dropped);
    said = pod_test_quiet_end(&quiet);

    g_assert_cmpuint(f.handler->most, ==, 1);
    g_assert_cmpuint(pod_engine_get_queued_event_count(f.engine), ==, 0);
    for (i = 0; i < f.handler->recorded->len; i++)
    {
        g_autofree gchar *want = g_strdup_printf("one %u", i);

        g_assert_cmpstr(g_ptr_array_index(f.handler->recorded, i), ==, want);
    }
    first = strstr(said, "arrive faster");
    g_assert_nonnull(first);
    g_assert_null(strstr(first + 1, "arrive faster"));

    flood_tear_down(&f);
}

/* A stop with a queue of slow events ends after graceful_shutdown_timeout
 * and says how many it left. */
static void
test_flood_stop_is_bounded(void)
{
    Flood             f;
    PodTestQuiet      quiet;
    g_autofree gchar *said = NULL;
    gint64            started;

    flood_set_up(&f);
    g_assert_true(pod_engine_start_embedded(f.engine, NULL));

    pod_test_quiet_begin(&quiet);
    flood_attach(&f, 10001);
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, release_cb, &f, NULL);
    /* Out of the first event's wait: the rest are queued. */
    while (!f.handler->released)
        g_main_context_iteration(NULL, TRUE);
    g_assert_cmpuint(pod_engine_get_queued_event_count(f.engine), >, 9000);

    pod_config_set_graceful_shutdown_timeout(
        pod_engine_get_config(f.engine), 0);
    started = g_get_monotonic_time();
    pod_engine_stop(f.engine);
    g_assert_cmpint(g_get_monotonic_time() - started, <,
                    20 * G_TIME_SPAN_SECOND);
    said = pod_test_quiet_end(&quiet);

    g_assert_cmpuint(pod_engine_get_queued_event_count(f.engine), ==, 0);
    g_assert_nonnull(strstr(said, "did not get to them"));
    g_assert_cmpuint(pod_engine_get_stats(f.engine)->events_dropped, >, 9000);
    flood_tear_down(&f);
}

/* --- Signals while a handler is waited for --- */

static gboolean
hangup_cb(gpointer data)
{
    Flood *f = data;
    guint  i;

    flood_write_config(f, "two");
    raise(SIGHUP);
    for (i = 0; i < 5; i++)
        flood_fire(f);
    g_timeout_add(300, release_cb, f);
    return G_SOURCE_REMOVE;
}

static gboolean
terminate_cb(gpointer data)
{
    Flood *f = data;

    f->handler->bye = f->source;
    raise(SIGTERM);
    flood_fire(f);
    flood_fire(f);
    return G_SOURCE_REMOVE;
}

/* Once the first six are through, a seventh; then one more that is still
 * waited for when SIGTERM comes. */
static gboolean
watch_cb(gpointer data)
{
    Flood *f = data;

    if (f->handler->recorded->len == 6 && f->fired == 6)
    {
        flood_fire(f);
        return G_SOURCE_CONTINUE;
    }
    if (f->handler->recorded->len < 7)
        return G_SOURCE_CONTINUE;

    flood_release(f->handler, FALSE);
    g_idle_add(terminate_cb, f);
    flood_fire(f);
    return G_SOURCE_REMOVE;
}

/*
 * Breaks if a SIGHUP during a slow handler is lost, if the events that
 * waited are, or if a SIGTERM during one runs the rest of its pipe or what
 * waits behind it, or swallows the events of the shutdown itself.
 */
static void
test_flood_signals(void)
{
    static const gchar *const want[] = {
        "one 0", NULL, NULL, NULL, NULL, NULL, "two 6", "bye"
    };
    Flood             f;
    PodTestQuiet      quiet;
    g_autofree gchar *said = NULL;
    guint             i;

    flood_set_up(&f);
    pod_test_quiet_begin(&quiet);
    g_idle_add_full(G_PRIORITY_HIGH, fire_cb, &f, NULL);
    g_idle_add(hangup_cb, &f);
    g_timeout_add(20, watch_cb, &f);
    g_assert_true(pod_engine_start(f.engine, NULL));
    said = pod_test_quiet_end(&quiet);

    g_assert_cmpuint(pod_engine_get_stats(f.engine)->config_reloads, ==, 1);
    g_assert_nonnull(strstr(said, "reloading once"));
    g_assert_cmpuint(f.handler->recorded->len, ==, G_N_ELEMENTS(want));
    for (i = 0; i < G_N_ELEMENTS(want); i++)
    {
        const gchar      *got = g_ptr_array_index(f.handler->recorded, i);
        g_autofree gchar *end = g_strdup_printf(" %u", i);

        /* Which of the two the waiting five are given is not promised. */
        if (want[i] != NULL)
            g_assert_cmpstr(got, ==, want[i]);
        else
            g_assert_true(g_str_has_suffix(got, end));
    }
    g_assert_cmpuint(f.handler->most, ==, 1);

    flood_tear_down(&f);
}

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_data_func("/flood/many", GINT_TO_POINTER(FALSE),
                         test_flood_bounded);
    g_test_add_data_func("/flood/large", GINT_TO_POINTER(TRUE),
                         test_flood_bounded);
    g_test_add_func("/flood/stop-is-bounded", test_flood_stop_is_bounded);
    g_test_add_func("/flood/signals", test_flood_signals);
    return g_test_run();
}
