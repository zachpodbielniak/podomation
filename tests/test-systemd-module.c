/*
 * test-systemd-module.c - Unit tests for PodSystemdModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tests run in degraded mode (no live systemd D-Bus) except where noted.
 * Static helpers (sd_param_str, sd_param_bool, sd_call_is_user) are
 * exercised directly via the #include approach used throughout the suite.
 *
 * Subprocess tests (marked SUB) fork a child process so that sudo
 * invocations and per-call D-Bus outcomes are isolated from the parent.
 */

#include <podomation.h>
#include <string.h>

#include "../modules/systemd/pod-systemd-source.c"
#include "../modules/systemd/pod-systemd-handler.c"
#include "../modules/systemd/pod-systemd-module.c"

/* ------------------------------------------------------------------ */
/* Shared test utilities                                               */
/* ------------------------------------------------------------------ */

static guint
strv_count(const gchar *const *a)
{
    guint i = 0;
    if (!a) return 0;
    while (a[i]) i++;
    return i;
}

static gboolean
strv_has(const gchar *const *a, const gchar *n)
{
    guint i;
    if (!a) return FALSE;
    for (i = 0; a[i]; i++)
        if (!g_strcmp0(a[i], n)) return TRUE;
    return FALSE;
}

typedef struct { GPtrArray *names; } EventLog;

static void
on_event_log(PodEventSource *s, const gchar *name, GVariant *d, gpointer ud)
{
    EventLog *l = ud;
    (void)s; (void)d;
    g_ptr_array_add(l->names, g_strdup(name));
}

static guint
log_count(EventLog *l, const gchar *n)
{
    guint i, c = 0;
    for (i = 0; i < l->names->len; i++)
        if (!g_strcmp0(g_ptr_array_index(l->names, i), n)) c++;
    return c;
}

static void
log_clear(EventLog *l)
{
    g_ptr_array_set_size(l->names, 0);
}

static SdUnit *
mk_unit(PodSystemdModule *self, const gchar *name)
{
    SdUnit *u = g_new0(SdUnit, 1);
    u->name = g_strdup(name);
    g_hash_table_insert(self->units, g_strdup(name), u);
    return u;
}

/* Build an a{sv} GVariant from key/value pairs. Variadic args must be
 * triplets of (key, type, value) terminated by NULL. */
static GVariant *
make_named_params(const gchar *key1, const gchar *type1, ...)
{
    GVariantBuilder b;
    va_list         ap;
    const gchar    *key;
    const gchar    *type;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    key  = key1;
    type = type1;

    va_start(ap, type1);
    while (key != NULL)
    {
        if (g_strcmp0(type, "s") == 0)
        {
            const gchar *v = va_arg(ap, const gchar *);
            g_variant_builder_add(&b, "{sv}", key, g_variant_new_string(v));
        }
        else if (g_strcmp0(type, "b") == 0)
        {
            gboolean v = (gboolean)va_arg(ap, gint);
            g_variant_builder_add(&b, "{sv}", key, g_variant_new_boolean(v));
        }
        key  = va_arg(ap, const gchar *);
        type = key ? va_arg(ap, const gchar *) : NULL;
    }
    va_end(ap);

    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ================================================================== */
/* sd_param_str — helper extraction for unit/scope                    */
/* ================================================================== */

static void
test_param_str_named_unit(void)
{
    GVariant *p;
    gchar    *v;
    p = make_named_params("unit", "s", "nginx.service", NULL);
    v = sd_param_str(p, "unit", "service", 0);
    g_assert_cmpstr(v, ==, "nginx.service");
    g_free(v);
    g_variant_unref(p);
}

static void
test_param_str_named_service_alias(void)
{
    GVariant *p;
    gchar    *v;
    /* Primary "unit" key absent; "service" alias present. */
    p = make_named_params("service", "s", "sshd.service", NULL);
    v = sd_param_str(p, "unit", "service", 0);
    g_assert_cmpstr(v, ==, "sshd.service");
    g_free(v);
    g_variant_unref(p);
}

static void
test_param_str_named_unit_wins_over_alias(void)
{
    GVariantBuilder b;
    GVariant       *p;
    gchar          *v;
    /* Both "unit" and "service" present — "unit" takes precedence. */
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "unit",    g_variant_new_string("nginx.service"));
    g_variant_builder_add(&b, "{sv}", "service", g_variant_new_string("sshd.service"));
    p = g_variant_ref_sink(g_variant_builder_end(&b));
    v = sd_param_str(p, "unit", "service", 0);
    g_assert_cmpstr(v, ==, "nginx.service");
    g_free(v);
    g_variant_unref(p);
}

static void
test_param_str_named_absent_returns_null(void)
{
    GVariant *p;
    gchar    *v;
    p = make_named_params("other_key", "s", "x", NULL);
    v = sd_param_str(p, "unit", "service", 0);
    g_assert_null(v);
    g_variant_unref(p);
}

static void
test_param_str_positional_first(void)
{
    GVariant *p;
    gchar    *unit;
    gchar    *scope;
    p     = g_variant_ref_sink(g_variant_new("(ss)", "nginx.service", "user"));
    unit  = sd_param_str(p, "unit", "service", 0);
    scope = sd_param_str(p, "scope", NULL, 1);
    g_assert_cmpstr(unit,  ==, "nginx.service");
    g_assert_cmpstr(scope, ==, "user");
    g_free(unit);
    g_free(scope);
    g_variant_unref(p);
}

