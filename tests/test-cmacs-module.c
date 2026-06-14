/*
 * test-cmacs-module.c - Unit tests for PodCmacsModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

/*
 * Include the module sources directly so the test compiles as a single
 * translation unit and gains access to the module's static helpers
 * (cmacs_build_input, cmacs_str_to_bool, ...) and the descriptor tables for
 * white-box testing without a live session bus.
 */
#include "../modules/cmacs/pod-cmacs-source.c"
#include "../modules/cmacs/pod-cmacs-handler.c"
#include "../modules/cmacs/pod-cmacs-module.c"

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

static guint
strv_count(const gchar *const *arr)
{
    guint i = 0;
    if (arr == NULL)
        return 0;
    while (arr[i] != NULL)
        i++;
    return i;
}

static gboolean
strv_contains(const gchar *const *arr, const gchar *needle)
{
    guint i;
    if (arr == NULL)
        return FALSE;
    for (i = 0; arr[i] != NULL; i++)
        if (g_strcmp0(arr[i], needle) == 0)
            return TRUE;
    return FALSE;
}

static guint
event_table_len(void)
{
    guint n = 0;
    while (cmacs_event_table[n].event_name != NULL)
        n++;
    return n;
}

static guint
handler_table_len(void)
{
    guint n = 0;
    while (cmacs_handler_table[n].handler != NULL)
        n++;
    return n;
}

/* Records every event name emitted via the "event-fired" signal. */
typedef struct
{
    GPtrArray *names;
} EventLog;

static void
on_event_log(PodEventSource *source,
             const gchar    *event_name,
             GVariant       *event_data,
             gpointer        user_data)
{
    EventLog *log = user_data;
    (void)source;
    (void)event_data;
    g_ptr_array_add(log->names, g_strdup(event_name));
}

static guint
log_count(EventLog *log, const gchar *name)
{
    guint i;
    guint n = 0;
    for (i = 0; i < log->names->len; i++)
        if (g_strcmp0(g_ptr_array_index(log->names, i), name) == 0)
            n++;
    return n;
}

static PodCmacsModule *
cmacs_new_with_log(EventLog *log, gulong *handler_id)
{
    PodCmacsModule *m = g_object_new(POD_TYPE_CMACS_MODULE, NULL);
    log->names  = g_ptr_array_new_with_free_func(g_free);
    *handler_id = g_signal_connect(m, "event-fired",
                                   G_CALLBACK(on_event_log), log);
    return m;
}

static void
cmacs_free_with_log(PodCmacsModule *m, EventLog *log, gulong handler_id)
{
    g_signal_handler_disconnect(m, handler_id);
    g_ptr_array_unref(log->names);
    g_object_unref(m);
}

/* Captures the payload of the first matching event. */
typedef struct
{
    const gchar *want;
    GVariant    *data;
} EventCapture;

static void
on_event_capture(PodEventSource *source,
                 const gchar    *event_name,
                 GVariant       *event_data,
                 gpointer        user_data)
{
    EventCapture *c = user_data;
    (void)source;
    if (c->data == NULL && event_data != NULL &&
        g_strcmp0(event_name, c->want) == 0)
        c->data = g_variant_ref(event_data);
}

static gchar *
sv_str(GVariant *d, const gchar *key)
{
    GVariant *v = g_variant_lookup_value(d, key, NULL);
    gchar    *s = NULL;
    if (v != NULL)
    {
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
            s = g_variant_dup_string(v, NULL);
        g_variant_unref(v);
    }
    return s;
}

static gint
sv_int(GVariant *d, const gchar *key)
{
    GVariant *v = g_variant_lookup_value(d, key, G_VARIANT_TYPE_INT32);
    gint      r = -999;
    if (v != NULL)
    {
        r = g_variant_get_int32(v);
        g_variant_unref(v);
    }
    return r;
}

/* ------------------------------------------------------------------ */
/* Type / identity                                                    */
/* ------------------------------------------------------------------ */

