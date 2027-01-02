/*
 * test-source-work.c - PodSourceWork, the blocking work of a source
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a source gets from it, with a call on a thread and with a program:
 *   the loop goes on, the answer comes on it     /source-work/call, /program
 *   steps follow one another in one run          /source-work/steps
 *   one run at a time, one more is remembered    /source-work/one-at-a-time
 *   nothing is answered after a stop             /source-work/stop-*
 *   the owner is not kept, and not missed        /source-work/owner-gone
 *   errors reach the source                      /source-work/errors
 *   a program that writes too much is one        /source-work/program-limit
 *   a stop in a callback ends it there           /source-work/stop-in-callback
 * The sources that use it have the same questions asked of them in
 * test-{audio,fs-btrfs,fs-zfs}-{gap,offload}.c.
 */

#include <string.h>

#include <podomation.h>

/* ------------------------------------------------------------------ */
/* A source: a GObject with what a test wants of it behind it           */
/* ------------------------------------------------------------------ */

typedef struct
{
    GMainContext *context;
    PodSourceWork *work;
    GThread      *loop;
    guint         begins;
    guint         answers;
    guint         steps;         /* asked for by one run */
    guint         step;
    guint         sleep_ms;
    gboolean      fail;
    gboolean      stop_in_answer;
    gboolean      kick_in_answer;
    GString      *trace;
} Probe;

/* Counted from threads. */
static gint calls_out;
static gint calls_most;
static gint calls_made;
static gint data_freed;
static gint results_freed;

static void
counts_reset(void)
{
    g_atomic_int_set(&calls_out, 0);
    g_atomic_int_set(&calls_most, 0);
    g_atomic_int_set(&calls_made, 0);
    g_atomic_int_set(&data_freed, 0);
    g_atomic_int_set(&results_freed, 0);
}

typedef struct
{
    guint    sleep_ms;
    gboolean fail;
    guint    number;
} Request;

static void
request_free(gpointer data)
{
    g_atomic_int_inc(&data_freed);
    g_free(data);
}

static void
result_free(gpointer data)
{
    g_atomic_int_inc(&results_freed);
    g_free(data);
}

/* Blocks, and does not mind being cancelled: the worst a server can do. */
static gpointer
work_sleep(gpointer data, GCancellable *cancellable, GError **error)
{
    Request *request = data;
    gint     out;

    g_assert_true(G_IS_CANCELLABLE(cancellable));
    out = g_atomic_int_add(&calls_out, 1) + 1;
    if (out > g_atomic_int_get(&calls_most))
        g_atomic_int_set(&calls_most, out);
    g_atomic_int_inc(&calls_made);

    g_usleep(request->sleep_ms * 1000);

    g_atomic_int_add(&calls_out, -1);
    if (request->fail)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_HOST_UNREACHABLE, "no");
        return NULL;
    }
    return g_strdup_printf("answer %u", request->number);
}

/* Blocks until it is cancelled. */
static gpointer
work_until_cancelled(gpointer data, GCancellable *cancellable, GError **error)
{
    (void)data;
    g_atomic_int_inc(&calls_out);
    g_atomic_int_inc(&calls_made);
    while (!g_cancellable_is_cancelled(cancellable))
        g_usleep(1000);
    g_cancellable_set_error_if_cancelled(cancellable, error);
    g_atomic_int_add(&calls_out, -1);
    return NULL;
}

static void probe_called(PodSourceWork *work, gpointer result,
                         const GError *error, gpointer owner);

static Probe *
probe_of(gpointer owner)
{
    return g_object_get_data(G_OBJECT(owner), "probe");
}

static void
probe_ask(Probe *probe, PodSourceWork *work)
{
    Request *request = g_new0(Request, 1);

    request->sleep_ms = probe->sleep_ms;
    request->fail     = probe->fail;
    request->number   = ++probe->step;
    pod_source_work_call(work, work_sleep, request, request_free,
                         probe_called, result_free);
}

