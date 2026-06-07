/*
 * test-disk-module.c - Unit tests for PodDiskModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <podomation.h>
#include <string.h>

#include "../modules/disk/pod-disk-source.c"
#include "../modules/disk/pod-disk-handler.c"
#include "../modules/disk/pod-disk-module.c"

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

static PodDiskModule *
disk_new_log(EventLog *log, gulong *id)
{
    PodDiskModule *m = g_object_new(POD_TYPE_DISK_MODULE, NULL);
    log->names = g_ptr_array_new_with_free_func(g_free);
    *id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), log);
    return m;
}
static void disk_free_log(PodDiskModule *m, EventLog *log, gulong id)
{ g_signal_handler_disconnect(m, id); g_ptr_array_unref(log->names); g_object_unref(m); }

/* ----- introspection ----- */

static void test_disk_type(void)
{
    g_assert_cmpstr(g_type_name(pod_disk_module_get_type()), ==, "PodDiskModule");
    g_assert_true(pod_module_register() == POD_TYPE_DISK_MODULE);
    g_assert_true(g_type_parent(POD_TYPE_DISK_MODULE) == POD_TYPE_MODULE);
}

static void test_disk_interfaces(void)
{
    PodDiskModule *m = g_object_new(POD_TYPE_DISK_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "disk");
    g_object_unref(m);
}

static void test_disk_events_handlers(void)
{
    PodDiskModule *m = g_object_new(POD_TYPE_DISK_MODULE, NULL);
    const gchar *const *e = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    const gchar *const *h = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    guint n = 0;
    g_assert_cmpuint(strv_count(e), ==, 3);
    g_assert_true(strv_has(e, "on_disk_above"));
    g_assert_true(strv_has(e, "on_added"));
    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)), ==,
                    POD_EVENT_KIND_DISK);
    g_assert_nonnull(pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                     "on_disk_above", &n));
    g_assert_cmpuint(n, ==, 5);
    g_assert_cmpuint(strv_count(h), ==, 1);
    g_assert_true(strv_has(h, "get_usage"));
    g_object_unref(m);
}

static void test_disk_constructor(void)
{
    PodDiskModule *t = g_object_new(POD_TYPE_DISK_MODULE, NULL);
    const PodConstructorParamInfo *p;
    guint n = 0;
    GPtrArray *args;
    PodModule *inst;
    gchar *mounts = NULL;
    guint poll = 0;

    p = pod_module_get_constructor_params(POD_MODULE(t), &n);
    g_assert_cmpuint(n, ==, 2);
    g_assert_cmpstr(p[0].name, ==, "mounts");

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("/,/home"));
    g_ptr_array_add(args, g_strdup("15"));
    inst = pod_module_create_instance(POD_MODULE(t), "new", args);
    g_object_get(inst, "mounts", &mounts, "poll-seconds", &poll, NULL);
    g_assert_cmpstr(mounts, ==, "/,/home");
    g_assert_cmpuint(poll, ==, 15);
    g_free(mounts);
    g_object_unref(inst);
    g_ptr_array_unref(args);
    g_object_unref(t);
}

static void test_disk_help(void)
{
    PodDiskModule *m = g_object_new(POD_TYPE_DISK_MODULE, NULL);
    const gchar *h = pod_module_get_help(POD_MODULE(m));
    g_assert_true(strstr(h, "EVENTS") != NULL);
    g_assert_true(strstr(h, "on_disk_above") != NULL);
    g_assert_true(strstr(pod_module_get_config_example(POD_MODULE(m)), "disk:") != NULL);
    g_object_unref(m);
}

/* ----- state machine ----- */

static void test_disk_apply(void)
{
    EventLog log; gulong id;
    PodDiskModule *m = disk_new_log(&log, &id);

    pod_disk_apply_mount(m, "/", 50.0, FALSE);     /* baseline */
    g_assert_cmpuint(log.names->len, ==, 0);

    pod_disk_apply_mount(m, "/", 53.0, TRUE);      /* 50 -> 53 */
    g_assert_cmpuint(log_count(&log, "on_disk_above(51)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_disk_above(53)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_disk_above(50)"), ==, 0);

    log_clear(&log);
    pod_disk_apply_mount(m, "/", 53.0, TRUE);      /* no change */
    g_assert_cmpuint(log.names->len, ==, 0);

    /* a second mount is independent */
    pod_disk_apply_mount(m, "/home", 20.0, FALSE);
    pod_disk_apply_mount(m, "/home", 22.0, TRUE);
    g_assert_cmpuint(log_count(&log, "on_disk_above(21)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_disk_above(22)"), ==, 1);

    disk_free_log(m, &log, id);
}

static void test_disk_used_percent(void)
{
    gdouble pct = pod_disk_used_percent("/");
    g_assert_cmpfloat(pct, >=, 0.0);
    g_assert_cmpfloat(pct, <=, 100.0);
    g_assert_cmpfloat(pod_disk_used_percent("/nonexistent-mount-xyz"), <, 0.0);
}

/* ----- handler ----- */

static void test_disk_get_usage(void)
{
    PodDiskModule *m = g_object_new(POD_TYPE_DISK_MODULE, NULL);
    GVariant *res = NULL;
    const gchar *mount = NULL;
    gboolean ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                  "get_usage", NULL, NULL, &res);
    g_assert_true(ok);
    g_assert_true(g_variant_lookup(res, "mount", "&s", &mount));
    g_assert_cmpstr(mount, ==, "/");   /* default */
    g_variant_unref(res);
    g_object_unref(m);
}

static void test_disk_unknown_handler(void)
{
    PodDiskModule *m = g_object_new(POD_TYPE_DISK_MODULE, NULL);
    gboolean ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*unsupported*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "nope", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/disk/type", test_disk_type);
    g_test_add_func("/disk/interfaces", test_disk_interfaces);
    g_test_add_func("/disk/events-handlers", test_disk_events_handlers);
    g_test_add_func("/disk/constructor", test_disk_constructor);
    g_test_add_func("/disk/help", test_disk_help);
    g_test_add_func("/disk/apply", test_disk_apply);
    g_test_add_func("/disk/used-percent", test_disk_used_percent);
    g_test_add_func("/disk/get-usage", test_disk_get_usage);
    g_test_add_func("/disk/unknown-handler", test_disk_unknown_handler);
    return g_test_run();
}
