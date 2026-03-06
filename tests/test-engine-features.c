/*
 * test-engine-features.c - Tests for engine production features
 *
 * Tests GObject signals/properties, health tracking, context injection,
 * state persistence, and execution tracing.
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>
#include <glib/gstdio.h>

/* ------------------------------------------------------------------ */
/* PodPod health tracking                                              */
/* ------------------------------------------------------------------ */

static void
test_pod_health_initial(void)
{
    PodPod *pod;

    pod = pod_pod_new("test", "mod", "new", NULL);
    g_assert_cmpint(pod_pod_get_health(pod), ==, POD_POD_HEALTH_HEALTHY);
    g_assert_cmpuint(pod_pod_get_consecutive_failures(pod), ==, 0);
    g_assert_cmpuint(pod_pod_get_events_dispatched(pod), ==, 0);

    g_object_unref(pod);
}

static void
test_pod_health_record_success(void)
{
    PodPod *pod;

    pod = pod_pod_new("test", "mod", "new", NULL);

    pod_pod_record_success(pod);
    g_assert_cmpint(pod_pod_get_health(pod), ==, POD_POD_HEALTH_HEALTHY);
    g_assert_cmpuint(pod_pod_get_consecutive_failures(pod), ==, 0);

    g_object_unref(pod);
}

static void
test_pod_health_degraded(void)
{
    PodPod *pod;

    pod = pod_pod_new("test", "mod", "new", NULL);

    /* First failure should degrade */
    pod_pod_record_failure(pod, 5);
    g_assert_cmpint(pod_pod_get_health(pod), ==, POD_POD_HEALTH_DEGRADED);
    g_assert_cmpuint(pod_pod_get_consecutive_failures(pod), ==, 1);

    g_object_unref(pod);
}

static void
test_pod_health_failed(void)
{
    PodPod *pod;
    guint   i;

    pod = pod_pod_new("test", "mod", "new", NULL);

    /* 5 consecutive failures with threshold 5 → FAILED */
    for (i = 0; i < 5; i++)
        pod_pod_record_failure(pod, 5);

    g_assert_cmpint(pod_pod_get_health(pod), ==, POD_POD_HEALTH_FAILED);
    g_assert_cmpuint(pod_pod_get_consecutive_failures(pod), ==, 5);

    g_object_unref(pod);
}

static void
test_pod_health_recovery_on_success(void)
{
    PodPod *pod;

    pod = pod_pod_new("test", "mod", "new", NULL);

    /* Get to DEGRADED state */
    pod_pod_record_failure(pod, 5);
    g_assert_cmpint(pod_pod_get_health(pod), ==, POD_POD_HEALTH_DEGRADED);

    /* Success should recover to HEALTHY */
    pod_pod_record_success(pod);
    g_assert_cmpint(pod_pod_get_health(pod), ==, POD_POD_HEALTH_HEALTHY);
    g_assert_cmpuint(pod_pod_get_consecutive_failures(pod), ==, 0);

    g_object_unref(pod);
}

static void
test_pod_health_set_recovering(void)
{
    PodPod *pod;
    guint   i;

    pod = pod_pod_new("test", "mod", "new", NULL);

    /* Reach FAILED */
    for (i = 0; i < 5; i++)
        pod_pod_record_failure(pod, 5);
    g_assert_cmpint(pod_pod_get_health(pod), ==, POD_POD_HEALTH_FAILED);

    /* Simulate recovery timer setting RECOVERING */
    pod_pod_set_health(pod, POD_POD_HEALTH_RECOVERING);
    g_assert_cmpint(pod_pod_get_health(pod), ==, POD_POD_HEALTH_RECOVERING);

    /* Success from RECOVERING → HEALTHY */
    pod_pod_record_success(pod);
    g_assert_cmpint(pod_pod_get_health(pod), ==, POD_POD_HEALTH_HEALTHY);

    g_object_unref(pod);
}

/* ------------------------------------------------------------------ */
/* PodPod health-changed signal                                        */
/* ------------------------------------------------------------------ */

typedef struct
{
    PodPodHealth old_health;
    PodPodHealth new_health;
    guint        call_count;
} HealthChangedData;