static void
test_cmacs_type_registration(void)
{
    PodCmacsModule *m = g_object_new(POD_TYPE_CMACS_MODULE, NULL);

    g_assert_true(POD_IS_CMACS_MODULE(m));
    g_assert_true(POD_IS_MODULE(m));
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "cmacs");

    g_object_unref(m);
}

static void
test_cmacs_register_symbol(void)
{
    g_assert_true(pod_module_register() == POD_TYPE_CMACS_MODULE);
}

static void
test_cmacs_event_kind(void)
{
    PodCmacsModule *m = g_object_new(POD_TYPE_CMACS_MODULE, NULL);

    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)),
                    ==, POD_EVENT_KIND_CMACS);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Supported events / handlers                                        */
/* ------------------------------------------------------------------ */

static void
test_cmacs_supported_events(void)
{
    PodCmacsModule     *m = g_object_new(POD_TYPE_CMACS_MODULE, NULL);
    const gchar *const *ev;

    ev = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    g_assert_nonnull(ev);
    /* Every table row is advertised. */
    g_assert_cmpuint(strv_count(ev), ==, event_table_len());
    g_assert_true(strv_contains(ev, "on_file_opened"));
    g_assert_true(strv_contains(ev, "on_buffer_switched"));
    g_assert_true(strv_contains(ev, "on_text_changed"));
    g_assert_true(strv_contains(ev, "on_event"));

    g_object_unref(m);
}

static void
test_cmacs_supported_handlers(void)
{
    PodCmacsModule     *m = g_object_new(POD_TYPE_CMACS_MODULE, NULL);
    const gchar *const *hs;

    hs = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    g_assert_nonnull(hs);
    g_assert_cmpuint(strv_count(hs), ==, handler_table_len());
    g_assert_true(strv_contains(hs, "eval"));
    g_assert_true(strv_contains(hs, "insert"));
    g_assert_true(strv_contains(hs, "edit_exact"));
    g_assert_true(strv_contains(hs, "message"));
    g_assert_true(strv_contains(hs, "call"));

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Per-name introspection (LSP contract: lookup by name + NULL/0)     */
/* ------------------------------------------------------------------ */

static void
test_cmacs_event_data_fields(void)
{
    PodCmacsModule              *m = g_object_new(POD_TYPE_CMACS_MODULE, NULL);
    const PodEventDataFieldInfo *f;
    guint                        n = 99;

    /* Two named fields for a two-arg signal. */
    f = pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                                               "on_buffer_switched", &n);
    g_assert_nonnull(f);
    g_assert_cmpuint(n, ==, 2);
    g_assert_cmpstr(f[0].name, ==, "name");
    g_assert_cmpstr(f[1].name, ==, "previous");

    /* on_text_changed carries name + 3 integers. */
    n = 99;
    f = pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                                               "on_text_changed", &n);
    g_assert_nonnull(f);
    g_assert_cmpuint(n, ==, 4);

    /* NULL+0 invariant for an argument-less event. */
    n = 99;
    f = pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                                               "on_editor_startup", &n);
    g_assert_null(f);
    g_assert_cmpuint(n, ==, 0);

    /* NULL+0 for an unknown event. */
    n = 99;
    f = pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                                               "on_not_a_real_event", &n);
    g_assert_null(f);
    g_assert_cmpuint(n, ==, 0);

    g_object_unref(m);
}