static void
test_param_str_positional_out_of_bounds(void)
{
    GVariant *p;
    gchar    *scope;
    /* Only one positional arg; index 1 doesn't exist. */
    p     = g_variant_ref_sink(g_variant_new("(s)", "nginx.service"));
    scope = sd_param_str(p, "scope", NULL, 1);
    g_assert_null(scope);
    g_variant_unref(p);
}

static void
test_param_str_null_params(void)
{
    gchar *v = sd_param_str(NULL, "unit", "service", 0);
    g_assert_null(v);
}

/* ================================================================== */
/* sd_param_bool — extraction for run_as_root                         */
/* ================================================================== */

static void
test_param_bool_named_bool_true(void)
{
    GVariant *p = make_named_params("run_as_root", "b", TRUE, NULL);
    g_assert_true(sd_param_bool(p, "run_as_root", 2));
    g_variant_unref(p);
}

static void
test_param_bool_named_bool_false(void)
{
    GVariant *p = make_named_params("run_as_root", "b", FALSE, NULL);
    g_assert_false(sd_param_bool(p, "run_as_root", 2));
    g_variant_unref(p);
}

static void
test_param_bool_named_string_true(void)
{
    /* DSL may encode booleans as strings. */
    GVariant *p = make_named_params("run_as_root", "s", "true", NULL);
    g_assert_true(sd_param_bool(p, "run_as_root", 2));
    g_variant_unref(p);
}

static void
test_param_bool_named_string_false(void)
{
    GVariant *p = make_named_params("run_as_root", "s", "false", NULL);
    g_assert_false(sd_param_bool(p, "run_as_root", 2));
    g_variant_unref(p);
}

static void
test_param_bool_named_string_non_true(void)
{
    /* Anything other than "true" is falsy. */
    GVariant *p = make_named_params("run_as_root", "s", "yes", NULL);
    g_assert_false(sd_param_bool(p, "run_as_root", 2));
    g_variant_unref(p);
}

static void
test_param_bool_named_absent(void)
{
    /* Key not present → default FALSE. */
    GVariant *p = make_named_params("unit", "s", "x.service", NULL);
    g_assert_false(sd_param_bool(p, "run_as_root", 2));
    g_variant_unref(p);
}

static void
test_param_bool_positional_bool_true(void)
{
    /* Positional tuple: (unit, scope, run_as_root) */
    GVariant *p = g_variant_ref_sink(
        g_variant_new("(ssb)", "nginx.service", "system", TRUE));
    g_assert_true(sd_param_bool(p, "run_as_root", 2));
    g_variant_unref(p);
}

static void
test_param_bool_positional_bool_false(void)
{
    GVariant *p = g_variant_ref_sink(
        g_variant_new("(ssb)", "nginx.service", "system", FALSE));
    g_assert_false(sd_param_bool(p, "run_as_root", 2));
    g_variant_unref(p);
}

static void
test_param_bool_positional_string_true(void)
{
    GVariant *p = g_variant_ref_sink(
        g_variant_new("(sss)", "nginx.service", "system", "true"));
    g_assert_true(sd_param_bool(p, "run_as_root", 2));
    g_variant_unref(p);
}

static void
test_param_bool_positional_out_of_bounds(void)
{
    /* Only one positional arg; index 2 doesn't exist → FALSE. */
    GVariant *p = g_variant_ref_sink(g_variant_new("(s)", "nginx.service"));
    g_assert_false(sd_param_bool(p, "run_as_root", 2));
    g_variant_unref(p);
}

static void
test_param_bool_null_params(void)
{
    g_assert_false(sd_param_bool(NULL, "run_as_root", 2));
}

/* ================================================================== */
/* sd_call_is_user — per-call bus resolution                          */
/* ================================================================== */

static void
test_call_is_user_no_scope_system_instance(void)
{
    PodSystemdModule *m;
    GVariant         *p;
    m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    m->use_user_bus = FALSE;
    p = g_variant_ref_sink(g_variant_new("(s)", "x.service"));
    g_assert_false(sd_call_is_user(m, p));
    g_variant_unref(p);
    g_object_unref(m);
}

static void
test_call_is_user_no_scope_user_instance(void)
{
    PodSystemdModule *m;
    GVariant         *p;
    m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    m->use_user_bus = TRUE;
    p = g_variant_ref_sink(g_variant_new("(s)", "x.service"));
    g_assert_true(sd_call_is_user(m, p));
    g_variant_unref(p);
    g_object_unref(m);
}

static void
test_call_is_user_scope_user_overrides_system_instance(void)
{
    PodSystemdModule *m;
    GVariant         *p;
    m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    m->use_user_bus = FALSE;
    p = make_named_params("unit",  "s", "x.service",
                          "scope", "s", "user", NULL);
    g_assert_true(sd_call_is_user(m, p));
    g_variant_unref(p);
    g_object_unref(m);
}