static void
on_health_changed(PodPod       *pod,
                  PodPodHealth  old_h,
                  PodPodHealth  new_h,
                  gpointer      user_data)
{
    HealthChangedData *data = user_data;

    data->old_health = old_h;
    data->new_health = new_h;
    data->call_count++;
}

static void
test_pod_health_changed_signal(void)
{
    PodPod            *pod;
    HealthChangedData  data = { 0, 0, 0 };

    pod = pod_pod_new("test", "mod", "new", NULL);
    g_signal_connect(pod, "health-changed",
                     G_CALLBACK(on_health_changed), &data);

    /* Trigger HEALTHY → DEGRADED */
    pod_pod_record_failure(pod, 5);
    g_assert_cmpuint(data.call_count, ==, 1);
    g_assert_cmpint(data.old_health, ==, POD_POD_HEALTH_HEALTHY);
    g_assert_cmpint(data.new_health, ==, POD_POD_HEALTH_DEGRADED);

    /* DEGRADED → HEALTHY on success */
    pod_pod_record_success(pod);
    g_assert_cmpuint(data.call_count, ==, 2);
    g_assert_cmpint(data.old_health, ==, POD_POD_HEALTH_DEGRADED);
    g_assert_cmpint(data.new_health, ==, POD_POD_HEALTH_HEALTHY);

    g_object_unref(pod);
}

static void
test_pod_health_no_signal_on_same_state(void)
{
    PodPod            *pod;
    HealthChangedData  data = { 0, 0, 0 };

    pod = pod_pod_new("test", "mod", "new", NULL);
    g_signal_connect(pod, "health-changed",
                     G_CALLBACK(on_health_changed), &data);

    /* Setting same health state should not emit signal */
    pod_pod_set_health(pod, POD_POD_HEALTH_HEALTHY);
    g_assert_cmpuint(data.call_count, ==, 0);

    /* Success while already healthy should not emit signal */
    pod_pod_record_success(pod);
    g_assert_cmpuint(data.call_count, ==, 0);

    g_object_unref(pod);
}

/* ------------------------------------------------------------------ */
/* PodPod events_dispatched counter                                    */
/* ------------------------------------------------------------------ */

static void
test_pod_events_dispatched(void)
{
    PodPod *pod;

    pod = pod_pod_new("test", "mod", "new", NULL);
    g_assert_cmpuint(pod_pod_get_events_dispatched(pod), ==, 0);

    pod_pod_increment_events_dispatched(pod);
    g_assert_cmpuint(pod_pod_get_events_dispatched(pod), ==, 1);

    pod_pod_increment_events_dispatched(pod);
    pod_pod_increment_events_dispatched(pod);
    g_assert_cmpuint(pod_pod_get_events_dispatched(pod), ==, 3);

    g_object_unref(pod);
}

/* ------------------------------------------------------------------ */
/* PodPod GObject properties                                           */
/* ------------------------------------------------------------------ */

static void
test_pod_health_property(void)
{
    PodPod *pod;
    GValue  value = G_VALUE_INIT;

    pod = pod_pod_new("test", "mod", "new", NULL);

    g_object_get_property(G_OBJECT(pod), "health", &value);
    g_assert_cmpint(g_value_get_enum(&value), ==, POD_POD_HEALTH_HEALTHY);
    g_value_unset(&value);

    pod_pod_record_failure(pod, 5);
    g_object_get_property(G_OBJECT(pod), "health", &value);
    g_assert_cmpint(g_value_get_enum(&value), ==, POD_POD_HEALTH_DEGRADED);
    g_value_unset(&value);

    g_object_unref(pod);
}

static void
test_pod_events_dispatched_property(void)
{
    PodPod *pod;
    GValue  value = G_VALUE_INIT;

    pod = pod_pod_new("test", "mod", "new", NULL);

    g_object_get_property(G_OBJECT(pod), "events-dispatched", &value);
    g_assert_cmpuint(g_value_get_uint64(&value), ==, 0);
    g_value_unset(&value);

    pod_pod_increment_events_dispatched(pod);
    g_object_get_property(G_OBJECT(pod), "events-dispatched", &value);
    g_assert_cmpuint(g_value_get_uint64(&value), ==, 1);
    g_value_unset(&value);

    g_object_unref(pod);
}