static void
test_cmacs_handler_params(void)
{
    PodCmacsModule            *m = g_object_new(POD_TYPE_CMACS_MODULE, NULL);
    const PodHandlerParamInfo *p;
    guint                      n = 99;

    /* edit_exact(buffer, old, new, all) with the right required flags. */
    p = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                             "edit_exact", &n);
    g_assert_nonnull(p);
    g_assert_cmpuint(n, ==, 4);
    g_assert_cmpstr(p[0].name, ==, "buffer");
    g_assert_false(p[0].required);
    g_assert_cmpstr(p[1].name, ==, "old");
    g_assert_true(p[1].required);
    g_assert_cmpstr(p[3].name, ==, "all");

    /* insert is (text, buffer): text first, required. */
    n = 99;
    p = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                             "insert", &n);
    g_assert_nonnull(p);
    g_assert_cmpuint(n, ==, 2);
    g_assert_cmpstr(p[0].name, ==, "text");
    g_assert_true(p[0].required);
    g_assert_cmpstr(p[1].name, ==, "buffer");
    g_assert_false(p[1].required);

    /* NULL+0 for a no-param handler. */
    n = 99;
    p = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                             "paste", &n);
    g_assert_null(p);
    g_assert_cmpuint(n, ==, 0);

    g_object_unref(m);
}

static void
test_cmacs_handler_return_fields(void)
{
    PodCmacsModule             *m = g_object_new(POD_TYPE_CMACS_MODULE, NULL);
    const PodHandlerReturnInfo *r;
    guint                       n = 99;

    r = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m),
                                                    "insert", &n);
    g_assert_nonnull(r);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(r[0].name, ==, "result");

    /* Boolean-returning method names its field "ok". */
    n = 99;
    r = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m),
                                                    "send_keys", &n);
    g_assert_nonnull(r);
    g_assert_cmpstr(r[0].name, ==, "ok");

    /* NULL+0 for a void method. */
    n = 99;
    r = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m),
                                                    "find_file", &n);
    g_assert_null(r);
    g_assert_cmpuint(n, ==, 0);

    g_object_unref(m);
}

/* The descriptor count must equal the scalar arg count of each method's
 * in_sig (so DSL params map 1:1 to the call). The two special-cased,
 * non-scalar handlers are exempt. */
static void
test_cmacs_param_count_matches_signature(void)
{
    guint i;

    for (i = 0; cmacs_handler_table[i].handler != NULL; i++)
    {
        const CmacsHandlerDesc *h = &cmacs_handler_table[i];
        const gchar            *p;
        guint                   scalars = 0;

        if (g_strcmp0(h->handler, "call") == 0 ||
            g_strcmp0(h->handler, "gi_call") == 0 ||
            g_strcmp0(h->handler, "insert_org") == 0)
            continue;

        for (p = h->in_sig; *p != '\0'; p++)
            if (*p != '(' && *p != ')')
                scalars++;

        if (scalars != h->n_params)
            g_error("handler '%s': in_sig %s has %u scalars but %u params",
                    h->handler, h->in_sig, scalars, h->n_params);
    }
}

/* ------------------------------------------------------------------ */
/* Help / hint consistency                                            */
/* ------------------------------------------------------------------ */