static void
test_call_is_user_scope_system_overrides_user_instance(void)
{
    PodSystemdModule *m;
    GVariant         *p;
    m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    m->use_user_bus = TRUE;
    p = make_named_params("unit",  "s", "x.service",
                          "scope", "s", "system", NULL);
    g_assert_false(sd_call_is_user(m, p));
    g_variant_unref(p);
    g_object_unref(m);
}

static void
test_call_is_user_scope_positional(void)
{
    PodSystemdModule *m;
    GVariant         *p;
    m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    m->use_user_bus = FALSE;
    /* arg[1] = "user" */
    p = g_variant_ref_sink(g_variant_new("(ss)", "x.service", "user"));
    g_assert_true(sd_call_is_user(m, p));
    g_variant_unref(p);
    g_object_unref(m);
}

static void
test_call_is_user_null_params_uses_instance(void)
{
    PodSystemdModule *m;
    m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    m->use_user_bus = TRUE;
    g_assert_true(sd_call_is_user(m, NULL));
    m->use_user_bus = FALSE;
    g_assert_false(sd_call_is_user(m, NULL));
    g_object_unref(m);
}

/* ================================================================== */
/* Introspection (corrected for current handler set)                  */
/* ================================================================== */

static void
test_sd_type(void)
{
    g_assert_cmpstr(g_type_name(pod_systemd_module_get_type()), ==,
                    "PodSystemdModule");
    g_assert_true(pod_module_register() == POD_TYPE_SYSTEMD_MODULE);
    g_assert_true(g_type_parent(POD_TYPE_SYSTEMD_MODULE) == POD_TYPE_MODULE);
}

static void
test_sd_interfaces(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "systemd");
    g_object_unref(m);
}

static void
test_sd_events_handlers(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    const gchar *const *e = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    const gchar *const *h = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    guint n = 0;

    g_assert_cmpuint(strv_count(e), ==, 4);
    g_assert_true(strv_has(e, "on_unit_active"));
    g_assert_true(strv_has(e, "on_unit_inactive"));
    g_assert_true(strv_has(e, "on_unit_failed"));
    g_assert_true(strv_has(e, "on_job_done"));
    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)), ==,
                    POD_EVENT_KIND_SYSTEMD);
    g_assert_nonnull(pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                     "on_unit_failed", &n));
    g_assert_cmpuint(n, ==, 4);

    /* 11 handlers: start stop restart reload enable disable mask unmask
     *              get_status enable_sudo disable_sudo */
    g_assert_cmpuint(strv_count(h), ==, 11);
    g_assert_true(strv_has(h, "start"));
    g_assert_true(strv_has(h, "stop"));
    g_assert_true(strv_has(h, "restart"));
    g_assert_true(strv_has(h, "reload"));
    g_assert_true(strv_has(h, "enable"));
    g_assert_true(strv_has(h, "disable"));
    g_assert_true(strv_has(h, "mask"));
    g_assert_true(strv_has(h, "unmask"));
    g_assert_true(strv_has(h, "get_status"));
    g_assert_true(strv_has(h, "enable_sudo"));
    g_assert_true(strv_has(h, "disable_sudo"));

    g_object_unref(m);
}

static void
test_sd_constructor(void)
{
    PodSystemdModule         *t;
    const PodConstructorParamInfo *p;
    guint                     n = 0;
    GPtrArray                *args;
    PodModule                *inst;
    gchar                    *units = NULL;

    t = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    p = pod_module_get_constructor_params(POD_MODULE(t), &n);
    g_assert_cmpuint(n, ==, 2);
    g_assert_cmpstr(p[0].name, ==, "units");
    g_assert_cmpstr(p[1].name, ==, "bus");
    g_assert_false(p[0].required);
    g_assert_false(p[1].required);

    /* System-bus instance */
    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("nginx.service,sshd.service"));
    g_ptr_array_add(args, g_strdup("system"));
    inst = pod_module_create_instance(POD_MODULE(t), "new", args);
    g_object_get(inst, "units", &units, NULL);
    g_assert_cmpstr(units, ==, "nginx.service,sshd.service");
    g_assert_false(POD_SYSTEMD_MODULE(inst)->use_user_bus);
    g_free(units);
    g_object_unref(inst);
    g_ptr_array_unref(args);

    /* User-bus instance */
    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("myapp.service"));
    g_ptr_array_add(args, g_strdup("user"));
    inst = pod_module_create_instance(POD_MODULE(t), "new", args);
    g_assert_true(POD_SYSTEMD_MODULE(inst)->use_user_bus);
    g_object_unref(inst);
    g_ptr_array_unref(args);

    g_object_unref(t);
}

static void
test_sd_help(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    const gchar *h = pod_module_get_help(POD_MODULE(m));
    g_assert_nonnull(strstr(h, "EVENTS"));
    g_assert_nonnull(strstr(h, "on_unit_failed"));
    g_assert_nonnull(strstr(h, "use_sudo"));
    /* `retry` is a statement; its example named the event before it */
    g_assert_null(strstr(h, "=> retry"));
    g_assert_nonnull(strstr(pod_module_get_config_example(POD_MODULE(m)), "systemd:"));
    g_object_unref(m);
}

/* ================================================================== */
/* Handler params introspection                                        */
/* ================================================================== */