/* ------------------------------------------------------------------ */
/* Engine context injection                                            */
/* ------------------------------------------------------------------ */

static void
test_engine_context_null_initially(void)
{
    PodEngine *engine;

    engine = pod_engine_new();
    g_assert_null(pod_engine_get_context(engine));
    g_object_unref(engine);
}

static void
test_engine_context_set_get(void)
{
    PodEngine *engine;
    GVariant  *ctx;
    GVariant  *result;

    engine = pod_engine_new();

    ctx = g_variant_new_parsed("{'app_name': <'test'>, 'version': <'1.0'>}");
    pod_engine_set_context(engine, ctx);

    result = pod_engine_get_context(engine);
    g_assert_nonnull(result);
    g_assert_true(g_variant_is_of_type(result, G_VARIANT_TYPE_VARDICT));

    {
        const gchar *app_name = NULL;

        g_variant_lookup(result, "app_name", "&s", &app_name);
        g_assert_cmpstr(app_name, ==, "test");
    }

    g_object_unref(engine);
}

static void
test_engine_context_clear(void)
{
    PodEngine *engine;
    GVariant  *ctx;

    engine = pod_engine_new();

    ctx = g_variant_new_parsed("{'key': <'val'>}");
    pod_engine_set_context(engine, ctx);
    g_assert_nonnull(pod_engine_get_context(engine));

    pod_engine_set_context(engine, NULL);
    g_assert_null(pod_engine_get_context(engine));

    g_object_unref(engine);
}

