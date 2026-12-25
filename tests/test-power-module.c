/*
 * test-power-module.c - Unit tests for PodPowerModule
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
 * translation unit without requiring a separate Makefile rule. This also
 * exposes the module's static helpers (power_apply_state,
 * power_emit_battery_thresholds, power_on_ppd_changed) for white-box testing.
 */
#include "../modules/power/pod-power-source.c"
#include "../modules/power/pod-power-handler.c"
#include "../modules/power/pod-power-module.c"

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

static gboolean
log_has(EventLog *log, const gchar *name)
{
    return log_count(log, name) > 0;
}

static void
log_clear(EventLog *log)
{
    g_ptr_array_set_size(log->names, 0);
}

static PodPowerModule *
power_new_with_log(EventLog *log, gulong *handler_id)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    log->names = g_ptr_array_new_with_free_func(g_free);
    *handler_id = g_signal_connect(m, "event-fired",
                                   G_CALLBACK(on_event_log), log);
    return m;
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

static void
power_free_with_log(PodPowerModule *m, EventLog *log, gulong handler_id)
{
    g_signal_handler_disconnect(m, handler_id);
    g_ptr_array_unref(log->names);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Type / identity                                                    */
/* ------------------------------------------------------------------ */

static void
test_power_module_type_registration(void)
{
    GType type = pod_power_module_get_type();
    g_assert_true(type != G_TYPE_INVALID);
    g_assert_cmpstr(g_type_name(type), ==, "PodPowerModule");
}

static void
test_power_module_type_macro(void)
{
    g_assert_true(POD_TYPE_POWER_MODULE == pod_power_module_get_type());
}

static void
test_power_module_register(void)
{
    g_assert_true(pod_module_register() == POD_TYPE_POWER_MODULE);
}

static void
test_power_module_parent_type(void)
{
    GType parent = g_type_parent(pod_power_module_get_type());
    g_assert_true(parent == POD_TYPE_MODULE);
}

static void
test_power_module_implements_interfaces(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_object_unref(m);
}

static void
test_power_module_get_name(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "power");
    g_object_unref(m);
}

static void
test_power_module_get_description(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    const gchar *desc = pod_module_get_description(POD_MODULE(m));
    g_assert_nonnull(desc);
    g_assert_true(strlen(desc) > 0);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Source introspection                                               */
/* ------------------------------------------------------------------ */

static void
test_power_module_supported_events(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    const gchar *const *events =
        pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

    g_assert_nonnull(events);
    g_assert_true(strv_contains(events, "on_ac"));
    g_assert_true(strv_contains(events, "on_battery"));
    g_assert_true(strv_contains(events, "on_battery_left"));
    g_assert_true(strv_contains(events, "on_battery_level"));
    g_assert_true(strv_contains(events, "on_charging"));
    g_assert_true(strv_contains(events, "on_discharging"));
    g_assert_true(strv_contains(events, "on_battery_full"));
    g_assert_true(strv_contains(events, "on_low"));
    g_assert_true(strv_contains(events, "on_critical"));
    g_assert_true(strv_contains(events, "on_ups_battery"));
    g_assert_true(strv_contains(events, "on_ups_online"));
    g_assert_true(strv_contains(events, "on_ups_low"));
    g_assert_true(strv_contains(events, "on_power_source_changed"));
    g_assert_true(strv_contains(events, "on_profile_changed"));
    g_assert_true(strv_contains(events, "on_kbd_backlight_change"));
    g_assert_cmpuint(strv_count(events), ==, 15);

    g_object_unref(m);
}

static void
test_power_module_event_kind(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    PodEventKind kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
    g_assert_cmpint(kind, ==, POD_EVENT_KIND_POWER);
    g_object_unref(m);
}

static void
test_power_module_event_data_fields(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    const PodEventDataFieldInfo *fields;
    guint n = 0;

    fields = pod_event_source_get_event_data_fields(
        POD_EVENT_SOURCE(m), "on_battery_left", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, >, 0);

    /* on_profile_changed advertises a different field set. */
    n = 0;
    fields = pod_event_source_get_event_data_fields(
        POD_EVENT_SOURCE(m), "on_profile_changed", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 2);

    /* on_power_source_changed advertises its own field set. */
    n = 0;
    fields = pod_event_source_get_event_data_fields(
        POD_EVENT_SOURCE(m), "on_power_source_changed", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 5);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Handler introspection                                              */
/* ------------------------------------------------------------------ */

static void
test_power_module_supported_handlers(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    const gchar *const *handlers =
        pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));

    g_assert_nonnull(handlers);
    g_assert_true(strv_contains(handlers, "change_power_profile"));
    g_assert_true(strv_contains(handlers, "set_profile"));
    g_assert_true(strv_contains(handlers, "set_performance"));
    g_assert_true(strv_contains(handlers, "set_balanced"));
    g_assert_true(strv_contains(handlers, "set_power_saver"));
    g_assert_true(strv_contains(handlers, "get_power_profile"));
    g_assert_true(strv_contains(handlers, "get_status"));
    g_assert_true(strv_contains(handlers, "get_battery"));
    g_assert_true(strv_contains(handlers, "set_kbd_backlight"));
    g_assert_true(strv_contains(handlers, "get_kbd_backlight"));
    g_assert_cmpuint(strv_count(handlers), ==, 10);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Keyboard backlight                                                 */
/* ------------------------------------------------------------------ */

static void
test_power_module_kbd_emit(void)
{
    EventLog log;
    gulong   id;
    PodPowerModule *m = power_new_with_log(&log, &id);

    m->kbd_max = 100;

    /* Baseline (emit=FALSE) just records, no event. */
    power_apply_kbd(m, 50, FALSE);
    g_assert_cmpuint(log.names->len, ==, 0);

    /* A change fires on_kbd_backlight_change. */
    power_apply_kbd(m, 75, TRUE);
    g_assert_cmpuint(log_count(&log, "on_kbd_backlight_change"), ==, 1);

    /* No change does not re-fire. */
    log_clear(&log);
    power_apply_kbd(m, 75, TRUE);
    g_assert_cmpuint(log_count(&log, "on_kbd_backlight_change"), ==, 0);

    power_free_with_log(m, &log, id);
}

static void
test_power_module_get_kbd_backlight(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    GVariant *result = NULL;
    gboolean ret;
    const gchar *available = NULL;

    ret = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "get_kbd_backlight", NULL, NULL, &result);
    g_assert_true(ret);
    g_assert_nonnull(result);
    g_assert_true(g_variant_lookup(result, "available", "&s", &available));
    g_assert_nonnull(available);

    g_variant_unref(result);
    g_object_unref(m);
}