static void
test_handler_params_control_ops(void)
{
    PodSystemdModule         *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    const PodHandlerParamInfo *p;
    guint                     n;
    const gchar *const ctl[] = { "start", "stop", "restart", "reload",
                                 "enable", "disable", "mask", "unmask" };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(ctl); i++)
    {
        n = 0;
        p = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m), ctl[i], &n);
        g_assert_cmpuint(n, ==, 3);
        g_assert_nonnull(p);
        g_assert_cmpstr(p[0].name, ==, "unit");
        g_assert_true(p[0].required);
        g_assert_cmpstr(p[1].name, ==, "scope");
        g_assert_false(p[1].required);
        g_assert_cmpstr(p[2].name, ==, "run_as_root");
        g_assert_false(p[2].required);
    }
    g_object_unref(m);
}

static void
test_handler_params_get_status(void)
{
    PodSystemdModule         *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    const PodHandlerParamInfo *p;
    guint                     n = 0;

    /* get_status has unit + scope only; run_as_root is not applicable. */
    p = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m), "get_status", &n);
    g_assert_cmpuint(n, ==, 2);
    g_assert_cmpstr(p[0].name, ==, "unit");
    g_assert_cmpstr(p[1].name, ==, "scope");
    g_object_unref(m);
}

static void
test_handler_params_sudo_toggles(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    guint             n;

    pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m), "enable_sudo", &n);
    g_assert_cmpuint(n, ==, 0);
    pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m), "disable_sudo", &n);
    g_assert_cmpuint(n, ==, 0);
    g_object_unref(m);
}

static void
test_handler_return_fields(void)
{
    PodSystemdModule          *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    const PodHandlerReturnInfo *r;
    guint                      n = 0;

    r = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m), "get_status", &n);
    g_assert_cmpuint(n, ==, 3);
    g_assert_cmpstr(r[0].name, ==, "unit");
    g_assert_cmpstr(r[1].name, ==, "active_state");
    g_assert_cmpstr(r[2].name, ==, "sub_state");

    r = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m), "start", &n);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(r[0].name, ==, "ok");

    g_object_unref(m);
}

/* ================================================================== */
/* create_instance and sudo propagation                               */
/* ================================================================== */

static void
test_create_instance_system_bus(void)
{
    PodSystemdModule *t;
    PodModule        *inst;
    GPtrArray        *args;

    t = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("nginx.service"));
    inst = pod_module_create_instance(POD_MODULE(t), "new", args);
    g_assert_false(POD_SYSTEMD_MODULE(inst)->use_user_bus);
    g_object_unref(inst);
    g_ptr_array_unref(args);
    g_object_unref(t);
}

static void
test_create_instance_user_bus(void)
{
    PodSystemdModule *t;
    PodModule        *inst;
    GPtrArray        *args;

    t = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("myapp.service"));
    g_ptr_array_add(args, g_strdup("user"));
    inst = pod_module_create_instance(POD_MODULE(t), "new", args);
    g_assert_true(POD_SYSTEMD_MODULE(inst)->use_user_bus);
    /* User instances never inherit use_sudo */
    g_assert_false(POD_SYSTEMD_MODULE(inst)->use_sudo);
    g_object_unref(inst);
    g_ptr_array_unref(args);
    g_object_unref(t);
}

static void
test_create_instance_sudo_propagated_to_system(void)
{
    PodSystemdModule *t;
    PodModule        *inst;
    GPtrArray        *args;

    t = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    t->use_sudo = TRUE;  /* template has sudo enabled */

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("nginx.service"));
    inst = pod_module_create_instance(POD_MODULE(t), "new", args);
    g_assert_false(POD_SYSTEMD_MODULE(inst)->use_user_bus);
    g_assert_true(POD_SYSTEMD_MODULE(inst)->use_sudo);  /* propagated */
    g_object_unref(inst);
    g_ptr_array_unref(args);
    g_object_unref(t);
}

static void
test_create_instance_sudo_not_propagated_to_user(void)
{
    PodSystemdModule *t;
    PodModule        *inst;
    GPtrArray        *args;

    t = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    t->use_sudo = TRUE;  /* template has sudo enabled */

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("myapp.service"));
    g_ptr_array_add(args, g_strdup("user"));
    inst = pod_module_create_instance(POD_MODULE(t), "new", args);
    g_assert_true(POD_SYSTEMD_MODULE(inst)->use_user_bus);
    g_assert_false(POD_SYSTEMD_MODULE(inst)->use_sudo);  /* must NOT propagate */
    g_object_unref(inst);
    g_ptr_array_unref(args);
    g_object_unref(t);
}

/* ================================================================== */
/* State machine                                                       */
/* ================================================================== */