static void
test_engine_context_replace(void)
{
    PodEngine *engine;
    GVariant  *ctx1;
    GVariant  *ctx2;
    GVariant  *result;

    engine = pod_engine_new();

    ctx1 = g_variant_new_parsed("{'a': <'1'>}");
    pod_engine_set_context(engine, ctx1);

    ctx2 = g_variant_new_parsed("{'b': <'2'>}");
    pod_engine_set_context(engine, ctx2);

    result = pod_engine_get_context(engine);
    g_assert_nonnull(result);

    {
        const gchar *val = NULL;

        /* Old key should be gone */
        g_assert_false(g_variant_lookup(result, "a", "&s", &val));
        /* New key should be present */
        g_assert_true(g_variant_lookup(result, "b", "&s", &val));
        g_assert_cmpstr(val, ==, "2");
    }

    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Engine pod-count property                                           */
/* ------------------------------------------------------------------ */

static void
test_engine_pod_count_property(void)
{
    PodEngine *engine;
    GValue     value = G_VALUE_INIT;
    GError    *error = NULL;

    engine = pod_engine_new();

    g_object_get_property(G_OBJECT(engine), "pod-count", &value);
    g_assert_cmpuint(g_value_get_uint(&value), ==, 0);
    g_value_unset(&value);

    /* Parse DSL to create some pods */
    (void)pod_engine_parse_dsl(engine,
        "pod a = mod_a->new();\npod b = mod_b->new();\n",
        &error);
    if (error != NULL)
        g_error_free(error);

    g_object_get_property(G_OBJECT(engine), "pod-count", &value);
    g_assert_cmpuint(g_value_get_uint(&value), ==, 2);
    g_value_unset(&value);

    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Engine stats                                                        */
/* ------------------------------------------------------------------ */

static void
test_engine_stats_initial(void)
{
    PodEngine          *engine;
    const PodEngineStats *stats;

    engine = pod_engine_new();
    stats = pod_engine_get_stats(engine);
    g_assert_nonnull(stats);
    g_assert_cmpuint(stats->events_dispatched, ==, 0);
    g_assert_cmpuint(stats->handler_duration_total_us, ==, 0);

    g_object_unref(engine);
}

static void
test_engine_stats_reset(void)
{
    PodEngine          *engine;
    const PodEngineStats *stats;

    engine = pod_engine_new();
    stats = pod_engine_get_stats(engine);

    /* Stats should be zero initially */
    g_assert_cmpuint(stats->events_dispatched, ==, 0);

    /* Reset should work even when already zero */
    pod_engine_reset_stats(engine);
    stats = pod_engine_get_stats(engine);
    g_assert_cmpuint(stats->events_dispatched, ==, 0);

    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Config defaults for new features                                    */
/* ------------------------------------------------------------------ */

static void
test_config_defaults(void)
{
    PodEngine *engine;
    PodConfig *config;

    engine = pod_engine_new();
    config = pod_engine_get_config(engine);

    g_assert_false(pod_config_get_tracing_enabled(config));
    g_assert_false(pod_config_get_state_persistence_enabled(config));
    g_assert_cmpstr(pod_config_get_state_persistence_path(config), ==,
                    "/var/lib/podomation/state.json");
    g_assert_cmpuint(pod_config_get_pod_failure_threshold(config), ==, 5);
    g_assert_cmpuint(pod_config_get_pod_recovery_interval_seconds(config),
                     ==, 60);

    g_object_unref(engine);
}

static void
test_config_setters(void)
{
    PodEngine *engine;
    PodConfig *config;

    engine = pod_engine_new();
    config = pod_engine_get_config(engine);

    pod_config_set_tracing_enabled(config, TRUE);
    g_assert_true(pod_config_get_tracing_enabled(config));

    pod_config_set_state_persistence_enabled(config, TRUE);
    g_assert_true(pod_config_get_state_persistence_enabled(config));

    pod_config_set_state_persistence_path(config, "/tmp/test.json");
    g_assert_cmpstr(pod_config_get_state_persistence_path(config), ==,
                    "/tmp/test.json");

    pod_config_set_pod_failure_threshold(config, 10);
    g_assert_cmpuint(pod_config_get_pod_failure_threshold(config), ==, 10);

    pod_config_set_pod_recovery_interval_seconds(config, 120);
    g_assert_cmpuint(pod_config_get_pod_recovery_interval_seconds(config),
                     ==, 120);

    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* State persistence (save/load)                                       */
/* ------------------------------------------------------------------ */

static void
test_engine_save_state_no_persist(void)
{
    PodEngine *engine;
    GError    *error = NULL;
    gboolean   ok;

    engine = pod_engine_new();

    /* With persistence disabled, save should succeed as a no-op */
    ok = pod_engine_save_state(engine, &error);
    g_assert_no_error(error);
    g_assert_true(ok);

    g_object_unref(engine);
}

static void
test_engine_load_state_no_persist(void)
{
    PodEngine *engine;
    GError    *error = NULL;
    gboolean   ok;

    engine = pod_engine_new();

    /* With persistence disabled, load should succeed as a no-op */
    ok = pod_engine_load_state(engine, &error);
    g_assert_no_error(error);
    g_assert_true(ok);

    g_object_unref(engine);
}

static void
test_engine_save_load_roundtrip(void)
{
    PodEngine *engine;
    PodConfig *config;
    GError    *error = NULL;
    gboolean   ok;
    gchar     *tmpdir;
    gchar     *state_path;

    tmpdir = g_dir_make_tmp("podomation-test-XXXXXX", &error);
    g_assert_no_error(error);
    state_path = g_build_filename(tmpdir, "state.json", NULL);

    engine = pod_engine_new();
    config = pod_engine_get_config(engine);
    pod_config_set_state_persistence_enabled(config, TRUE);
    pod_config_set_state_persistence_path(config, state_path);

    /* Save state */
    ok = pod_engine_save_state(engine, &error);
    g_assert_no_error(error);
    g_assert_true(ok);

    /* File should exist */
    g_assert_true(g_file_test(state_path, G_FILE_TEST_IS_REGULAR));

    /* Load state back */
    ok = pod_engine_load_state(engine, &error);
    g_assert_no_error(error);
    g_assert_true(ok);

    /* Cleanup */
    g_unlink(state_path);
    g_rmdir(tmpdir);
    g_free(state_path);
    g_free(tmpdir);
    g_object_unref(engine);
}

static void
test_engine_load_missing_file(void)
{
    PodEngine *engine;
    PodConfig *config;
    GError    *error = NULL;
    gboolean   ok;

    engine = pod_engine_new();
    config = pod_engine_get_config(engine);
    pod_config_set_state_persistence_enabled(config, TRUE);
    pod_config_set_state_persistence_path(config,
                                          "/tmp/nonexistent-state.json");

    /* Loading from missing file should succeed gracefully (no state) */
    ok = pod_engine_load_state(engine, &error);
    g_assert_no_error(error);
    g_assert_true(ok);

    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* PodPodHealth enum type                                              */
/* ------------------------------------------------------------------ */

static void
test_pod_health_enum_type(void)
{
    GType type;

    type = POD_TYPE_POD_HEALTH;
    g_assert_true(G_TYPE_IS_ENUM(type));

    {
        GEnumClass *klass = g_type_class_ref(type);

        g_assert_nonnull(klass);
        g_assert_cmpuint(klass->n_values, ==, 4);

        g_assert_nonnull(g_enum_get_value(klass, POD_POD_HEALTH_HEALTHY));
        g_assert_nonnull(g_enum_get_value(klass, POD_POD_HEALTH_DEGRADED));
        g_assert_nonnull(g_enum_get_value(klass, POD_POD_HEALTH_FAILED));
        g_assert_nonnull(g_enum_get_value(klass, POD_POD_HEALTH_RECOVERING));

        g_type_class_unref(klass);
    }
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    /* Pod health tracking */
    g_test_add_func("/pod-health/initial", test_pod_health_initial);
    g_test_add_func("/pod-health/record-success",
                    test_pod_health_record_success);
    g_test_add_func("/pod-health/degraded", test_pod_health_degraded);
    g_test_add_func("/pod-health/failed", test_pod_health_failed);
    g_test_add_func("/pod-health/recovery-on-success",
                    test_pod_health_recovery_on_success);
    g_test_add_func("/pod-health/set-recovering",
                    test_pod_health_set_recovering);

    /* Pod health-changed signal */
    g_test_add_func("/pod-health/changed-signal",
                    test_pod_health_changed_signal);
    g_test_add_func("/pod-health/no-signal-same-state",
                    test_pod_health_no_signal_on_same_state);

    /* Pod events counter */
    g_test_add_func("/pod-health/events-dispatched",
                    test_pod_events_dispatched);

    /* Pod GObject properties */
    g_test_add_func("/pod-health/health-property",
                    test_pod_health_property);
    g_test_add_func("/pod-health/events-dispatched-property",
                    test_pod_events_dispatched_property);

    /* Engine context injection */
    g_test_add_func("/engine-features/context-null-initially",
                    test_engine_context_null_initially);
    g_test_add_func("/engine-features/context-set-get",
                    test_engine_context_set_get);
    g_test_add_func("/engine-features/context-clear",
                    test_engine_context_clear);
    g_test_add_func("/engine-features/context-replace",
                    test_engine_context_replace);

    /* Engine properties */
    g_test_add_func("/engine-features/pod-count-property",
                    test_engine_pod_count_property);

    /* Engine stats */
    g_test_add_func("/engine-features/stats-initial",
                    test_engine_stats_initial);
    g_test_add_func("/engine-features/stats-reset",
                    test_engine_stats_reset);

    /* Config defaults */
    g_test_add_func("/engine-features/config-defaults",
                    test_config_defaults);
    g_test_add_func("/engine-features/config-setters",
                    test_config_setters);

    /* State persistence */
    g_test_add_func("/engine-features/save-state-no-persist",
                    test_engine_save_state_no_persist);
    g_test_add_func("/engine-features/load-state-no-persist",
                    test_engine_load_state_no_persist);
    g_test_add_func("/engine-features/save-load-roundtrip",
                    test_engine_save_load_roundtrip);
    g_test_add_func("/engine-features/load-missing-file",
                    test_engine_load_missing_file);

    /* Health enum type */
    g_test_add_func("/engine-features/health-enum-type",
                    test_pod_health_enum_type);

    return g_test_run();
}
