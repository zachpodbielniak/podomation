/*
 * test-clipboard-module.c - Unit tests for PodClipboardModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * set/clear/clear_after mutate the real clipboard, so only get (read-only) and
 * the missing-arg/unknown paths are exercised; the change-detection state
 * machine is tested directly.
 */

#include <podomation.h>
#include <string.h>

#include "pod-test-context.h"

#include "../modules/clipboard/pod-clipboard-source.c"
#include "../modules/clipboard/pod-clipboard-handler.c"
#include "../modules/clipboard/pod-clipboard-module.c"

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

static void test_clip_type(void)
{
    g_assert_cmpstr(g_type_name(pod_clipboard_module_get_type()), ==, "PodClipboardModule");
    g_assert_true(pod_module_register() == POD_TYPE_CLIPBOARD_MODULE);
    g_assert_true(g_type_parent(POD_TYPE_CLIPBOARD_MODULE) == POD_TYPE_MODULE);
}

static void test_clip_interfaces(void)
{
    PodClipboardModule *m = g_object_new(POD_TYPE_CLIPBOARD_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "clipboard");
    g_object_unref(m);
}

static void test_clip_events_handlers(void)
{
    PodClipboardModule *m = g_object_new(POD_TYPE_CLIPBOARD_MODULE, NULL);
    const gchar *const *e = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    const gchar *const *h = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    guint n = 0;
    g_assert_cmpuint(strv_count(e), ==, 1);
    g_assert_cmpstr(e[0], ==, "on_copy");
    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)), ==,
                    POD_EVENT_KIND_CLIPBOARD);
    g_assert_nonnull(pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m), "on_copy", &n));
    g_assert_cmpuint(n, ==, 2);
    g_assert_cmpuint(strv_count(h), ==, 4);
    g_assert_true(strv_has(h, "set"));
    g_assert_true(strv_has(h, "clear_after"));
    g_assert_true(strv_has(h, "get"));
    g_object_unref(m);
}

static void test_clip_constructor(void)
{
    PodClipboardModule *t = g_object_new(POD_TYPE_CLIPBOARD_MODULE, NULL);
    const PodConstructorParamInfo *p;
    guint n = 0;
    GPtrArray *args;
    PodModule *inst;
    guint poll = 0;

    p = pod_module_get_constructor_params(POD_MODULE(t), &n);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(p[0].name, ==, "poll_interval_s");

    inst = pod_module_create_instance(POD_MODULE(t), "new", NULL);
    g_object_get(inst, "poll-interval", &poll, NULL);
    g_assert_cmpuint(poll, ==, CLIP_DEFAULT_POLL_S);
    g_object_unref(inst);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("5"));
    inst = pod_module_create_instance(POD_MODULE(t), "new", args);
    g_object_get(inst, "poll-interval", &poll, NULL);
    g_assert_cmpuint(poll, ==, 5);
    g_object_unref(inst);
    g_ptr_array_unref(args);
    g_object_unref(t);
}

static void test_clip_help(void)
{
    PodClipboardModule *m = g_object_new(POD_TYPE_CLIPBOARD_MODULE, NULL);
    const gchar *h = pod_module_get_help(POD_MODULE(m));
    g_assert_true(strstr(h, "EVENTS") != NULL);
    g_assert_true(strstr(h, "on_copy") != NULL);
    g_assert_true(strstr(pod_module_get_config_example(POD_MODULE(m)), "clipboard:") != NULL);
    g_object_unref(m);
}

static void test_clip_apply(void)
{
    PodClipboardModule *m = g_object_new(POD_TYPE_CLIPBOARD_MODULE, NULL);
    EventLog log;
    gulong id;
    log.names = g_ptr_array_new_with_free_func(g_free);
    id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), &log);

    clip_apply(m, "hello", FALSE);          /* baseline */
    g_assert_cmpuint(log.names->len, ==, 0);

    clip_apply(m, "world", TRUE);           /* changed */
    g_assert_cmpuint(log_count(&log, "on_copy"), ==, 1);

    log_clear(&log);
    clip_apply(m, "world", TRUE);           /* no change */
    g_assert_cmpuint(log.names->len, ==, 0);

    clip_apply(m, "", TRUE);                /* changed to empty => no emit */
    g_assert_cmpuint(log.names->len, ==, 0);

    clip_apply(m, "again", TRUE);           /* changed back */
    g_assert_cmpuint(log_count(&log, "on_copy"), ==, 1);

    g_signal_handler_disconnect(m, id);
    g_ptr_array_unref(log.names);
    g_object_unref(m);
}