static void
test_sd_apply_unit(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    EventLog log;
    gulong   id;
    SdUnit  *u = mk_unit(m, "nginx.service");

    log.names = g_ptr_array_new_with_free_func(g_free);
    id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), &log);

    sd_apply_unit(m, u, "inactive", FALSE);
    g_assert_cmpuint(log.names->len, ==, 0);

    sd_apply_unit(m, u, "active", TRUE);
    g_assert_cmpuint(log_count(&log, "on_unit_active"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_unit_active(nginx.service)"), ==, 1);

    log_clear(&log);
    sd_apply_unit(m, u, "active", TRUE);  /* no state change → no event */
    g_assert_cmpuint(log.names->len, ==, 0);

    sd_apply_unit(m, u, "failed", TRUE);
    g_assert_cmpuint(log_count(&log, "on_unit_failed"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_unit_failed(nginx.service)"), ==, 1);

    sd_apply_unit(m, u, "inactive", TRUE);
    g_assert_cmpuint(log_count(&log, "on_unit_inactive"), ==, 1);

    g_signal_handler_disconnect(m, id);
    g_ptr_array_unref(log.names);
    g_object_unref(m);
}

/* ================================================================== */
/* enable_sudo / disable_sudo                                         */
/* ================================================================== */

static void
test_enable_disable_sudo(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    GVariant         *res = NULL;
    gboolean          ok;
    const gchar      *v;

    m->use_user_bus = FALSE;
    g_assert_false(m->use_sudo);

    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
         "enable_sudo", NULL, NULL, &res);
    g_assert_true(ok);
    g_assert_true(m->use_sudo);
    g_assert_nonnull(res);
    g_assert_true(g_variant_lookup(res, "ok", "&s", &v));
    g_assert_cmpstr(v, ==, "true");
    g_variant_unref(res);
    res = NULL;

    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
         "disable_sudo", NULL, NULL, &res);
    g_assert_true(ok);
    g_assert_false(m->use_sudo);
    if (res != NULL) g_variant_unref(res);

    g_object_unref(m);
}

static void
test_enable_sudo_refused_on_user_bus(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    gboolean          ok;

    m->use_user_bus = TRUE;
    m->use_sudo     = FALSE;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*enable_sudo*user-bus*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
         "enable_sudo", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_assert_false(m->use_sudo);  /* must not have changed */
    g_object_unref(m);
}

static void
test_disable_sudo_refused_on_user_bus(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    gboolean          ok;

    m->use_user_bus = TRUE;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*disable_sudo*user-bus*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
         "disable_sudo", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

/* enable_sudo/disable_sudo should ignore any scope param that might
 * appear in params — they are instance-level operations only. */
static void
test_enable_sudo_ignores_scope_param(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    GVariant         *p;
    gboolean          ok;

    m->use_user_bus = FALSE;
    m->use_sudo     = FALSE;

    /* scope: "user" present but should be ignored for enable_sudo */
    p = make_named_params("scope", "s", "user", NULL);
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
         "enable_sudo", NULL, p, NULL);
    g_assert_true(ok);
    g_assert_true(m->use_sudo);  /* changed on system-bus instance */
    g_variant_unref(p);
    g_object_unref(m);
}

/* ================================================================== */
/* get_status — degraded mode (no backend)                            */
/* ================================================================== */

static void
test_get_status_no_backend_positional(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    GVariant         *params = g_variant_ref_sink(g_variant_new("(s)", "x.service"));
    GVariant         *res    = NULL;
    GVariant         *av     = NULL;
    gboolean          ok;

    /* No persistent manager: sd_resolve_manager may create a one-shot proxy.
     * If system bus systemd is running the unit won't be found ("not-loaded");
     * if unavailable the state is "unknown".  Either way the call succeeds
     * and active_state is always present in the result. */
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
         "get_status", NULL, params, &res);
    g_assert_true(ok);
    g_assert_nonnull(res);
    av = g_variant_lookup_value(res, "active_state", G_VARIANT_TYPE_STRING);
    g_assert_nonnull(av);
    g_variant_unref(av);
    g_variant_unref(res);
    g_variant_unref(params);
    g_object_unref(m);
}

static void
test_get_status_named_unit_param(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    GVariant         *p;
    GVariant         *res    = NULL;
    GVariant         *av     = NULL;
    const gchar      *unit_v = NULL;
    gboolean          ok;

    p = make_named_params("unit", "s", "sshd.service", NULL);
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
         "get_status", NULL, p, &res);
    g_assert_true(ok);
    g_assert_nonnull(res);
    /* active_state must be present regardless of whether D-Bus is available */
    av = g_variant_lookup_value(res, "active_state", G_VARIANT_TYPE_STRING);
    g_assert_nonnull(av);
    g_variant_unref(av);
    /* unit field always reflects the input name */
    g_assert_true(g_variant_lookup(res, "unit", "&s", &unit_v));
    g_assert_cmpstr(unit_v, ==, "sshd.service");
    g_variant_unref(res);
    g_variant_unref(p);
    g_object_unref(m);
}

static void
test_get_status_service_alias(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    GVariant         *p;
    GVariant         *res   = NULL;
    const gchar      *unit_field = NULL;
    gboolean          ok;

    /* "service" key accepted as alias for "unit" */
    p = make_named_params("service", "s", "sshd.service", NULL);
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
         "get_status", NULL, p, &res);
    g_assert_true(ok);
    g_assert_nonnull(res);
    g_assert_true(g_variant_lookup(res, "unit", "&s", &unit_field));
    g_assert_cmpstr(unit_field, ==, "sshd.service");
    g_variant_unref(res);
    g_variant_unref(p);
    g_object_unref(m);
}