static void
probe_called(PodSourceWork *work, gpointer result, const GError *error,
             gpointer owner)
{
    Probe *probe = probe_of(owner);

    g_assert_true(g_thread_self() == probe->loop);
    g_assert_true(probe->context == NULL ||
                  g_main_context_is_owner(probe->context));
    probe->answers++;
    g_string_append_printf(probe->trace, "[%s]",
                           error != NULL ? error->message
                                         : (const gchar *)result);

    if (probe->kick_in_answer)
    {
        probe->kick_in_answer = FALSE;
        pod_source_work_kick(work);
        pod_source_work_kick(work);
    }
    if (probe->stop_in_answer)
        pod_source_work_stop(work);
    if (probe->step < probe->steps)
        probe_ask(probe, work);
}

static void
probe_begin(PodSourceWork *work, gpointer owner)
{
    Probe *probe = probe_of(owner);

    g_assert_true(g_thread_self() == probe->loop);
    probe->begins++;
    g_string_append_c(probe->trace, 'B');
    probe->step = 0;
    if (probe->steps > 0)
        probe_ask(probe, work);
}

static GObject *
probe_new(Probe *probe, GMainContext *context, PodSourceWorkBegin begin,
          guint steps, guint sleep_ms)
{
    GObject *owner = g_object_new(G_TYPE_OBJECT, NULL);

    counts_reset();
    memset(probe, 0, sizeof(*probe));
    probe->context  = context;
    probe->loop     = g_thread_self();
    probe->steps    = steps;
    probe->sleep_ms = sleep_ms;
    probe->trace    = g_string_new(NULL);
    g_object_set_data(owner, "probe", probe);
    probe->work = pod_source_work_new(context, owner, begin);
    return owner;
}

static void
probe_clear(Probe *probe, GObject *owner)
{
    pod_source_work_stop(probe->work);
    g_clear_pointer(&probe->work, pod_source_work_unref);
    g_string_free(probe->trace, TRUE);
    g_clear_object(&owner);
}

/* Turns the loop for @ms. */
static void
turn(GMainContext *context, guint ms)
{
    gint64 end = g_get_monotonic_time() + (gint64)ms * 1000;

    while (g_get_monotonic_time() < end)
    {
        if (!g_main_context_iteration(context, FALSE))
            g_usleep(1000);
    }
}

/* ... until @count is @want, or for ten seconds; then a little longer, for
 * what should not happen any more. */
static void
turn_until(GMainContext *context, const guint *count, guint want)
{
    gint64 end = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;

    while (*count < want && g_get_monotonic_time() < end)
    {
        if (!g_main_context_iteration(context, FALSE))
            g_usleep(1000);
    }
    turn(context, 100);
    g_assert_cmpuint(*count, ==, want);
}

/* Until @made calls were made and none is out on a thread. */
static void
calls_wait(gint made)
{
    gint64 end = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;

    while ((g_atomic_int_get(&calls_made) < made ||
            g_atomic_int_get(&calls_out) > 0) &&
           g_get_monotonic_time() < end)
        g_usleep(1000);
    g_assert_cmpint(g_atomic_int_get(&calls_made), ==, made);
    g_assert_cmpint(g_atomic_int_get(&calls_out), ==, 0);
    g_usleep(20 * 1000);
}