static void
test_cmacs_help_sections(void)
{
    PodCmacsModule *m    = g_object_new(POD_TYPE_CMACS_MODULE, NULL);
    const gchar    *help = pod_module_get_help(POD_MODULE(m));

    g_assert_nonnull(help);
    g_assert_nonnull(strstr(help, "CONFIG"));
    g_assert_nonnull(strstr(help, "CONSTRUCTOR"));
    g_assert_nonnull(strstr(help, "EVENTS (source)"));
    g_assert_nonnull(strstr(help, "HANDLERS"));
    g_assert_nonnull(strstr(help, "EXAMPLES"));
    g_assert_nonnull(strstr(help, "NOTES"));

    /* Help lists events, their fields, and handlers (shared source of
     * truth with the vfuncs / fallback parser). */
    g_assert_nonnull(strstr(help, "on_buffer_switched"));
    g_assert_nonnull(strstr(help, "previous"));
    g_assert_nonnull(strstr(help, "edit_exact"));

    g_assert_nonnull(pod_module_get_config_example(POD_MODULE(m)));

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Constructor                                                        */
/* ------------------------------------------------------------------ */

static void
test_cmacs_constructor_params(void)
{
    PodCmacsModule                *m = g_object_new(POD_TYPE_CMACS_MODULE, NULL);
    const PodConstructorParamInfo *cp;
    guint                          n = 99;

    cp = pod_module_get_constructor_params(POD_MODULE(m), &n);
    g_assert_nonnull(cp);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(cp[0].name, ==, "bus_name");
    g_assert_false(cp[0].required);

    g_object_unref(m);
}

static void
test_cmacs_create_instance(void)
{
    PodCmacsModule *tmpl = g_object_new(POD_TYPE_CMACS_MODULE, NULL);
    PodModule      *def;
    PodModule      *with_arg;
    PodModule      *blank;
    GPtrArray      *args;
    gchar          *bus = NULL;

    /* Default -> the primary instance. */
    def = pod_module_create_instance(POD_MODULE(tmpl), "new", NULL);
    g_assert_nonnull(def);
    g_object_get(def, "bus-name", &bus, NULL);
    g_assert_cmpstr(bus, ==, "org.cmacs.Editor");
    g_clear_pointer(&bus, g_free);

    /* Explicit override. */
    args = g_ptr_array_new();
    g_ptr_array_add(args, (gpointer)"org.cmacs.Editor.Pid12345");
    with_arg = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_assert_nonnull(with_arg);
    g_object_get(with_arg, "bus-name", &bus, NULL);
    g_assert_cmpstr(bus, ==, "org.cmacs.Editor.Pid12345");
    g_clear_pointer(&bus, g_free);

    /* A blank arg falls back to the default rather than an empty name. */
    g_ptr_array_set_size(args, 0);
    g_ptr_array_add(args, (gpointer)"");
    blank = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_assert_nonnull(blank);
    g_object_get(blank, "bus-name", &bus, NULL);
    g_assert_cmpstr(bus, ==, "org.cmacs.Editor");
    g_clear_pointer(&bus, g_free);

    g_ptr_array_free(args, TRUE);
    g_object_unref(blank);
    g_object_unref(with_arg);
    g_object_unref(def);
    g_object_unref(tmpl);
}

/* ------------------------------------------------------------------ */
/* Input-tuple builder (white-box)                                    */
/* ------------------------------------------------------------------ */

static void
test_cmacs_build_input_scalars(void)
{
    const CmacsHandlerDesc *desc = pod_cmacs_handler_lookup("edit_exact");
    GVariant               *params;
    GVariant               *input;
    GVariant               *child;

    g_assert_nonnull(desc);

    /* edit_exact is (s s s b): buffer, old, new, all. */
    params = g_variant_ref_sink(
        g_variant_new("(ssss)", "mybuf", "TODO", "DONE", "true"));
    input  = g_variant_ref_sink(cmacs_build_input(desc, params));

    g_assert_cmpstr(g_variant_get_type_string(input), ==, "(sssb)");

    child = g_variant_get_child_value(input, 0);
    g_assert_cmpstr(g_variant_get_string(child, NULL), ==, "mybuf");
    g_variant_unref(child);

    child = g_variant_get_child_value(input, 3);
    g_assert_true(g_variant_get_boolean(child));
    g_variant_unref(child);

    g_variant_unref(input);
    g_variant_unref(params);
}

static void
test_cmacs_build_input_ints(void)
{
    const CmacsHandlerDesc *desc = pod_cmacs_handler_lookup("delete");
    GVariant               *params;
    GVariant               *input;
    GVariant               *child;

    g_assert_nonnull(desc);

    /* delete is (x x s): start, end, buffer. */
    params = g_variant_ref_sink(g_variant_new("(sss)", "10", "20", ""));
    input  = g_variant_ref_sink(cmacs_build_input(desc, params));

    g_assert_cmpstr(g_variant_get_type_string(input), ==, "(xxs)");

    child = g_variant_get_child_value(input, 0);
    g_assert_cmpint(g_variant_get_int64(child), ==, 10);
    g_variant_unref(child);
    child = g_variant_get_child_value(input, 1);
    g_assert_cmpint(g_variant_get_int64(child), ==, 20);
    g_variant_unref(child);

    g_variant_unref(input);
    g_variant_unref(params);
}

static void
test_cmacs_str_to_bool(void)
{
    g_assert_true(cmacs_str_to_bool("true"));
    g_assert_true(cmacs_str_to_bool("TRUE"));
    g_assert_true(cmacs_str_to_bool("1"));
    g_assert_true(cmacs_str_to_bool("yes"));
    g_assert_false(cmacs_str_to_bool("false"));
    g_assert_false(cmacs_str_to_bool("0"));
    g_assert_false(cmacs_str_to_bool(NULL));
}

/* ------------------------------------------------------------------ */
/* Handler dispatch: unknown action warns and returns FALSE           */
/* ------------------------------------------------------------------ */

static void
test_cmacs_unknown_handler(void)
{
    PodCmacsModule *m = g_object_new(POD_TYPE_CMACS_MODULE, NULL);
    gboolean        ok;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*unsupported handler*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "no_such_action", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Source dispatch (no live bus): signal -> event mapping             */
/* ------------------------------------------------------------------ */

static void
test_cmacs_dispatch_typed(void)
{
    EventLog        log;
    gulong          id;
    PodCmacsModule *m = cmacs_new_with_log(&log, &id);
    EventCapture    cap = { "on_buffer_switched", NULL };
    gulong          cid;
    GVariant       *params;
    gchar          *name;
    gchar          *prev;

    cid = g_signal_connect(m, "event-fired",
                           G_CALLBACK(on_event_capture), &cap);

    params = g_variant_ref_sink(g_variant_new("(ss)", "newbuf", "oldbuf"));
    pod_cmacs_dispatch_signal(m, "org.cmacs.Editor1.Events",
                              "BufferSwitched", params);
    g_variant_unref(params);

    g_assert_cmpuint(log_count(&log, "on_buffer_switched"), ==, 1);
    g_assert_nonnull(cap.data);

    name = sv_str(cap.data, "name");
    prev = sv_str(cap.data, "previous");
    g_assert_cmpstr(name, ==, "newbuf");
    g_assert_cmpstr(prev, ==, "oldbuf");
    g_free(name);
    g_free(prev);

    g_clear_pointer(&cap.data, g_variant_unref);
    g_signal_handler_disconnect(m, cid);
    cmacs_free_with_log(m, &log, id);
}

static void
test_cmacs_dispatch_int_fields(void)
{
    EventLog        log;
    gulong          id;
    PodCmacsModule *m = cmacs_new_with_log(&log, &id);
    EventCapture    cap = { "on_text_changed", NULL };
    gulong          cid;
    GVariant       *params;

    cid = g_signal_connect(m, "event-fired",
                           G_CALLBACK(on_event_capture), &cap);

    /* TextChanged is (s x x x): name, beg, end, length. */
    params = g_variant_ref_sink(
        g_variant_new("(sxxx)", "buf",
                      (gint64)5, (gint64)9, (gint64)4));
    pod_cmacs_dispatch_signal(m, "org.cmacs.Editor1.Events",
                              "TextChanged", params);
    g_variant_unref(params);

    g_assert_cmpuint(log_count(&log, "on_text_changed"), ==, 1);
    g_assert_nonnull(cap.data);
    g_assert_cmpint(sv_int(cap.data, "beg"), ==, 5);
    g_assert_cmpint(sv_int(cap.data, "end"), ==, 9);
    g_assert_cmpint(sv_int(cap.data, "length"), ==, 4);

    g_clear_pointer(&cap.data, g_variant_unref);
    g_signal_handler_disconnect(m, cid);
    cmacs_free_with_log(m, &log, id);
}

static void
test_cmacs_dispatch_firehose(void)
{
    EventLog        log;
    gulong          id;
    PodCmacsModule *m = cmacs_new_with_log(&log, &id);
    EventCapture    cap = { "on_event", NULL };
    gulong          cid;
    GVariantBuilder db;
    GVariant       *data;
    GVariant       *params;
    gchar          *cat;
    gchar          *etype;
    gint            lines;

    cid = g_signal_connect(m, "event-fired",
                           G_CALLBACK(on_event_capture), &cap);

    g_variant_builder_init(&db, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&db, "{sv}", "lines", g_variant_new_int32(5));
    data = g_variant_builder_end(&db);

    params = g_variant_ref_sink(
        g_variant_new("(sss@a{sv}t)", "file", "opened", "/tmp/x",
                      data, (guint64)123456));
    pod_cmacs_dispatch_signal(m, "org.cmacs.Editor1.Events", "Event", params);
    g_variant_unref(params);

    g_assert_cmpuint(log_count(&log, "on_event"), ==, 1);
    g_assert_nonnull(cap.data);

    cat   = sv_str(cap.data, "category");
    etype = sv_str(cap.data, "event_type");
    lines = sv_int(cap.data, "lines");   /* flattened from the data dict */
    g_assert_cmpstr(cat, ==, "file");
    g_assert_cmpstr(etype, ==, "file/opened");
    g_assert_cmpint(lines, ==, 5);
    g_free(cat);
    g_free(etype);

    g_clear_pointer(&cap.data, g_variant_unref);
    g_signal_handler_disconnect(m, cid);
    cmacs_free_with_log(m, &log, id);
}

static void
test_cmacs_dispatch_unknown_member(void)
{
    EventLog        log;
    gulong          id;
    PodCmacsModule *m = cmacs_new_with_log(&log, &id);
    GVariant       *params;

    /* A signal with no descriptor surfaces as on_<member_snake>. */
    params = g_variant_ref_sink(g_variant_new("(ss)", "b", "loading"));
    pod_cmacs_dispatch_signal(m, "org.cmacs.Editor1.Gsurf",
                              "LoadChanged", params);
    g_variant_unref(params);

    g_assert_cmpuint(log_count(&log, "on_load_changed"), ==, 1);

    cmacs_free_with_log(m, &log, id);
}

/* ------------------------------------------------------------------ */
/* main                                                               */
/* ------------------------------------------------------------------ */

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/cmacs/type-registration", test_cmacs_type_registration);
    g_test_add_func("/cmacs/register-symbol", test_cmacs_register_symbol);
    g_test_add_func("/cmacs/event-kind", test_cmacs_event_kind);
    g_test_add_func("/cmacs/supported-events", test_cmacs_supported_events);
    g_test_add_func("/cmacs/supported-handlers", test_cmacs_supported_handlers);
    g_test_add_func("/cmacs/event-data-fields", test_cmacs_event_data_fields);
    g_test_add_func("/cmacs/handler-params", test_cmacs_handler_params);
    g_test_add_func("/cmacs/handler-return-fields", test_cmacs_handler_return_fields);
    g_test_add_func("/cmacs/param-count-matches-signature",
                    test_cmacs_param_count_matches_signature);
    g_test_add_func("/cmacs/help-sections", test_cmacs_help_sections);
    g_test_add_func("/cmacs/constructor-params", test_cmacs_constructor_params);
    g_test_add_func("/cmacs/create-instance", test_cmacs_create_instance);
    g_test_add_func("/cmacs/build-input-scalars", test_cmacs_build_input_scalars);
    g_test_add_func("/cmacs/build-input-ints", test_cmacs_build_input_ints);
    g_test_add_func("/cmacs/str-to-bool", test_cmacs_str_to_bool);
    g_test_add_func("/cmacs/unknown-handler", test_cmacs_unknown_handler);
    g_test_add_func("/cmacs/dispatch-typed", test_cmacs_dispatch_typed);
    g_test_add_func("/cmacs/dispatch-int-fields", test_cmacs_dispatch_int_fields);
    g_test_add_func("/cmacs/dispatch-firehose", test_cmacs_dispatch_firehose);
    g_test_add_func("/cmacs/dispatch-unknown-member",
                    test_cmacs_dispatch_unknown_member);

    return g_test_run();
}