static void test_clip_get(void)
{
    PodClipboardModule *m = g_object_new(POD_TYPE_CLIPBOARD_MODULE, NULL);
    GVariant *res = NULL;
    const gchar *text = NULL;
    gboolean ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                  "get", NULL, NULL, &res);
    g_assert_true(ok);
    g_assert_true(g_variant_lookup(res, "text", "&s", &text));
    g_variant_unref(res);
    g_object_unref(m);
}

static void test_clip_set_missing_arg(void)
{
    PodClipboardModule *m = g_object_new(POD_TYPE_CLIPBOARD_MODULE, NULL);
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*requires text*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "set", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

static void test_clip_clear_after_missing_arg(void)
{
    PodClipboardModule *m = g_object_new(POD_TYPE_CLIPBOARD_MODULE, NULL);
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*requires seconds*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "clear_after", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

static void test_clip_unknown_handler(void)
{
    PodClipboardModule *m = g_object_new(POD_TYPE_CLIPBOARD_MODULE, NULL);
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*unsupported*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "nope", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* clear_after lands on the context the source was started with        */
/*                                                                     */
/* A handler is given no context, so this one reads the field start()  */
/* stores. It used to call g_timeout_add_seconds() -- which attaches   */
/* to the *global default* context however the thread-default is set.  */
/* Under an embedded engine that is a loop nobody runs, so a clipboard */
/* promised to be wiped in N seconds was never wiped: a secret left in */
/* place by the feature whose whole job is to take it off. And the     */
/* g_source_remove() that guarded a second clear_after searched the    */
/* same default context, so replacing a pending one neither cancelled  */
/* the old timer nor said so.                                          */
/*                                                                     */
/* self->context is set by hand rather than by calling start(): start  */
/* also kicks off the wl-paste poll, and this suite deliberately runs  */
/* nothing that touches the real clipboard. Nothing here lets the      */
/* timer fire, for the same reason -- the callback runs `wl-copy       */
/* --clear`. Which context holds it is asked of the source, and        */
/* whether the old one was really cancelled is asked of a reference    */
/* taken beforehand, because a handle dropped without a destroy leaves */
/* a live timer and a struct that reads NULL.                          */
/* ------------------------------------------------------------------ */

static void
test_clip_clear_after_honours_its_context(void)
{
    PodClipboardModule *m = g_object_new(POD_TYPE_CLIPBOARD_MODULE, NULL);
    GMainContext       *context;
    GVariant           *params;
    GSource            *first;

    context = g_main_context_new();
    m->context = context;

    params = g_variant_ref_sink(g_variant_new("(s)", "3600"));
    g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                                 "clear_after", NULL,
                                                 params, NULL));

    pod_test_assert_source_on(m->clear_source, context);

    /* A second clear_after must cancel the first, not merely forget it. */
    first = g_source_ref(m->clear_source);
    g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                                 "clear_after", NULL,
                                                 params, NULL));
    pod_test_assert_source_destroyed(first);
    g_source_unref(first);
    pod_test_assert_source_on(m->clear_source, context);

    /* And so must dispose. */
    first = g_source_ref(m->clear_source);
    g_object_run_dispose(G_OBJECT(m));
    g_assert_null(m->clear_source);
    pod_test_assert_source_destroyed(first);
    g_source_unref(first);

    g_variant_unref(params);
    g_main_context_unref(context);
    g_object_unref(m);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/clipboard/type", test_clip_type);
    g_test_add_func("/clipboard/interfaces", test_clip_interfaces);
    g_test_add_func("/clipboard/events-handlers", test_clip_events_handlers);
    g_test_add_func("/clipboard/constructor", test_clip_constructor);
    g_test_add_func("/clipboard/help", test_clip_help);
    g_test_add_func("/clipboard/apply", test_clip_apply);
    g_test_add_func("/clipboard/get", test_clip_get);
    g_test_add_func("/clipboard/set-missing-arg", test_clip_set_missing_arg);
    g_test_add_func("/clipboard/clear-after-missing-arg", test_clip_clear_after_missing_arg);
    g_test_add_func("/clipboard/unknown-handler", test_clip_unknown_handler);
    g_test_add_func("/clipboard/clear-after-honours-its-context",
                    test_clip_clear_after_honours_its_context);
    return g_test_run();
}