static gboolean
tick(gpointer data)
{
    guint *ticks = data;

    (*ticks)++;
    return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* Tests                                                                */
/* ------------------------------------------------------------------ */

/* On a context of its own: the answer has to find it. */
static void
test_call(void)
{
    g_autoptr(GMainContext) context = g_main_context_new();
    g_autoptr(GSource)      timer = g_timeout_source_new(20);
    Probe                   probe;
    GObject                *owner;
    guint                   ticks = 0;
    gint64                  start;

    owner = probe_new(&probe, context, probe_begin, 1, 400);
    g_source_set_callback(timer, tick, &ticks, NULL);
    g_source_attach(timer, context);

    start = g_get_monotonic_time();
    pod_source_work_kick(probe.work);
    g_assert_cmpint(g_get_monotonic_time() - start, <, 200 * 1000);
    g_assert_cmpuint(probe.begins, ==, 1);

    turn_until(context, &probe.answers, 1);
    g_assert_cmpuint(ticks, >=, 10);
    g_assert_cmpstr(probe.trace->str, ==, "B[answer 1]");
    g_assert_cmpint(g_atomic_int_get(&data_freed), ==, 1);
    g_assert_cmpint(g_atomic_int_get(&results_freed), ==, 1);

    g_source_destroy(timer);
    probe_clear(&probe, owner);
}

static void
test_steps(void)
{
    Probe    probe;
    GObject *owner = probe_new(&probe, NULL, probe_begin, 3, 20);

    probe.kick_in_answer = TRUE;
    pod_source_work_kick(probe.work);
    turn_until(NULL, &probe.answers, 6);

    /* Both kicks come inside the first answer. They are one more run, and
     * that waits for the other two steps. */
    g_assert_cmpstr(probe.trace->str, ==,
                    "B[answer 1][answer 2][answer 3]"
                    "B[answer 1][answer 2][answer 3]");
    g_assert_cmpint(g_atomic_int_get(&calls_most), ==, 1);
    probe_clear(&probe, owner);
}

static void
test_one_at_a_time(void)
{
    Probe    probe;
    GObject *owner = probe_new(&probe, NULL, probe_begin, 1, 200);
    guint    i;

    for (i = 0; i < 5; i++)
        pod_source_work_kick(probe.work);
    g_assert_cmpuint(probe.begins, ==, 1);
    turn_until(NULL, &probe.answers, 2);
    g_assert_cmpuint(probe.begins, ==, 2);
    g_assert_cmpint(g_atomic_int_get(&calls_made), ==, 2);
    g_assert_cmpint(g_atomic_int_get(&calls_most), ==, 1);

    /* And it starts again after that. */
    pod_source_work_kick(probe.work);
    turn_until(NULL, &probe.answers, 3);
    probe_clear(&probe, owner);
}

/* A run that asks for nothing is over. */
static void
test_no_step(void)
{
    Probe    probe;
    GObject *owner = probe_new(&probe, NULL, probe_begin, 0, 0);

    pod_source_work_kick(probe.work);
    pod_source_work_kick(probe.work);
    g_assert_cmpuint(probe.begins, ==, 2);
    probe_clear(&probe, owner);
}

static void
test_errors(void)
{
    Probe    probe;
    GObject *owner = probe_new(&probe, NULL, probe_begin, 1, 0);

    probe.fail = TRUE;
    pod_source_work_kick(probe.work);
    turn_until(NULL, &probe.answers, 1);
    probe.fail = FALSE;
    pod_source_work_kick(probe.work);
    turn_until(NULL, &probe.answers, 2);
    g_assert_cmpstr(probe.trace->str, ==, "B[no]B[answer 1]");
    probe_clear(&probe, owner);
}

/*
 * A source that is stopped and started again while a call is out that
 * cannot be interrupted. The old answer is for nobody, and the new run does
 * not wait for it.
 */
static void
test_stop_drops_the_answer(void)
{
    Probe          probe;
    GObject       *owner = probe_new(&probe, NULL, probe_begin, 1, 500);
    PodSourceWork *second;

    pod_source_work_kick(probe.work);
    pod_source_work_kick(probe.work);
    turn(NULL, 50);
    pod_source_work_stop(probe.work);
    pod_source_work_kick(probe.work);
    g_assert_cmpuint(probe.begins, ==, 1);

    probe.sleep_ms = 10;
    second = pod_source_work_new(NULL, owner, probe_begin);
    pod_source_work_kick(second);
    turn_until(NULL, &probe.answers, 1);
    g_assert_cmpint(g_atomic_int_get(&calls_out), ==, 1);

    calls_wait(2);
    turn(NULL, 50);
    g_assert_cmpstr(probe.trace->str, ==, "BB[answer 1]");
    g_assert_cmpint(g_atomic_int_get(&data_freed), ==, 2);
    g_assert_cmpint(g_atomic_int_get(&results_freed), ==, 2);

    pod_source_work_stop(second);
    pod_source_work_unref(second);
    probe_clear(&probe, owner);
}

static void
begin_until_cancelled(PodSourceWork *work, gpointer owner)
{
    Probe *probe = probe_of(owner);

    probe->begins++;
    pod_source_work_call(work, work_until_cancelled, NULL, NULL,
                         probe_called, result_free);
}

static void
test_stop_cancels(void)
{
    Probe    probe;
    GObject *owner = probe_new(&probe, NULL, begin_until_cancelled, 1, 0);
    gint64   end;

    pod_source_work_kick(probe.work);
    end = g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND;
    while (g_atomic_int_get(&calls_out) == 0 && g_get_monotonic_time() < end)
        g_usleep(1000);
    g_assert_cmpint(g_atomic_int_get(&calls_out), ==, 1);

    pod_source_work_stop(probe.work);
    calls_wait(1);
    turn(NULL, 50);
    g_assert_cmpuint(probe.answers, ==, 0);
    probe_clear(&probe, owner);
}

/* The callback goes on after its stop and asks for the next step: no. */
static void
test_stop_in_callback(void)
{
    Probe    probe;
    GObject *owner = probe_new(&probe, NULL, probe_begin, 3, 10);

    probe.stop_in_answer = TRUE;
    pod_source_work_kick(probe.work);
    pod_source_work_kick(probe.work);
    turn_until(NULL, &probe.answers, 1);
    turn(NULL, 100);
    g_assert_cmpstr(probe.trace->str, ==, "B[answer 1]");
    g_assert_cmpint(g_atomic_int_get(&calls_made), ==, 1);
    /* What the second step was to get has been freed all the same. */
    g_assert_cmpint(g_atomic_int_get(&data_freed), ==, 2);
    probe_clear(&probe, owner);
}

/*
 * The run holds its owner weakly, so its last reference can go while one is
 * out; and an answer on its way then finds nobody.
 */
static void
test_owner_gone(void)
{
    Probe    probe;
    GObject *owner = probe_new(&probe, NULL, probe_begin, 1, 100);
    gpointer gone = owner;

    g_object_add_weak_pointer(owner, &gone);
    pod_source_work_kick(probe.work);
    pod_source_work_kick(probe.work);
    g_object_unref(owner);
    g_assert_null(gone);
    calls_wait(1);
    turn(NULL, 50);
    g_assert_cmpstr(probe.trace->str, ==, "B");
    g_assert_cmpint(g_atomic_int_get(&results_freed), ==, 1);
    probe_clear(&probe, NULL);
}

/* --- programs --- */

static void
probe_ran(PodSourceWork *work, const gchar *stdout_text, gint exit_status,
          const GError *error, gpointer owner)
{
    Probe *probe = probe_of(owner);

    (void)work;
    g_assert_true(g_main_context_is_owner(probe->context));
    probe->answers++;
    g_string_append_printf(probe->trace, "[%s %d %s]",
                           stdout_text != NULL ? stdout_text : "-",
                           exit_status,
                           error != NULL ? g_quark_to_string(error->domain)
                                         : "-");
}

static void
begin_program(PodSourceWork *work, gpointer owner)
{
    static const gchar *const argvs[][4] = {
        { "sh", "-c", "sleep 0.3; printf out", NULL },
        { "sh", "-c", "printf part; exit 3", NULL },
        { "sh", "-c", "sleep 60", NULL },
        { "/nonexistent/program", NULL, NULL, NULL }
    };
    Probe *probe = probe_of(owner);

    pod_source_work_program(work, argvs[probe->begins++ % 4], 800, 0,
                            probe_ran);
}

/* Its output, its status, its deadline, and that it is not there. */
static void
test_program(void)
{
    g_autoptr(GMainContext) context = g_main_context_new();
    g_autoptr(GSource)      timer = g_timeout_source_new(20);
    Probe                   probe;
    GObject                *owner;
    guint                   ticks = 0;
    guint                   i;

    owner = probe_new(&probe, context, begin_program, 0, 0);
    g_source_set_callback(timer, tick, &ticks, NULL);
    g_source_attach(timer, context);
    for (i = 1; i <= 4; i++)
    {
        pod_source_work_kick(probe.work);
        turn_until(context, &probe.answers, i);
    }
    g_assert_cmpuint(ticks, >=, 25);
    g_assert_cmpstr(probe.trace->str, ==,
                    "[out 0 -][part 3 -][- -1 pod-error-quark]"
                    "[- -1 g-exec-error-quark]");
    g_source_destroy(timer);
    probe_clear(&probe, owner);
}

static void
begin_long_answer(PodSourceWork *work, gpointer owner)
{
    /* The same program each time. How much it writes is in its environment. */
    static const gchar *const argv[] = {
        "sh", "-c", "head -c \"$POD_TEST_LENGTH\" /dev/zero | tr '\\0' x", NULL
    };
    Probe *probe = probe_of(owner);

    probe->begins++;
    pod_source_work_program(work, argv, 5000, probe->steps, probe_ran);
}

/*
 * Too long four times, all right once, too long again: an error for each and
 * two warnings. 0 is a limit too.
 */
static void
test_program_limit(void)
{
    static const gchar *const lengths[] = {
        "1001", "5000", "1000000", "1001", "3", "1001"
    };
    static const gboolean logged[] = { TRUE, FALSE, FALSE, FALSE, FALSE, TRUE };
    g_autoptr(GMainContext) context = g_main_context_new();
    Probe                   probe;
    GObject                *owner;
    guint                   i;

    owner = probe_new(&probe, context, begin_long_answer, 1000, 0);
    for (i = 0; i < G_N_ELEMENTS(lengths); i++)
    {
        g_setenv("POD_TEST_LENGTH", lengths[i], TRUE);
        if (logged[i])
            g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                                  "GObject: 'sh -c head*more than 1000 bytes*");
        pod_source_work_kick(probe.work);
        turn_until(context, &probe.answers, i + 1);
        if (logged[i])
            g_test_assert_expected_messages();
    }
    g_assert_cmpstr(probe.trace->str, ==,
                    "[- -1 pod-error-quark][- -1 pod-error-quark]"
                    "[- -1 pod-error-quark][- -1 pod-error-quark]"
                    "[xxx 0 -][- -1 pod-error-quark]");
    probe_clear(&probe, owner);

    owner = probe_new(&probe, context, begin_long_answer, 0, 0);
    g_setenv("POD_TEST_LENGTH", G_STRINGIFY(262145), TRUE);
    G_STATIC_ASSERT(POD_SOURCE_WORK_MAX_OUTPUT == 262144);
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*more than 262144 bytes*");
    pod_source_work_kick(probe.work);
    turn_until(context, &probe.answers, 1);
    g_test_assert_expected_messages();
    g_unsetenv("POD_TEST_LENGTH");
    probe_clear(&probe, owner);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/source-work/call", test_call);
    g_test_add_func("/source-work/steps", test_steps);
    g_test_add_func("/source-work/one-at-a-time", test_one_at_a_time);
    g_test_add_func("/source-work/no-step", test_no_step);
    g_test_add_func("/source-work/errors", test_errors);
    g_test_add_func("/source-work/stop-drops-the-answer",
                    test_stop_drops_the_answer);
    g_test_add_func("/source-work/stop-cancels", test_stop_cancels);
    g_test_add_func("/source-work/stop-in-callback", test_stop_in_callback);
    g_test_add_func("/source-work/owner-gone", test_owner_gone);
    g_test_add_func("/source-work/program", test_program);
    g_test_add_func("/source-work/program-limit", test_program_limit);
    return g_test_run();
}