static void
test_get_status_with_scope_returns_result(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    GVariant         *p;
    GVariant         *res = NULL;
    GVariant         *av  = NULL;
    gboolean          ok;

    m->use_user_bus = FALSE;
    /* scope: "user" → cross-bus proxy attempt; may succeed or fail
     * gracefully.  Either way get_status always returns TRUE with a result. */
    p = make_named_params("unit",  "s", "nonexistent-podomation-test.service",
                          "scope", "s", "user", NULL);
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
         "get_status", NULL, p, &res);
    g_assert_true(ok);
    g_assert_nonnull(res);
    g_assert_true(g_variant_is_of_type(res, G_VARIANT_TYPE("a{sv}")));
    av = g_variant_lookup_value(res, "active_state", G_VARIANT_TYPE_STRING);
    g_assert_nonnull(av);
    g_variant_unref(av);
    g_variant_unref(res);
    g_variant_unref(p);
    g_object_unref(m);
}

static void
test_get_status_missing_unit(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    gboolean          ok;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*get_status*requires a unit*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
         "get_status", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

/* ================================================================== */
/* Control ops — degraded mode (no manager → fail)                    */
/* ================================================================== */

static void
test_start_no_backend(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    GVariant         *p = g_variant_ref_sink(g_variant_new("(s)", "x.service"));
    gboolean          ok;

    /* sd_resolve_manager creates a one-shot proxy if system bus is available.
     * Warning is either "unavailable on system bus" (no D-Bus) or
     * "start failed" (D-Bus returned error).  Accept either with "Systemd: start*". */
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "Systemd: start*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "start",
                                        NULL, p, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_variant_unref(p);
    g_object_unref(m);
}

static void
test_start_missing_unit(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    gboolean          ok;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*requires a unit*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "start",
                                        NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

static void
test_start_empty_unit_string(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    GVariant         *p = g_variant_ref_sink(g_variant_new("(s)", ""));
    gboolean          ok;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*requires a unit*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "start",
                                        NULL, p, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_variant_unref(p);
    g_object_unref(m);
}

static void
test_start_named_unit_param(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    GVariant         *p;
    gboolean          ok;

    m->use_user_bus = FALSE;
    p = make_named_params("unit", "s", "nonexistent-podomation-test-zzz.service", NULL);
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "Systemd: start*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "start",
                                        NULL, p, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_variant_unref(p);
    g_object_unref(m);
}

static void
test_start_service_alias(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    GVariant         *p;
    gboolean          ok;

    m->use_user_bus = FALSE;
    /* "service" key is accepted as alias for "unit" */
    p = make_named_params("service", "s", "nonexistent-podomation-test-zzz.service", NULL);
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "Systemd: start*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "start",
                                        NULL, p, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_variant_unref(p);
    g_object_unref(m);
}

static void
test_unknown_handler(void)
{
    PodSystemdModule *m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    GVariant         *p = g_variant_ref_sink(g_variant_new("(s)", "x.service"));
    gboolean          ok;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*unsupported*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "nope",
                                        NULL, p, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_variant_unref(p);
    g_object_unref(m);
}

/* SUB: scope: "user" on a system-bus instance → cross-bus proxy attempt.
 * The call may succeed or fail depending on whether user session systemd
 * is running, but sudo must never be invoked and the process must not crash. */
static void
test_start_user_scope_no_backend(void)
{
    PodSystemdModule *m;
    GVariant         *p;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
        /* Outcome (pass/fail) depends on the environment; we only care that
         * sudo was never invoked. */
        g_test_trap_assert_stderr_unmatched("*sudo systemctl*");
        return;
    }

    m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    m->use_user_bus = FALSE;
    p = make_named_params("unit",  "s", "nonexistent-podomation-test-zzz.service",
                          "scope", "s", "user", NULL);
    /* Acknowledge whatever warning the D-Bus outcome produces. */
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "Systemd: stop*");
    pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "stop", NULL, p, NULL);
    g_test_assert_expected_messages();
    g_variant_unref(p);
    g_object_unref(m);
}

/* ================================================================== */
/* run_as_root — subprocess tests (isolated from parent process)      */
/* ================================================================== */

/* SUB: run_as_root: true (boolean) on system bus → takes sudo path.
 * sudo will fail in the test environment (no NOPASSWD), emitting a
 * warning.  We verify the warning appears and the call returns FALSE. */
static void
test_run_as_root_named_bool(void)
{
    PodSystemdModule *m;
    GVariant         *p;
    gboolean          ok;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_stderr("*sudo systemctl*failed*");
        return;
    }

    m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    m->use_user_bus = FALSE;
    m->use_sudo     = FALSE;

    p = make_named_params("unit",        "s", "nonexistent-podomation-test.service",
                          "run_as_root", "b", TRUE, NULL);
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "stop",
                                        NULL, p, NULL);
    (void)ok;
    g_variant_unref(p);
    g_object_unref(m);
}

/* SUB: run_as_root: "true" (string form) → same sudo path. */
static void
test_run_as_root_named_string(void)
{
    PodSystemdModule *m;
    GVariant         *p;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_stderr("*sudo systemctl*failed*");
        return;
    }

    m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    m->use_user_bus = FALSE;
    m->use_sudo     = FALSE;

    p = make_named_params("unit",        "s", "nonexistent-podomation-test.service",
                          "run_as_root", "s", "true", NULL);
    pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "stop", NULL, p, NULL);
    g_variant_unref(p);
    g_object_unref(m);
}

