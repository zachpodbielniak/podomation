/*
 * test-registry-module.c - Unit tests for PodRegistryModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <podomation.h>
#include <string.h>

#include "../modules/registry/pod-registry-source.c"
#include "../modules/registry/pod-registry-handler.c"
#include "../modules/registry/pod-registry-module.c"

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

static PodRegistryModule *
reg_new_log(EventLog *log, gulong *id)
{
    PodRegistryModule *m = g_object_new(POD_TYPE_REGISTRY_MODULE, "repo", "app", NULL);
    log->names = g_ptr_array_new_with_free_func(g_free);
    *id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), log);
    return m;
}
static void reg_free_log(PodRegistryModule *m, EventLog *log, gulong id)
{ g_signal_handler_disconnect(m, id); g_ptr_array_unref(log->names); g_object_unref(m); }

/* ----- introspection ----- */

static void test_reg_type(void)
{
    g_assert_cmpstr(g_type_name(pod_registry_module_get_type()), ==, "PodRegistryModule");
    g_assert_true(pod_module_register() == POD_TYPE_REGISTRY_MODULE);
    g_assert_true(g_type_parent(POD_TYPE_REGISTRY_MODULE) == POD_TYPE_MODULE);
}

static void test_reg_interfaces(void)
{
    PodRegistryModule *m = g_object_new(POD_TYPE_REGISTRY_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "registry");
    g_object_unref(m);
}

static void test_reg_events_handlers(void)
{
    PodRegistryModule *m = g_object_new(POD_TYPE_REGISTRY_MODULE, NULL);
    const gchar *const *e = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    const gchar *const *h = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    guint n = 0;
    g_assert_cmpuint(strv_count(e), ==, 1);
    g_assert_cmpstr(e[0], ==, "on_new_tag");
    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)), ==,
                    POD_EVENT_KIND_REGISTRY);
    g_assert_nonnull(pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                     "on_new_tag", &n));
    g_assert_cmpuint(n, ==, 2);
    g_assert_cmpuint(strv_count(h), ==, 2);
    g_assert_true(strv_has(h, "get_tags"));
    g_object_unref(m);
}

static void test_reg_constructor(void)
{
    PodRegistryModule *t = g_object_new(POD_TYPE_REGISTRY_MODULE, NULL);
    const PodConstructorParamInfo *p;
    guint n = 0;
    GPtrArray *args;
    PodModule *inst;
    gchar *repo = NULL;
    guint poll = 0;

    p = pod_module_get_constructor_params(POD_MODULE(t), &n);
    g_assert_cmpuint(n, ==, 4);
    g_assert_cmpstr(p[0].name, ==, "base_url");

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("https://reg.example.com"));
    g_ptr_array_add(args, g_strdup("team/app"));
    g_ptr_array_add(args, g_strdup(""));
    g_ptr_array_add(args, g_strdup("15"));
    inst = pod_module_create_instance(POD_MODULE(t), "new", args);
    g_object_get(inst, "repo", &repo, "poll-min", &poll, NULL);
    g_assert_cmpstr(repo, ==, "team/app");
    g_assert_cmpuint(poll, ==, 15);
    g_free(repo);
    g_object_unref(inst);
    g_ptr_array_unref(args);
    g_object_unref(t);
}

static void test_reg_help(void)
{
    PodRegistryModule *m = g_object_new(POD_TYPE_REGISTRY_MODULE, NULL);
    const gchar *h = pod_module_get_help(POD_MODULE(m));
    g_assert_true(strstr(h, "EVENTS") != NULL);
    g_assert_true(strstr(h, "on_new_tag") != NULL);
    g_assert_true(strstr(pod_module_get_config_example(POD_MODULE(m)), "registry:") != NULL);
    g_object_unref(m);
}

/* ----- state machine ----- */

static void test_reg_apply_tags(void)
{
    EventLog log; gulong id;
    PodRegistryModule *m = reg_new_log(&log, &id);
    gchar *base[] = { "latest", "v1", NULL };
    gchar *more[] = { "latest", "v1", "v2", NULL };
    gchar *same[] = { "latest", "v1", "v2", NULL };

    pod_registry_apply_tags(m, base, FALSE);       /* baseline seed */
    g_assert_cmpuint(log.names->len, ==, 0);

    pod_registry_apply_tags(m, more, TRUE);        /* v2 is new */
    g_assert_cmpuint(log_count(&log, "on_new_tag"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_new_tag(v2)"), ==, 1);

    log_clear(&log);
    pod_registry_apply_tags(m, same, TRUE);        /* nothing new */
    g_assert_cmpuint(log.names->len, ==, 0);

    reg_free_log(m, &log, id);
}

static void test_reg_handle_json(void)
{
    EventLog log; gulong id;
    PodRegistryModule *m = reg_new_log(&log, &id);
    const gchar *j1 = "{\"name\":\"app\",\"tags\":[\"latest\",\"v1\"]}";
    const gchar *j2 = "{\"name\":\"app\",\"tags\":[\"latest\",\"v1\",\"v2\"]}";

    registry_handle_json(m, j1, strlen(j1), FALSE);   /* seed */
    g_assert_cmpuint(log.names->len, ==, 0);

    registry_handle_json(m, j2, strlen(j2), TRUE);
    g_assert_cmpuint(log_count(&log, "on_new_tag(v2)"), ==, 1);

    reg_free_log(m, &log, id);
}

/* ----- handler ----- */

static void test_reg_get_tags(void)
{
    PodRegistryModule *m = g_object_new(POD_TYPE_REGISTRY_MODULE, "repo", "app", NULL);
    gchar *tags[] = { "latest", "v1", NULL };
    GVariant *res = NULL;
    gint count = -1;
    gboolean ok;

    pod_registry_apply_tags(m, tags, FALSE);
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "get_tags",
                                        NULL, NULL, &res);
    g_assert_true(ok);
    g_assert_true(g_variant_lookup(res, "count", "i", &count));
    g_assert_cmpint(count, ==, 2);
    g_variant_unref(res);
    g_object_unref(m);
}

static void test_reg_unknown_handler(void)
{
    PodRegistryModule *m = g_object_new(POD_TYPE_REGISTRY_MODULE, NULL);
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
    g_test_add_func("/registry/type", test_reg_type);
    g_test_add_func("/registry/interfaces", test_reg_interfaces);
    g_test_add_func("/registry/events-handlers", test_reg_events_handlers);
    g_test_add_func("/registry/constructor", test_reg_constructor);
    g_test_add_func("/registry/help", test_reg_help);
    g_test_add_func("/registry/apply-tags", test_reg_apply_tags);
    g_test_add_func("/registry/handle-json", test_reg_handle_json);
    g_test_add_func("/registry/get-tags", test_reg_get_tags);
    g_test_add_func("/registry/unknown-handler", test_reg_unknown_handler);
    return g_test_run();
}
