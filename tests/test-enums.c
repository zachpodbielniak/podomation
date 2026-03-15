/*
 * test-enums.c - Unit tests for enum GType registration
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

/* ------------------------------------------------------------------ */
/* Test: pod_event_kind_get_type returns valid GType                   */
/* ------------------------------------------------------------------ */

static void
test_enum_event_kind_type(void)
{
    GType type;

    type = pod_event_kind_get_type();
    g_assert_true(type != G_TYPE_INVALID);
    g_assert_true(G_TYPE_IS_ENUM(type));
    g_assert_cmpstr(g_type_name(type), ==, "PodEventKind");
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_role_get_type returns valid GType                   */
/* ------------------------------------------------------------------ */

static void
test_enum_module_role_type(void)
{
    GType type;

    type = pod_module_role_get_type();
    g_assert_true(type != G_TYPE_INVALID);
    g_assert_true(G_TYPE_IS_ENUM(type));
    g_assert_cmpstr(g_type_name(type), ==, "PodModuleRole");
}

/* ------------------------------------------------------------------ */
/* Test: pod_engine_state_get_type returns valid GType                  */
/* ------------------------------------------------------------------ */

static void
test_enum_engine_state_type(void)
{
    GType type;

    type = pod_engine_state_get_type();
    g_assert_true(type != G_TYPE_INVALID);
    g_assert_true(G_TYPE_IS_ENUM(type));
    g_assert_cmpstr(g_type_name(type), ==, "PodEngineState");
}

/* ------------------------------------------------------------------ */
/* Test: pod_log_level_get_type returns valid GType                    */
/* ------------------------------------------------------------------ */

static void
test_enum_log_level_type(void)
{
    GType type;

    type = pod_log_level_get_type();
    g_assert_true(type != G_TYPE_INVALID);
    g_assert_true(G_TYPE_IS_ENUM(type));
    g_assert_cmpstr(g_type_name(type), ==, "PodLogLevel");
}

/* ------------------------------------------------------------------ */
/* Test: PodEventKind enum values match expected integers              */
/* ------------------------------------------------------------------ */

static void
test_enum_event_kind_values(void)
{
    g_assert_cmpint(POD_EVENT_KIND_TIMER, ==, 0);
    g_assert_cmpint(POD_EVENT_KIND_CRON, ==, 1);
    g_assert_cmpint(POD_EVENT_KIND_HTTP_REQUEST, ==, 2);
    g_assert_cmpint(POD_EVENT_KIND_INOTIFY, ==, 3);
    g_assert_cmpint(POD_EVENT_KIND_PROCESS_EXIT, ==, 4);
    g_assert_cmpint(POD_EVENT_KIND_PUBLIC_IP_CHANGE, ==, 5);
    g_assert_cmpint(POD_EVENT_KIND_MESSAGE, ==, 6);
    g_assert_cmpint(POD_EVENT_KIND_GPIO, ==, 7);
    g_assert_cmpint(POD_EVENT_KIND_ENGINE_LIFECYCLE, ==, 8);
    g_assert_cmpint(POD_EVENT_KIND_DBUS, ==, 9);
    g_assert_cmpint(POD_EVENT_KIND_JOURNAL, ==, 10);
    g_assert_cmpint(POD_EVENT_KIND_STREAM, ==, 11);
    g_assert_cmpint(POD_EVENT_KIND_SOCKET, ==, 12);
    g_assert_cmpint(POD_EVENT_KIND_CERT_EXPIRY, ==, 13);
    g_assert_cmpint(POD_EVENT_KIND_DNS_CHANGE, ==, 14);
    g_assert_cmpint(POD_EVENT_KIND_CONTAINER, ==, 15);
    g_assert_cmpint(POD_EVENT_KIND_CHAT, ==, 16);
    g_assert_cmpint(POD_EVENT_KIND_HEALTH_STATE, ==, 17);
    g_assert_cmpint(POD_EVENT_KIND_DATABASE, ==, 18);
    g_assert_cmpint(POD_EVENT_KIND_UDEV, ==, 19);
    g_assert_cmpint(POD_EVENT_KIND_MOUNT, ==, 20);
    g_assert_cmpint(POD_EVENT_KIND_FILESYSTEM, ==, 21);
    g_assert_cmpint(POD_EVENT_KIND_VM, ==, 22);
    g_assert_cmpint(POD_EVENT_KIND_CUSTOM, ==, 23);
}

/* ------------------------------------------------------------------ */
/* Test: PodModuleRole enum values match expected integers             */
/* ------------------------------------------------------------------ */

static void
test_enum_module_role_values(void)
{
    g_assert_cmpint(POD_MODULE_ROLE_EVENT_SOURCE, ==, 0);
    g_assert_cmpint(POD_MODULE_ROLE_EVENT_HANDLER, ==, 1);
    g_assert_cmpint(POD_MODULE_ROLE_DUAL, ==, 2);
}

/* ------------------------------------------------------------------ */
/* Test: PodEngineState enum values match expected integers            */
/* ------------------------------------------------------------------ */

static void
test_enum_engine_state_values(void)
{
    g_assert_cmpint(POD_ENGINE_STATE_IDLE, ==, 0);
    g_assert_cmpint(POD_ENGINE_STATE_RUNNING, ==, 1);
    g_assert_cmpint(POD_ENGINE_STATE_SHUTTING_DOWN, ==, 2);
    g_assert_cmpint(POD_ENGINE_STATE_STOPPED, ==, 3);
}

/* ------------------------------------------------------------------ */
/* Test: PodLogLevel enum values match expected integers               */
/* ------------------------------------------------------------------ */

static void
test_enum_log_level_values(void)
{
    g_assert_cmpint(POD_LOG_LEVEL_DEBUG, ==, 0);
    g_assert_cmpint(POD_LOG_LEVEL_INFO, ==, 1);
    g_assert_cmpint(POD_LOG_LEVEL_WARNING, ==, 2);
    g_assert_cmpint(POD_LOG_LEVEL_ERROR, ==, 3);
}

/* ------------------------------------------------------------------ */
/* Test: POD_TYPE_* macros resolve to correct GTypes                   */
/* ------------------------------------------------------------------ */

static void
test_enum_type_macros(void)
{
    g_assert_true(POD_TYPE_EVENT_KIND == pod_event_kind_get_type());
    g_assert_true(POD_TYPE_MODULE_ROLE == pod_module_role_get_type());
    g_assert_true(POD_TYPE_ENGINE_STATE == pod_engine_state_get_type());
    g_assert_true(POD_TYPE_LOG_LEVEL == pod_log_level_get_type());
}

/* ------------------------------------------------------------------ */
/* Test: GEnumClass values are retrievable                             */
/* ------------------------------------------------------------------ */

static void
test_enum_class_values(void)
{
    GEnumClass *klass;
    GEnumValue *val;

    /* PodEventKind */
    klass = g_type_class_ref(POD_TYPE_EVENT_KIND);
    g_assert_nonnull(klass);

    val = g_enum_get_value(klass, POD_EVENT_KIND_TIMER);
    g_assert_nonnull(val);
    g_assert_cmpstr(val->value_nick, ==, "timer");
    g_assert_cmpstr(val->value_name, ==, "POD_EVENT_KIND_TIMER");

    val = g_enum_get_value(klass, POD_EVENT_KIND_HTTP_REQUEST);
    g_assert_nonnull(val);
    g_assert_cmpstr(val->value_nick, ==, "http-request");

    val = g_enum_get_value(klass, POD_EVENT_KIND_CUSTOM);
    g_assert_nonnull(val);
    g_assert_cmpstr(val->value_nick, ==, "custom");

    g_type_class_unref(klass);

    /* PodEngineState */
    klass = g_type_class_ref(POD_TYPE_ENGINE_STATE);
    g_assert_nonnull(klass);

    val = g_enum_get_value(klass, POD_ENGINE_STATE_IDLE);
    g_assert_nonnull(val);
    g_assert_cmpstr(val->value_nick, ==, "idle");

    val = g_enum_get_value(klass, POD_ENGINE_STATE_RUNNING);
    g_assert_nonnull(val);
    g_assert_cmpstr(val->value_nick, ==, "running");

    val = g_enum_get_value(klass, POD_ENGINE_STATE_SHUTTING_DOWN);
    g_assert_nonnull(val);
    g_assert_cmpstr(val->value_nick, ==, "shutting-down");

    g_type_class_unref(klass);

    /* PodLogLevel */
    klass = g_type_class_ref(POD_TYPE_LOG_LEVEL);
    g_assert_nonnull(klass);

    val = g_enum_get_value(klass, POD_LOG_LEVEL_DEBUG);
    g_assert_nonnull(val);
    g_assert_cmpstr(val->value_nick, ==, "debug");

    val = g_enum_get_value(klass, POD_LOG_LEVEL_ERROR);
    g_assert_nonnull(val);
    g_assert_cmpstr(val->value_nick, ==, "error");

    g_type_class_unref(klass);

    /* PodModuleRole */
    klass = g_type_class_ref(POD_TYPE_MODULE_ROLE);
    g_assert_nonnull(klass);

    val = g_enum_get_value(klass, POD_MODULE_ROLE_DUAL);
    g_assert_nonnull(val);
    g_assert_cmpstr(val->value_nick, ==, "dual");

    g_type_class_unref(klass);
}

/* ------------------------------------------------------------------ */
/* Test: repeated calls return same GType (thread-safe init)           */
/* ------------------------------------------------------------------ */

static void
test_enum_repeated_calls(void)
{
    GType a, b;

    a = pod_event_kind_get_type();
    b = pod_event_kind_get_type();
    g_assert_true(a == b);

    a = pod_module_role_get_type();
    b = pod_module_role_get_type();
    g_assert_true(a == b);

    a = pod_engine_state_get_type();
    b = pod_engine_state_get_type();
    g_assert_true(a == b);

    a = pod_log_level_get_type();
    b = pod_log_level_get_type();
    g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/enums/event-kind-type", test_enum_event_kind_type);
    g_test_add_func("/enums/module-role-type", test_enum_module_role_type);
    g_test_add_func("/enums/engine-state-type", test_enum_engine_state_type);
    g_test_add_func("/enums/log-level-type", test_enum_log_level_type);
    g_test_add_func("/enums/event-kind-values", test_enum_event_kind_values);
    g_test_add_func("/enums/module-role-values", test_enum_module_role_values);
    g_test_add_func("/enums/engine-state-values",
                    test_enum_engine_state_values);
    g_test_add_func("/enums/log-level-values", test_enum_log_level_values);
    g_test_add_func("/enums/type-macros", test_enum_type_macros);
    g_test_add_func("/enums/class-values", test_enum_class_values);
    g_test_add_func("/enums/repeated-calls", test_enum_repeated_calls);

    return g_test_run();
}