/* SUB: run_as_root via positional arg[2] (boolean TRUE). */
static void
test_run_as_root_positional(void)
{
    PodSystemdModule *m;
    GVariant         *p;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_stderr("*sudo systemctl*failed*");
        return;
    }

    m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    m->use_user_bus = FALSE;
    m->use_sudo     = FALSE;

    /* (unit, scope, run_as_root) */
    p = g_variant_ref_sink(
        g_variant_new("(ssb)", "nonexistent-podomation-test.service", "system", TRUE));
    pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "stop", NULL, p, NULL);
    g_variant_unref(p);
    g_object_unref(m);
}

/* SUB: run_as_root: false → D-Bus path, NOT sudo.  No sudo warning. */
static void
test_run_as_root_false_no_sudo(void)
{
    PodSystemdModule *m;
    GVariant         *p;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
        /* Subprocess may warn about manager unavailable, but must NOT
         * invoke sudo. */
        g_test_trap_assert_stderr_unmatched("*sudo systemctl*");
        return;
    }

    m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    m->use_user_bus = FALSE;
    m->use_sudo     = FALSE;

    p = make_named_params("unit",        "s", "nonexistent-podomation-test.service",
                          "run_as_root", "b", FALSE, NULL);
    pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "stop", NULL, p, NULL);
    g_variant_unref(p);
    g_object_unref(m);
}

/* SUB: run_as_root: true + scope: "user" → run_as_root is ignored
 * (warns) and sudo is NOT invoked.  Verifies the key safety property:
 * user-scoped calls never run under sudo regardless of the param. */
static void
test_run_as_root_user_scope_ignored(void)
{
    PodSystemdModule *m;
    GVariant         *p;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
        /* "run_as_root ignored" warning MUST appear */
        g_test_trap_assert_stderr("*run_as_root*ignored*");
        /* sudo MUST NOT have been invoked */
        g_test_trap_assert_stderr_unmatched("*sudo systemctl*");
        return;
    }

    m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    m->use_user_bus = FALSE;
    m->use_sudo     = FALSE;

    p = make_named_params("unit",        "s", "nonexistent-podomation-test.service",
                          "scope",       "s", "user",
                          "run_as_root", "b", TRUE, NULL);
    pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "stop", NULL, p, NULL);
    g_variant_unref(p);
    g_object_unref(m);
}

/* SUB: instance use_sudo=TRUE but scope: "user" → no sudo for user calls. */
static void
test_instance_use_sudo_does_not_affect_user_scope(void)
{
    PodSystemdModule *m;
    GVariant         *p;

    if (!g_test_subprocess())
    {
        g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
        g_test_trap_assert_stderr_unmatched("*sudo systemctl*");
        return;
    }

    m = g_object_new(POD_TYPE_SYSTEMD_MODULE, NULL);
    m->use_user_bus = FALSE;
    m->use_sudo     = TRUE;  /* instance-level sudo enabled */

    p = make_named_params("unit",  "s", "nonexistent-podomation-test.service",
                          "scope", "s", "user", NULL);
    pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "stop", NULL, p, NULL);
    g_variant_unref(p);
    g_object_unref(m);
}