static void
test_power_module_set_kbd_backlight_no_arg(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    gboolean ret;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*level*");
    ret = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "set_kbd_backlight", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ret);

    g_object_unref(m);
}

static void
test_power_module_handler_params_profile(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    const PodHandlerParamInfo *params;
    guint n = 0;

    params = pod_event_handler_get_handler_params(
        POD_EVENT_HANDLER(m), "change_power_profile", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(params[0].name, ==, "profile");
    g_assert_true(params[0].required);

    /* set_profile is an alias and takes the same single param. */
    n = 0;
    params = pod_event_handler_get_handler_params(
        POD_EVENT_HANDLER(m), "set_profile", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 1);

    /* Parameterless handlers report zero params. */
    n = 999;
    params = pod_event_handler_get_handler_params(
        POD_EVENT_HANDLER(m), "get_status", &n);
    g_assert_null(params);
    g_assert_cmpuint(n, ==, 0);

    g_object_unref(m);
}

static void
test_power_module_handler_return_fields(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    const PodHandlerReturnInfo *fields;
    guint n = 0;

    fields = pod_event_handler_get_handler_return_fields(
        POD_EVENT_HANDLER(m), "get_status", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, >=, 5);

    n = 0;
    fields = pod_event_handler_get_handler_return_fields(
        POD_EVENT_HANDLER(m), "change_power_profile", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 3);

    n = 999;
    fields = pod_event_handler_get_handler_return_fields(
        POD_EVENT_HANDLER(m), "nonexistent", &n);
    g_assert_null(fields);
    g_assert_cmpuint(n, ==, 0);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Constructor params / create_instance                               */
/* ------------------------------------------------------------------ */

static void
test_power_module_constructor_params(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    const PodConstructorParamInfo *params;
    guint n = 0;

    params = pod_module_get_constructor_params(POD_MODULE(m), &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(params[0].name, ==, "poll_interval_ms");
    g_assert_false(params[0].required);

    g_object_unref(m);
}

static void
test_power_module_create_instance_default(void)
{
    PodPowerModule *tmpl = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    PodModule *inst;
    guint interval = 0;

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", NULL);
    g_assert_nonnull(inst);
    g_object_get(inst, "poll-interval-ms", &interval, NULL);
    g_assert_cmpuint(interval, ==, POWER_POLL_INTERVAL_MS);

    g_object_unref(inst);
    g_object_unref(tmpl);
}

static void
test_power_module_create_instance_arg(void)
{
    PodPowerModule *tmpl = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    GPtrArray *args = g_ptr_array_new_with_free_func(g_free);
    PodModule *inst;
    guint interval = 0;

    g_ptr_array_add(args, g_strdup("5000"));
    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_assert_nonnull(inst);
    g_object_get(inst, "poll-interval-ms", &interval, NULL);
    g_assert_cmpuint(interval, ==, 5000);

    g_object_unref(inst);
    g_ptr_array_unref(args);
    g_object_unref(tmpl);
}

static void
test_power_module_create_instance_bad_arg(void)
{
    PodPowerModule *tmpl = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    GPtrArray *args = g_ptr_array_new_with_free_func(g_free);
    PodModule *inst;
    guint interval = 0;

    /* A non-numeric / zero arg falls back to the default interval. */
    g_ptr_array_add(args, g_strdup("not-a-number"));
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*poll-interval-ms*kept*");
    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_assert_nonnull(inst);
    g_object_get(inst, "poll-interval-ms", &interval, NULL);
    g_assert_cmpuint(interval, ==, POWER_POLL_INTERVAL_MS);

    g_object_unref(inst);
    g_ptr_array_unref(args);
    g_object_unref(tmpl);
}

/* ------------------------------------------------------------------ */
/* Help / config                                                      */
/* ------------------------------------------------------------------ */

static void
test_power_module_help_text(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    const gchar *help = pod_module_get_help(POD_MODULE(m));

    g_assert_nonnull(help);
    g_assert_true(strstr(help, "CONFIG") != NULL);
    g_assert_true(strstr(help, "CONSTRUCTOR") != NULL);
    g_assert_true(strstr(help, "EVENTS") != NULL);
    g_assert_true(strstr(help, "HANDLERS") != NULL);
    g_assert_true(strstr(help, "EXAMPLES") != NULL);
    g_assert_true(strstr(help, "NOTES") != NULL);
    g_assert_true(strstr(help, "on_battery_left") != NULL);
    g_assert_true(strstr(help, "change_power_profile") != NULL);

    g_object_unref(m);
}

static void
test_power_module_config_example(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    const gchar *cfg = pod_module_get_config_example(POD_MODULE(m));
    g_assert_nonnull(cfg);
    g_assert_true(strstr(cfg, "power:") != NULL);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Threshold crossing (pure helper)                                   */
/* ------------------------------------------------------------------ */

static void
test_power_module_threshold_basic(void)
{
    EventLog log;
    gulong   id;
    PodPowerModule *m = power_new_with_log(&log, &id);

    /* Discharge 30 -> 18 crosses 20 exactly once. */
    power_emit_battery_thresholds(m, 30, 18);
    g_assert_cmpuint(log_count(&log, "on_battery_left(20)"), ==, 1);

    /* 18 -> 15 does not include 20. */
    log_clear(&log);
    power_emit_battery_thresholds(m, 18, 15);
    g_assert_cmpuint(log_count(&log, "on_battery_left(20)"), ==, 0);
    g_assert_cmpuint(log_count(&log, "on_battery_left(15)"), ==, 1);

    /* Discharge through 20 again re-arms and fires once more. */
    log_clear(&log);
    power_emit_battery_thresholds(m, 30, 18);
    g_assert_cmpuint(log_count(&log, "on_battery_left(20)"), ==, 1);

    power_free_with_log(m, &log, id);
}

static void
test_power_module_threshold_exact_boundary(void)
{
    EventLog log;
    gulong   id;
    PodPowerModule *m = power_new_with_log(&log, &id);

    /* 21 -> 20: crossing onto the threshold fires it. */
    power_emit_battery_thresholds(m, 21, 20);
    g_assert_cmpuint(log_count(&log, "on_battery_left(20)"), ==, 1);

    /* 20 -> 19: already at/below 20, so 20 does NOT re-fire; 19 does. */
    log_clear(&log);
    power_emit_battery_thresholds(m, 20, 19);
    g_assert_cmpuint(log_count(&log, "on_battery_left(20)"), ==, 0);
    g_assert_cmpuint(log_count(&log, "on_battery_left(19)"), ==, 1);

    power_free_with_log(m, &log, id);
}

static void
test_power_module_threshold_no_emit_cases(void)
{
    EventLog log;
    gulong   id;
    PodPowerModule *m = power_new_with_log(&log, &id);

    /* Equal: no movement. */
    power_emit_battery_thresholds(m, 20, 20);
    g_assert_cmpuint(log.names->len, ==, 0);

    /* Upward (charging): never emits a threshold. */
    power_emit_battery_thresholds(m, 15, 80);
    g_assert_cmpuint(log.names->len, ==, 0);

    /* Unknown percentages (-1) are ignored. */
    power_emit_battery_thresholds(m, -1, 10);
    power_emit_battery_thresholds(m, 50, -1);
    g_assert_cmpuint(log.names->len, ==, 0);

    power_free_with_log(m, &log, id);
}

static void
test_power_module_threshold_large_drop(void)
{
    EventLog log;
    gulong   id;
    PodPowerModule *m = power_new_with_log(&log, &id);

    /* 100 -> 0 crosses every integer threshold from 99 down to 0 (100 of
     * them) exactly once each. */
    power_emit_battery_thresholds(m, 100, 0);
    g_assert_cmpuint(log.names->len, ==, 100);
    g_assert_cmpuint(log_count(&log, "on_battery_left(50)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_battery_left(99)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_battery_left(0)"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_battery_left(100)"), ==, 0);

    power_free_with_log(m, &log, id);
}

/* ------------------------------------------------------------------ */
/* State machine (power_apply_state)                                  */
/* ------------------------------------------------------------------ */

static void
test_power_module_baseline_no_emit(void)
{
    EventLog log;
    gulong   id;
    PodPowerModule *m = power_new_with_log(&log, &id);

    /* The very first observation captures a baseline and emits nothing,
     * even with emit=TRUE. */
    power_apply_state(m, 50, TRUE, POWER_STATE_DISCHARGING, -1,
                      FALSE, FALSE, FALSE, TRUE);
    g_assert_cmpuint(log.names->len, ==, 0);

    power_free_with_log(m, &log, id);
}

static void
test_power_module_emit_false_silent(void)
{
    EventLog log;
    gulong   id;
    PodPowerModule *m = power_new_with_log(&log, &id);

    power_apply_state(m, 90, FALSE, POWER_STATE_CHARGING, -1,
                      FALSE, FALSE, FALSE, FALSE);   /* baseline */
    log_clear(&log);

    /* emit=FALSE must never fire, even on a real transition. */
    power_apply_state(m, 40, TRUE, POWER_STATE_DISCHARGING, -1,
                      FALSE, FALSE, FALSE, FALSE);
    g_assert_cmpuint(log.names->len, ==, 0);

    power_free_with_log(m, &log, id);
}

static void
test_power_module_ac_battery_transition(void)
{
    EventLog log;
    gulong   id;
    PodPowerModule *m = power_new_with_log(&log, &id);

    /* Baseline: on AC, charging, 90%. */
    power_apply_state(m, 90, FALSE, POWER_STATE_CHARGING, -1,
                      FALSE, FALSE, FALSE, FALSE);

    /* Unplug -> on battery, discharging (same %, so no level event). */
    log_clear(&log);
    power_apply_state(m, 90, TRUE, POWER_STATE_DISCHARGING, -1,
                      FALSE, FALSE, FALSE, TRUE);
    g_assert_true(log_has(&log, "on_battery"));
    g_assert_true(log_has(&log, "on_discharging"));
    g_assert_false(log_has(&log, "on_ac"));
    g_assert_false(log_has(&log, "on_battery_level"));

    /* Replug -> on AC, charging again. */
    log_clear(&log);
    power_apply_state(m, 90, FALSE, POWER_STATE_CHARGING, -1,
                      FALSE, FALSE, FALSE, TRUE);
    g_assert_true(log_has(&log, "on_ac"));
    g_assert_true(log_has(&log, "on_charging"));
    g_assert_false(log_has(&log, "on_battery"));

    power_free_with_log(m, &log, id);
}

static void
test_power_module_full_transition(void)
{
    EventLog log;
    gulong   id;
    PodPowerModule *m = power_new_with_log(&log, &id);

    power_apply_state(m, 95, FALSE, POWER_STATE_CHARGING, -1,
                      FALSE, FALSE, FALSE, FALSE);    /* baseline */
    log_clear(&log);

    power_apply_state(m, 100, FALSE, POWER_STATE_FULL, -1,
                      FALSE, FALSE, FALSE, TRUE);
    g_assert_true(log_has(&log, "on_battery_full"));
    g_assert_true(log_has(&log, "on_battery_level"));   /* 95 -> 100 */

    power_free_with_log(m, &log, id);
}

static void
test_power_module_level_and_threshold(void)
{
    EventLog log;
    gulong   id;
    PodPowerModule *m = power_new_with_log(&log, &id);

    /* Baseline: on battery, discharging, 30%. */
    power_apply_state(m, 30, TRUE, POWER_STATE_DISCHARGING, -1,
                      FALSE, FALSE, FALSE, FALSE);
    log_clear(&log);

    /* Drop to 18% while discharging -> level event + the 20 threshold. */
    power_apply_state(m, 18, TRUE, POWER_STATE_DISCHARGING, -1,
                      FALSE, FALSE, FALSE, TRUE);
    g_assert_true(log_has(&log, "on_battery_level"));
    g_assert_cmpuint(log_count(&log, "on_battery_left(20)"), ==, 1);

    power_free_with_log(m, &log, id);
}

static void
test_power_module_threshold_gated_on_battery(void)
{
    EventLog log;
    gulong   id;
    PodPowerModule *m = power_new_with_log(&log, &id);

    /* Baseline: on AC, charging, 50%. */
    power_apply_state(m, 50, FALSE, POWER_STATE_CHARGING, -1,
                      FALSE, FALSE, FALSE, FALSE);
    log_clear(&log);

    /* Percentage drops while still on AC (e.g. a stats refresh): a level
     * event fires but NO threshold events, since we are not discharging. */
    power_apply_state(m, 40, FALSE, POWER_STATE_CHARGING, -1,
                      FALSE, FALSE, FALSE, TRUE);
    g_assert_true(log_has(&log, "on_battery_level"));
    g_assert_cmpuint(log_count(&log, "on_battery_left(45)"), ==, 0);

    power_free_with_log(m, &log, id);
}

static void
test_power_module_low_critical_edges(void)
{
    EventLog log;
    gulong   id;
    PodPowerModule *m = power_new_with_log(&log, &id);

    /* Baseline: on battery, 30% (low=10, critical=5 defaults). */
    power_apply_state(m, 30, TRUE, POWER_STATE_DISCHARGING, -1,
                      FALSE, FALSE, FALSE, FALSE);
    log_clear(&log);

    /* Cross the low threshold (8 <= 10). on_low fires, on_critical doesn't. */
    power_apply_state(m, 8, TRUE, POWER_STATE_DISCHARGING, -1,
                      FALSE, FALSE, FALSE, TRUE);
    g_assert_cmpuint(log_count(&log, "on_low"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_critical"), ==, 0);

    /* Cross critical (4 <= 5). on_critical fires once; on_low does NOT
     * re-fire (already armed). */
    log_clear(&log);
    power_apply_state(m, 4, TRUE, POWER_STATE_DISCHARGING, -1,
                      FALSE, FALSE, FALSE, TRUE);
    g_assert_cmpuint(log_count(&log, "on_critical"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_low"), ==, 0);

    /* Staying critical does not re-emit. */
    log_clear(&log);
    power_apply_state(m, 4, TRUE, POWER_STATE_DISCHARGING, -1,
                      FALSE, FALSE, FALSE, TRUE);
    g_assert_cmpuint(log_count(&log, "on_critical"), ==, 0);
    g_assert_cmpuint(log_count(&log, "on_low"), ==, 0);

    /* Recover onto AC: edges reset. Then drop low again -> on_low re-arms. */
    power_apply_state(m, 50, FALSE, POWER_STATE_CHARGING, -1,
                      FALSE, FALSE, FALSE, TRUE);
    log_clear(&log);
    power_apply_state(m, 9, TRUE, POWER_STATE_DISCHARGING, -1,
                      FALSE, FALSE, FALSE, TRUE);
    g_assert_cmpuint(log_count(&log, "on_low"), ==, 1);

    power_free_with_log(m, &log, id);
}

static void
test_power_module_low_via_upower_warning(void)
{
    EventLog log;
    gulong   id;
    PodPowerModule *m = power_new_with_log(&log, &id);

    /* Baseline: on battery, warning level "none" (1). */
    power_apply_state(m, 50, TRUE, POWER_STATE_DISCHARGING, 1,
                      FALSE, FALSE, FALSE, FALSE);
    log_clear(&log);

    /* UPower WarningLevel 3 = low (percent unchanged on purpose). */
    power_apply_state(m, 50, TRUE, POWER_STATE_DISCHARGING, 3,
                      FALSE, FALSE, FALSE, TRUE);
    g_assert_cmpuint(log_count(&log, "on_low"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_critical"), ==, 0);

    /* WarningLevel 4 = critical. */
    log_clear(&log);
    power_apply_state(m, 50, TRUE, POWER_STATE_DISCHARGING, 4,
                      FALSE, FALSE, FALSE, TRUE);
    g_assert_cmpuint(log_count(&log, "on_critical"), ==, 1);

    power_free_with_log(m, &log, id);
}

static void
test_power_module_ups_transitions(void)
{
    EventLog log;
    gulong   id;
    PodPowerModule *m = power_new_with_log(&log, &id);

    /* Baseline: UPS present, online (not on its battery). */
    power_apply_state(m, 100, FALSE, POWER_STATE_FULL, -1,
                      TRUE, FALSE, FALSE, FALSE);
    log_clear(&log);

    /* Utility power lost -> UPS on its battery. */
    power_apply_state(m, 100, FALSE, POWER_STATE_FULL, -1,
                      TRUE, TRUE, FALSE, TRUE);
    g_assert_cmpuint(log_count(&log, "on_ups_battery"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_ups_online"), ==, 0);

    /* UPS battery low -> on_ups_low (once). */
    log_clear(&log);
    power_apply_state(m, 100, FALSE, POWER_STATE_FULL, -1,
                      TRUE, TRUE, TRUE, TRUE);
    g_assert_cmpuint(log_count(&log, "on_ups_low"), ==, 1);

    /* Still low, no change -> no repeat. */
    log_clear(&log);
    power_apply_state(m, 100, FALSE, POWER_STATE_FULL, -1,
                      TRUE, TRUE, TRUE, TRUE);
    g_assert_cmpuint(log_count(&log, "on_ups_low"), ==, 0);

    /* Utility restored -> on_ups_online. */
    log_clear(&log);
    power_apply_state(m, 100, FALSE, POWER_STATE_FULL, -1,
                      TRUE, FALSE, FALSE, TRUE);
    g_assert_cmpuint(log_count(&log, "on_ups_online"), ==, 1);

    power_free_with_log(m, &log, id);
}

/* ------------------------------------------------------------------ */
/* Power-profile change emission                                      */
/* ------------------------------------------------------------------ */

static GVariant *
make_ppd_changed(const gchar *key, const gchar *value)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", key, g_variant_new_string(value));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

static void
test_power_module_profile_change(void)
{
    EventLog log;
    gulong   id;
    PodPowerModule *m = power_new_with_log(&log, &id);
    GVariant *changed;

    m->profile = g_strdup("balanced");

    changed = make_ppd_changed("ActiveProfile", "power-saver");
    power_on_ppd_changed(NULL, changed, NULL, m);
    g_variant_unref(changed);

    g_assert_cmpuint(log_count(&log, "on_profile_changed"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_profile_changed(power-saver)"), ==, 1);
    g_assert_cmpstr(m->profile, ==, "power-saver");

    /* The same profile reported again must not re-fire. */
    log_clear(&log);
    changed = make_ppd_changed("ActiveProfile", "power-saver");
    power_on_ppd_changed(NULL, changed, NULL, m);
    g_variant_unref(changed);
    g_assert_cmpuint(log.names->len, ==, 0);

    /* A property change that is not ActiveProfile is ignored. */
    log_clear(&log);
    changed = make_ppd_changed("PerformanceDegraded", "lap-detected");
    power_on_ppd_changed(NULL, changed, NULL, m);
    g_variant_unref(changed);
    g_assert_cmpuint(log.names->len, ==, 0);

    power_free_with_log(m, &log, id);
}

/* ------------------------------------------------------------------ */
/* Handler dispatch                                                   */
/* ------------------------------------------------------------------ */

static void
test_power_module_invalid_profile(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    GVariant *params = g_variant_ref_sink(g_variant_new("(s)", "turbo"));
    gboolean ret;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*invalid power profile*");
    ret = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "change_power_profile", NULL, params, NULL);
    g_test_assert_expected_messages();

    g_assert_false(ret);

    g_variant_unref(params);
    g_object_unref(m);
}

static void
test_power_module_empty_profile(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    gboolean ret;

    /* No argument at all -> warns and fails (no daemon call attempted). */
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*requires a profile name*");
    ret = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "change_power_profile", NULL, NULL, NULL);
    g_test_assert_expected_messages();

    g_assert_false(ret);

    g_object_unref(m);
}

static void
test_power_module_unknown_handler(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    gboolean ret;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*");
    ret = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "nonexistent", NULL, NULL, NULL);
    g_test_assert_expected_messages();

    g_assert_false(ret);

    g_object_unref(m);
}

static void
test_power_module_get_status(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    GVariant *result = NULL;
    gboolean ret;
    const gchar *state = NULL;
    const gchar *on_battery = NULL;
    const gchar *on_ac = NULL;

    ret = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "get_status", NULL, NULL, &result);

    g_assert_true(ret);
    g_assert_nonnull(result);
    g_assert_true(g_variant_lookup(result, "state", "&s", &state));
    g_assert_nonnull(state);
    g_assert_true(g_variant_lookup(result, "on_battery", "&s", &on_battery));
    g_assert_true(g_variant_lookup(result, "on_ac", "&s", &on_ac));
    /* on_battery and on_ac are always opposite. */
    g_assert_cmpstr(on_battery, !=, on_ac);

    g_variant_unref(result);

    /* get_battery is an alias and returns the same shape. */
    result = NULL;
    ret = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "get_battery", NULL, NULL, &result);
    g_assert_true(ret);
    g_assert_nonnull(result);
    g_assert_true(g_variant_lookup(result, "state", "&s", &state));
    g_variant_unref(result);

    g_object_unref(m);
}

static void
test_power_module_get_power_profile(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    GVariant *result = NULL;
    gboolean ret;
    const gchar *profile = NULL;

    /* Without a running daemon this still succeeds, returning empty fields. */
    ret = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "get_power_profile", NULL, NULL, &result);
    g_assert_true(ret);
    g_assert_nonnull(result);
    g_assert_true(g_variant_lookup(result, "profile", "&s", &profile));
    g_assert_nonnull(profile);

    g_variant_unref(result);
    g_object_unref(m);
}

static void
test_power_module_build_status_keys(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    GVariant *status = pod_power_build_status(m);
    GVariant *v;

    g_assert_nonnull(status);
    g_assert_true(g_variant_is_of_type(status, G_VARIANT_TYPE("a{sv}")));

    v = g_variant_lookup_value(status, "state", NULL);
    g_assert_nonnull(v);
    g_variant_unref(v);
    v = g_variant_lookup_value(status, "on_battery", NULL);
    g_assert_nonnull(v);
    g_variant_unref(v);
    v = g_variant_lookup_value(status, "on_ac", NULL);
    g_assert_nonnull(v);
    g_variant_unref(v);
    v = g_variant_lookup_value(status, "profile", NULL);
    g_assert_nonnull(v);
    g_variant_unref(v);
    v = g_variant_lookup_value(status, "power_source", NULL);
    g_assert_nonnull(v);
    g_variant_unref(v);
    v = g_variant_lookup_value(status, "watts", NULL);
    g_assert_nonnull(v);
    g_variant_unref(v);

    g_variant_unref(status);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Power source classification (USB-C PD vs mains vs battery)         */
/* ------------------------------------------------------------------ */

static void
test_power_module_classify_source(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    const gchar *src;
    gint watts = 999;

    /* On battery the source is always "battery" with no input wattage. */
    src = pod_power_classify_source(m, TRUE, &watts);
    g_assert_cmpstr(src, ==, POWER_SOURCE_BATTERY);
    g_assert_cmpint(watts, ==, 0);

    /* On external power it returns one of the known external classes
     * (depends on the host: usb_pd / usb / mains / unknown). */
    watts = -1;
    src = pod_power_classify_source(m, FALSE, &watts);
    g_assert_nonnull(src);
    g_assert_cmpstr(src, !=, POWER_SOURCE_BATTERY);
    g_assert_true(watts >= 0);

    g_object_unref(m);
}

static void
test_power_module_source_in_payload(void)
{
    EventCapture cap = { "on_battery", NULL };
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    gulong id = g_signal_connect(m, "event-fired",
                                 G_CALLBACK(on_event_capture), &cap);
    const gchar *ps = NULL;
    gint watts = -1;

    /* Baseline on external power, then unplug -> on_battery fires. */
    power_apply_state(m, 50, FALSE, POWER_STATE_CHARGING, -1,
                      FALSE, FALSE, FALSE, FALSE);
    power_apply_state(m, 50, TRUE, POWER_STATE_DISCHARGING, -1,
                      FALSE, FALSE, FALSE, TRUE);

    g_assert_nonnull(cap.data);
    g_assert_true(g_variant_lookup(cap.data, "power_source", "&s", &ps));
    g_assert_cmpstr(ps, ==, POWER_SOURCE_BATTERY);    /* now on battery */
    g_assert_true(g_variant_lookup(cap.data, "watts", "i", &watts));
    g_assert_cmpint(watts, ==, 0);

    g_variant_unref(cap.data);
    g_signal_handler_disconnect(m, id);
    g_object_unref(m);
}

static void
test_power_module_source_changed_event(void)
{
    EventLog log;
    gulong   id;
    PodPowerModule *m = power_new_with_log(&log, &id);

    /* Baseline on external power (classify reads the host). */
    power_apply_state(m, 50, FALSE, POWER_STATE_CHARGING, -1,
                      FALSE, FALSE, FALSE, FALSE);
    log_clear(&log);

    /* battery<->external always changes the source class, so the dedicated
     * source-changed event fires alongside on_battery / on_ac. */
    power_apply_state(m, 50, TRUE, POWER_STATE_DISCHARGING, -1,
                      FALSE, FALSE, FALSE, TRUE);
    g_assert_cmpuint(log_count(&log, "on_battery"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_power_source_changed"), ==, 1);

    /* Staying on battery (no source-type change) does not re-fire it. */
    log_clear(&log);
    power_apply_state(m, 45, TRUE, POWER_STATE_DISCHARGING, -1,
                      FALSE, FALSE, FALSE, TRUE);
    g_assert_cmpuint(log_count(&log, "on_power_source_changed"), ==, 0);

    /* Back to external power changes it again. */
    log_clear(&log);
    power_apply_state(m, 60, FALSE, POWER_STATE_CHARGING, -1,
                      FALSE, FALSE, FALSE, TRUE);
    g_assert_cmpuint(log_count(&log, "on_ac"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_power_source_changed"), ==, 1);

    power_free_with_log(m, &log, id);
}

/* ------------------------------------------------------------------ */
/* Initial-state emission (on_ac / on_battery at startup)             */
/* ------------------------------------------------------------------ */

static void
test_power_module_initial_emit_battery(void)
{
    EventLog log;
    gulong   id;
    PodPowerModule *m = power_new_with_log(&log, &id);

    /* Simulate a captured baseline on battery, then run the startup idle. */
    m->monitoring = TRUE;
    m->have_state = TRUE;
    m->on_battery = TRUE;

    power_emit_initial_cb(m);

    g_assert_cmpuint(log_count(&log, "on_battery"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_ac"), ==, 0);

    power_free_with_log(m, &log, id);
}

static void
test_power_module_initial_emit_ac(void)
{
    EventLog log;
    gulong   id;
    PodPowerModule *m = power_new_with_log(&log, &id);

    m->monitoring = TRUE;
    m->have_state = TRUE;
    m->on_battery = FALSE;

    power_emit_initial_cb(m);

    g_assert_cmpuint(log_count(&log, "on_ac"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_battery"), ==, 0);

    power_free_with_log(m, &log, id);
}

static void
test_power_module_initial_emit_guards(void)
{
    EventLog log;
    gulong   id;
    PodPowerModule *m = power_new_with_log(&log, &id);

    /* No baseline captured -> nothing fires even though monitoring is on. */
    m->monitoring = TRUE;
    m->have_state = FALSE;
    power_emit_initial_cb(m);
    g_assert_cmpuint(log.names->len, ==, 0);

    /* Not monitoring (e.g. stopped before the idle ran) -> nothing fires. */
    m->monitoring = FALSE;
    m->have_state = TRUE;
    power_emit_initial_cb(m);
    g_assert_cmpuint(log.names->len, ==, 0);

    power_free_with_log(m, &log, id);
}

static void
test_power_module_initial_field_marker(void)
{
    EventCapture cap = { "on_battery", NULL };
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    gulong id = g_signal_connect(m, "event-fired",
                                 G_CALLBACK(on_event_capture), &cap);
    const gchar *initial = NULL;

    /* The startup emit carries initial="true". */
    m->monitoring = TRUE;
    m->have_state = TRUE;
    m->on_battery = TRUE;
    power_emit_initial_cb(m);

    g_assert_nonnull(cap.data);
    g_assert_true(g_variant_lookup(cap.data, "initial", "&s", &initial));
    g_assert_cmpstr(initial, ==, "true");

    g_variant_unref(cap.data);
    g_signal_handler_disconnect(m, id);
    g_object_unref(m);
}

static void
test_power_module_transition_not_initial(void)
{
    EventCapture cap = { "on_battery", NULL };
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    gulong id = g_signal_connect(m, "event-fired",
                                 G_CALLBACK(on_event_capture), &cap);
    const gchar *initial = NULL;

    /* A real AC->battery transition carries initial="false". */
    power_apply_state(m, 50, FALSE, POWER_STATE_CHARGING, -1,
                      FALSE, FALSE, FALSE, FALSE);   /* baseline */
    power_apply_state(m, 50, TRUE, POWER_STATE_DISCHARGING, -1,
                      FALSE, FALSE, FALSE, TRUE);     /* unplug */

    g_assert_nonnull(cap.data);
    g_assert_true(g_variant_lookup(cap.data, "initial", "&s", &initial));
    g_assert_cmpstr(initial, ==, "false");

    g_variant_unref(cap.data);
    g_signal_handler_disconnect(m, id);
    g_object_unref(m);
}

static void
test_power_module_start_schedules_initial(void)
{
    EventLog log;
    gulong   id;
    PodPowerModule *m = power_new_with_log(&log, &id);
    GMainContext *ctx = g_main_context_new();

    /* start() always schedules the one-shot initial-state idle. */
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), ctx, NULL));
    g_assert_nonnull(m->initial_source);

    /* Drain the context so the idle dispatches. Whether on_ac or on_battery
     * fires (and whether anything fires at all) depends on the host's power
     * state, so only assert the invariant: at most one of the two, and the
     * idle clears its own source handle after running. */
    while (g_main_context_iteration(ctx, FALSE))
        ;

    g_assert_null(m->initial_source);
    g_assert_cmpuint(log_count(&log, "on_ac") + log_count(&log, "on_battery"),
                     <=, 1);
    if (m->have_state)
        g_assert_cmpuint(log_count(&log, "on_ac") +
                         log_count(&log, "on_battery"), ==, 1);

    pod_event_source_stop(POD_EVENT_SOURCE(m));

    power_free_with_log(m, &log, id);

    /*
     * The D-Bus proxies made at start belong to ctx, since
     * pod_event_source_start() pushes the context it is given (VENTURE
     * #896); dropping them queues their teardown there. Iterate it before
     * letting it go.
     */
    while (g_main_context_iteration(ctx, FALSE))
        ;
    g_main_context_unref(ctx);
}

static void
test_power_module_stop_cancels_initial(void)
{
    EventLog log;
    gulong   id;
    PodPowerModule *m = power_new_with_log(&log, &id);
    GMainContext *ctx = g_main_context_new();

    /* Stopping before the idle runs must cancel it: no startup event fires. */
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), ctx, NULL));
    g_assert_nonnull(m->initial_source);

    pod_event_source_stop(POD_EVENT_SOURCE(m));
    g_assert_null(m->initial_source);

    while (g_main_context_iteration(ctx, FALSE))
        ;
    g_assert_cmpuint(log_count(&log, "on_ac"), ==, 0);
    g_assert_cmpuint(log_count(&log, "on_battery"), ==, 0);

    power_free_with_log(m, &log, id);

    /*
     * The D-Bus proxies made at start belong to ctx, since
     * pod_event_source_start() pushes the context it is given (VENTURE
     * #896); dropping them queues their teardown there. Iterate it before
     * letting it go.
     */
    while (g_main_context_iteration(ctx, FALSE))
        ;
    g_main_context_unref(ctx);
}

/* ------------------------------------------------------------------ */
/* sysfs read (environment-tolerant)                                  */
/* ------------------------------------------------------------------ */

static void
test_power_module_read_sysfs_sane(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    gint     percent = -2;
    gboolean on_battery = FALSE;
    gchar   *pstate = NULL;
    gboolean ups_present = FALSE;
    gboolean ups_on_battery = FALSE;

    if (pod_power_read_sysfs(m, &percent, &on_battery, &pstate,
                             &ups_present, &ups_on_battery))
    {
        /* When the read succeeds, the outputs must be well-formed. */
        g_assert_nonnull(pstate);
        g_assert_true(percent == -1 || (percent >= 0 && percent <= 100));
    }

    g_free(pstate);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Lifecycle                                                          */
/* ------------------------------------------------------------------ */

static void
test_power_module_activate(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    g_assert_true(pod_module_activate(POD_MODULE(m)));
    g_object_unref(m);
}

static void
test_power_module_deactivate_idle(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    /* Deactivating a module that never started must be safe. */
    pod_module_deactivate(POD_MODULE(m));
    g_object_unref(m);
}

static void
test_power_module_unref(void)
{
    PodPowerModule *m = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    g_assert_nonnull(m);
    g_object_unref(m);
}

static void
test_power_module_multiple_instances(void)
{
    PodPowerModule *a = g_object_new(POD_TYPE_POWER_MODULE, NULL);
    PodPowerModule *b = g_object_new(POD_TYPE_POWER_MODULE, NULL);

    g_assert_true((gpointer)a != (gpointer)b);
    g_assert_true(G_OBJECT_TYPE(a) == G_OBJECT_TYPE(b));

    g_object_unref(a);
    g_object_unref(b);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/power-module/type-registration",
                    test_power_module_type_registration);
    g_test_add_func("/power-module/type-macro",
                    test_power_module_type_macro);
    g_test_add_func("/power-module/register",
                    test_power_module_register);
    g_test_add_func("/power-module/parent-type",
                    test_power_module_parent_type);
    g_test_add_func("/power-module/implements-interfaces",
                    test_power_module_implements_interfaces);
    g_test_add_func("/power-module/get-name",
                    test_power_module_get_name);
    g_test_add_func("/power-module/get-description",
                    test_power_module_get_description);

    g_test_add_func("/power-module/supported-events",
                    test_power_module_supported_events);
    g_test_add_func("/power-module/event-kind",
                    test_power_module_event_kind);
    g_test_add_func("/power-module/event-data-fields",
                    test_power_module_event_data_fields);

    g_test_add_func("/power-module/supported-handlers",
                    test_power_module_supported_handlers);
    g_test_add_func("/power-module/kbd-emit",
                    test_power_module_kbd_emit);
    g_test_add_func("/power-module/get-kbd-backlight",
                    test_power_module_get_kbd_backlight);
    g_test_add_func("/power-module/set-kbd-backlight-no-arg",
                    test_power_module_set_kbd_backlight_no_arg);
    g_test_add_func("/power-module/handler-params/profile",
                    test_power_module_handler_params_profile);
    g_test_add_func("/power-module/handler-return-fields",
                    test_power_module_handler_return_fields);

    g_test_add_func("/power-module/constructor-params",
                    test_power_module_constructor_params);
    g_test_add_func("/power-module/create-instance/default",
                    test_power_module_create_instance_default);
    g_test_add_func("/power-module/create-instance/arg",
                    test_power_module_create_instance_arg);
    g_test_add_func("/power-module/create-instance/bad-arg",
                    test_power_module_create_instance_bad_arg);

    g_test_add_func("/power-module/help-text",
                    test_power_module_help_text);
    g_test_add_func("/power-module/config-example",
                    test_power_module_config_example);

    g_test_add_func("/power-module/threshold/basic",
                    test_power_module_threshold_basic);
    g_test_add_func("/power-module/threshold/exact-boundary",
                    test_power_module_threshold_exact_boundary);
    g_test_add_func("/power-module/threshold/no-emit",
                    test_power_module_threshold_no_emit_cases);
    g_test_add_func("/power-module/threshold/large-drop",
                    test_power_module_threshold_large_drop);

    g_test_add_func("/power-module/state/baseline-no-emit",
                    test_power_module_baseline_no_emit);
    g_test_add_func("/power-module/state/emit-false-silent",
                    test_power_module_emit_false_silent);
    g_test_add_func("/power-module/state/ac-battery",
                    test_power_module_ac_battery_transition);
    g_test_add_func("/power-module/state/full",
                    test_power_module_full_transition);
    g_test_add_func("/power-module/state/level-and-threshold",
                    test_power_module_level_and_threshold);
    g_test_add_func("/power-module/state/threshold-gated",
                    test_power_module_threshold_gated_on_battery);
    g_test_add_func("/power-module/state/low-critical-edges",
                    test_power_module_low_critical_edges);
    g_test_add_func("/power-module/state/low-via-upower-warning",
                    test_power_module_low_via_upower_warning);
    g_test_add_func("/power-module/state/ups-transitions",
                    test_power_module_ups_transitions);

    g_test_add_func("/power-module/profile-change",
                    test_power_module_profile_change);

    g_test_add_func("/power-module/invalid-profile",
                    test_power_module_invalid_profile);
    g_test_add_func("/power-module/empty-profile",
                    test_power_module_empty_profile);
    g_test_add_func("/power-module/unknown-handler",
                    test_power_module_unknown_handler);
    g_test_add_func("/power-module/get-status",
                    test_power_module_get_status);
    g_test_add_func("/power-module/get-power-profile",
                    test_power_module_get_power_profile);
    g_test_add_func("/power-module/build-status-keys",
                    test_power_module_build_status_keys);
    g_test_add_func("/power-module/classify-source",
                    test_power_module_classify_source);
    g_test_add_func("/power-module/source-in-payload",
                    test_power_module_source_in_payload);
    g_test_add_func("/power-module/source-changed-event",
                    test_power_module_source_changed_event);

    g_test_add_func("/power-module/initial/emit-battery",
                    test_power_module_initial_emit_battery);
    g_test_add_func("/power-module/initial/emit-ac",
                    test_power_module_initial_emit_ac);
    g_test_add_func("/power-module/initial/guards",
                    test_power_module_initial_emit_guards);
    g_test_add_func("/power-module/initial/field-marker",
                    test_power_module_initial_field_marker);
    g_test_add_func("/power-module/initial/transition-not-initial",
                    test_power_module_transition_not_initial);
    g_test_add_func("/power-module/initial/start-schedules",
                    test_power_module_start_schedules_initial);
    g_test_add_func("/power-module/initial/stop-cancels",
                    test_power_module_stop_cancels_initial);

    g_test_add_func("/power-module/read-sysfs-sane",
                    test_power_module_read_sysfs_sane);

    g_test_add_func("/power-module/activate",
                    test_power_module_activate);
    g_test_add_func("/power-module/deactivate-idle",
                    test_power_module_deactivate_idle);
    g_test_add_func("/power-module/unref",
                    test_power_module_unref);
    g_test_add_func("/power-module/multiple-instances",
                    test_power_module_multiple_instances);

    return g_test_run();
}