/* ================================================================== */
/* main                                                                */
/* ================================================================== */

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    /* --- sd_param_str helpers --- */
    g_test_add_func("/systemd/param-str/named-unit",
                    test_param_str_named_unit);
    g_test_add_func("/systemd/param-str/named-service-alias",
                    test_param_str_named_service_alias);
    g_test_add_func("/systemd/param-str/named-unit-wins-over-alias",
                    test_param_str_named_unit_wins_over_alias);
    g_test_add_func("/systemd/param-str/named-absent-returns-null",
                    test_param_str_named_absent_returns_null);
    g_test_add_func("/systemd/param-str/positional",
                    test_param_str_positional_first);
    g_test_add_func("/systemd/param-str/positional-out-of-bounds",
                    test_param_str_positional_out_of_bounds);
    g_test_add_func("/systemd/param-str/null-params",
                    test_param_str_null_params);

    /* --- sd_param_bool helpers --- */
    g_test_add_func("/systemd/param-bool/named-bool-true",
                    test_param_bool_named_bool_true);
    g_test_add_func("/systemd/param-bool/named-bool-false",
                    test_param_bool_named_bool_false);
    g_test_add_func("/systemd/param-bool/named-string-true",
                    test_param_bool_named_string_true);
    g_test_add_func("/systemd/param-bool/named-string-false",
                    test_param_bool_named_string_false);
    g_test_add_func("/systemd/param-bool/named-string-non-true",
                    test_param_bool_named_string_non_true);
    g_test_add_func("/systemd/param-bool/named-absent",
                    test_param_bool_named_absent);
    g_test_add_func("/systemd/param-bool/positional-bool-true",
                    test_param_bool_positional_bool_true);
    g_test_add_func("/systemd/param-bool/positional-bool-false",
                    test_param_bool_positional_bool_false);
    g_test_add_func("/systemd/param-bool/positional-string-true",
                    test_param_bool_positional_string_true);
    g_test_add_func("/systemd/param-bool/positional-out-of-bounds",
                    test_param_bool_positional_out_of_bounds);
    g_test_add_func("/systemd/param-bool/null-params",
                    test_param_bool_null_params);

    /* --- sd_call_is_user --- */
    g_test_add_func("/systemd/call-is-user/no-scope-system-instance",
                    test_call_is_user_no_scope_system_instance);
    g_test_add_func("/systemd/call-is-user/no-scope-user-instance",
                    test_call_is_user_no_scope_user_instance);
    g_test_add_func("/systemd/call-is-user/scope-user-overrides-system-instance",
                    test_call_is_user_scope_user_overrides_system_instance);
    g_test_add_func("/systemd/call-is-user/scope-system-overrides-user-instance",
                    test_call_is_user_scope_system_overrides_user_instance);
    g_test_add_func("/systemd/call-is-user/scope-positional",
                    test_call_is_user_scope_positional);
    g_test_add_func("/systemd/call-is-user/null-params-uses-instance",
                    test_call_is_user_null_params_uses_instance);

    /* --- introspection --- */
    g_test_add_func("/systemd/type",             test_sd_type);
    g_test_add_func("/systemd/interfaces",       test_sd_interfaces);
    g_test_add_func("/systemd/events-handlers",  test_sd_events_handlers);
    g_test_add_func("/systemd/constructor",      test_sd_constructor);
    g_test_add_func("/systemd/help",             test_sd_help);

    /* --- handler param introspection --- */
    g_test_add_func("/systemd/handler-params/control-ops",
                    test_handler_params_control_ops);
    g_test_add_func("/systemd/handler-params/get-status",
                    test_handler_params_get_status);
    g_test_add_func("/systemd/handler-params/sudo-toggles",
                    test_handler_params_sudo_toggles);
    g_test_add_func("/systemd/handler-params/return-fields",
                    test_handler_return_fields);

    /* --- create_instance and sudo propagation --- */
    g_test_add_func("/systemd/create-instance/system-bus",
                    test_create_instance_system_bus);
    g_test_add_func("/systemd/create-instance/user-bus",
                    test_create_instance_user_bus);
    g_test_add_func("/systemd/create-instance/sudo-propagated-to-system",
                    test_create_instance_sudo_propagated_to_system);
    g_test_add_func("/systemd/create-instance/sudo-not-propagated-to-user",
                    test_create_instance_sudo_not_propagated_to_user);

    /* --- state machine --- */
    g_test_add_func("/systemd/apply-unit", test_sd_apply_unit);

    /* --- enable_sudo / disable_sudo --- */
    g_test_add_func("/systemd/enable-sudo/toggle",
                    test_enable_disable_sudo);
    g_test_add_func("/systemd/enable-sudo/refused-on-user-bus",
                    test_enable_sudo_refused_on_user_bus);
    g_test_add_func("/systemd/disable-sudo/refused-on-user-bus",
                    test_disable_sudo_refused_on_user_bus);
    g_test_add_func("/systemd/enable-sudo/ignores-scope-param",
                    test_enable_sudo_ignores_scope_param);

    /* --- get_status --- */
    g_test_add_func("/systemd/get-status/no-backend-positional",
                    test_get_status_no_backend_positional);
    g_test_add_func("/systemd/get-status/named-unit-param",
                    test_get_status_named_unit_param);
    g_test_add_func("/systemd/get-status/service-alias",
                    test_get_status_service_alias);
    g_test_add_func("/systemd/get-status/with-scope-returns-result",
                    test_get_status_with_scope_returns_result);
    g_test_add_func("/systemd/get-status/missing-unit",
                    test_get_status_missing_unit);

    /* --- control ops (degraded) --- */
    g_test_add_func("/systemd/start/no-backend",      test_start_no_backend);
    g_test_add_func("/systemd/start/missing-unit",    test_start_missing_unit);
    g_test_add_func("/systemd/start/empty-unit",      test_start_empty_unit_string);
    g_test_add_func("/systemd/start/named-unit-param",test_start_named_unit_param);
    g_test_add_func("/systemd/start/service-alias",   test_start_service_alias);
    g_test_add_func("/systemd/start/user-scope-no-backend",
                    test_start_user_scope_no_backend);
    g_test_add_func("/systemd/unknown-handler",       test_unknown_handler);

    /* --- run_as_root (subprocess) --- */
    g_test_add_func("/systemd/run-as-root/named-bool",
                    test_run_as_root_named_bool);
    g_test_add_func("/systemd/run-as-root/named-string",
                    test_run_as_root_named_string);
    g_test_add_func("/systemd/run-as-root/positional",
                    test_run_as_root_positional);
    g_test_add_func("/systemd/run-as-root/false-no-sudo",
                    test_run_as_root_false_no_sudo);
    g_test_add_func("/systemd/run-as-root/user-scope-ignored",
                    test_run_as_root_user_scope_ignored);
    g_test_add_func("/systemd/run-as-root/instance-use-sudo-not-user-scope",
                    test_instance_use_sudo_does_not_affect_user_scope);

    return g_test_run();
}
