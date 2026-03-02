/*
 * test-pod-binding.c - Unit tests for PodBinding and PodPod objects
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

/* ------------------------------------------------------------------ */
/* Test: create binding and verify fields                              */
/* ------------------------------------------------------------------ */

static void
test_binding_create(void)
{
    PodBinding *binding;
    GPtrArray  *args;

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("hello"));
    g_ptr_array_add(args, g_strdup("world"));

    binding = pod_binding_new("OnTick", "Print", "StringLine", args);
    g_assert_nonnull(binding);
    g_assert_true(POD_IS_BINDING(binding));

    g_assert_cmpstr(pod_binding_get_event_name(binding), ==, "OnTick");
    g_assert_cmpstr(pod_binding_get_handler_module_name(binding), ==, "Print");
    g_assert_cmpstr(pod_binding_get_handler_func_name(binding), ==,
                    "StringLine");

    {
        GPtrArray *result_args = pod_binding_get_handler_args(binding);
        g_assert_nonnull(result_args);
        g_assert_cmpuint(result_args->len, ==, 2);
        g_assert_cmpstr(g_ptr_array_index(result_args, 0), ==, "hello");
        g_assert_cmpstr(g_ptr_array_index(result_args, 1), ==, "world");
    }

    g_ptr_array_unref(args);
    g_object_unref(binding);
}

/* ------------------------------------------------------------------ */
/* Test: create binding with NULL handler_args                         */
/* ------------------------------------------------------------------ */

static void
test_binding_null_args(void)
{
    PodBinding *binding;

    binding = pod_binding_new("OnFire", "Logger", "Write", NULL);
    g_assert_nonnull(binding);
    g_assert_null(pod_binding_get_handler_args(binding));

    g_object_unref(binding);
}

/* ------------------------------------------------------------------ */
/* Test: handler is initially NULL                                     */
/* ------------------------------------------------------------------ */

static void
test_binding_handler_initially_null(void)
{
    PodBinding *binding;

    binding = pod_binding_new("OnTick", "Print", "StringLine", NULL);
    g_assert_null(pod_binding_get_handler(binding));
    g_object_unref(binding);
}

/* ------------------------------------------------------------------ */
/* Test: create pod and verify fields                                  */
/* ------------------------------------------------------------------ */

static void
test_pod_create(void)
{
    PodPod    *pod;
    GPtrArray *args;

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("1000"));

    pod = pod_pod_new("timer1", "TimerEvent", "New", args);
    g_assert_nonnull(pod);
    g_assert_true(POD_IS_POD(pod));

    g_assert_cmpstr(pod_pod_get_name(pod), ==, "timer1");
    g_assert_cmpstr(pod_pod_get_source_module_name(pod), ==, "TimerEvent");
    g_assert_cmpstr(pod_pod_get_constructor_name(pod), ==, "New");

    {
        GPtrArray *result_args = pod_pod_get_constructor_args(pod);
        g_assert_nonnull(result_args);
        g_assert_cmpuint(result_args->len, ==, 1);
        g_assert_cmpstr(g_ptr_array_index(result_args, 0), ==, "1000");
    }

    g_ptr_array_unref(args);
    g_object_unref(pod);
}

/* ------------------------------------------------------------------ */
/* Test: create pod with NULL constructor_args                         */
/* ------------------------------------------------------------------ */

static void
test_pod_null_args(void)
{
    PodPod *pod;

    pod = pod_pod_new("test", "Module", "Create", NULL);
    g_assert_nonnull(pod);
    g_assert_null(pod_pod_get_constructor_args(pod));
    g_object_unref(pod);
}

/* ------------------------------------------------------------------ */
/* Test: add binding to pod                                            */
/* ------------------------------------------------------------------ */

static void
test_pod_add_binding(void)
{
    PodPod     *pod;
    PodBinding *binding;
    GPtrArray  *bindings;

    pod = pod_pod_new("timer1", "TimerEvent", "New", NULL);
    binding = pod_binding_new("OnTick", "Print", "StringLine", NULL);

    pod_pod_add_binding(pod, binding);

    bindings = pod_pod_get_bindings(pod);
    g_assert_nonnull(bindings);
    g_assert_cmpuint(bindings->len, ==, 1);
    g_assert_true(g_ptr_array_index(bindings, 0) == binding);

    g_object_unref(binding);
    g_object_unref(pod);
}

/* ------------------------------------------------------------------ */
/* Test: multiple bindings on same pod                                 */
/* ------------------------------------------------------------------ */

static void
test_pod_multiple_bindings(void)
{
    PodPod     *pod;
    PodBinding *b1;
    PodBinding *b2;
    PodBinding *b3;
    GPtrArray  *bindings;

    pod = pod_pod_new("http1", "HttpEvent", "New", NULL);

    b1 = pod_binding_new("OnGet", "Handler", "Get", NULL);
    b2 = pod_binding_new("OnPost", "Handler", "Post", NULL);
    b3 = pod_binding_new("OnDelete", "Handler", "Delete", NULL);

    pod_pod_add_binding(pod, b1);
    pod_pod_add_binding(pod, b2);
    pod_pod_add_binding(pod, b3);

    bindings = pod_pod_get_bindings(pod);
    g_assert_cmpuint(bindings->len, ==, 3);

    /* Verify order */
    g_assert_cmpstr(pod_binding_get_event_name(
        g_ptr_array_index(bindings, 0)), ==, "OnGet");
    g_assert_cmpstr(pod_binding_get_event_name(
        g_ptr_array_index(bindings, 1)), ==, "OnPost");
    g_assert_cmpstr(pod_binding_get_event_name(
        g_ptr_array_index(bindings, 2)), ==, "OnDelete");

    g_object_unref(b1);
    g_object_unref(b2);
    g_object_unref(b3);
    g_object_unref(pod);
}

/* ------------------------------------------------------------------ */
/* Test: constructor args are properly stored (deep copy)               */
/* ------------------------------------------------------------------ */

static void
test_pod_constructor_args_deep_copy(void)
{
    PodPod    *pod;
    GPtrArray *args;
    GPtrArray *stored_args;

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("arg1"));
    g_ptr_array_add(args, g_strdup("arg2"));

    pod = pod_pod_new("test", "Mod", "Ctor", args);

    /* Modify original args - should not affect stored args */
    g_ptr_array_add(args, g_strdup("arg3"));

    stored_args = pod_pod_get_constructor_args(pod);
    g_assert_cmpuint(stored_args->len, ==, 2);

    g_ptr_array_unref(args);
    g_object_unref(pod);
}

/* ------------------------------------------------------------------ */
/* Test: handler args are properly stored (deep copy)                  */
/* ------------------------------------------------------------------ */

static void
test_binding_handler_args_deep_copy(void)
{
    PodBinding *binding;
    GPtrArray  *args;
    GPtrArray  *stored_args;

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("x"));
    g_ptr_array_add(args, g_strdup("y"));

    binding = pod_binding_new("OnEvent", "Mod", "Func", args);

    /* Modify original args */
    g_ptr_array_add(args, g_strdup("z"));

    stored_args = pod_binding_get_handler_args(binding);
    g_assert_cmpuint(stored_args->len, ==, 2);

    g_ptr_array_unref(args);
    g_object_unref(binding);
}

/* ------------------------------------------------------------------ */
/* Test: pod name GObject property                                     */
/* ------------------------------------------------------------------ */

static void
test_pod_name_property(void)
{
    PodPod *pod;
    GValue  value = G_VALUE_INIT;

    pod = pod_pod_new("my_pod", "Mod", "Ctor", NULL);

    g_object_get_property(G_OBJECT(pod), "name", &value);
    g_assert_cmpstr(g_value_get_string(&value), ==, "my_pod");
    g_value_unset(&value);

    g_object_unref(pod);
}

/* ------------------------------------------------------------------ */
/* Test: source is initially NULL                                      */
/* ------------------------------------------------------------------ */

static void
test_pod_source_initially_null(void)
{
    PodPod *pod;

    pod = pod_pod_new("test", "Mod", "New", NULL);
    g_assert_null(pod_pod_get_source(pod));
    g_object_unref(pod);
}

/* ------------------------------------------------------------------ */
/* Test: bindings array exists from creation (not NULL)                 */
/* ------------------------------------------------------------------ */

static void
test_pod_bindings_empty_from_creation(void)
{
    PodPod    *pod;
    GPtrArray *bindings;

    pod = pod_pod_new("test", "Mod", "New", NULL);
    bindings = pod_pod_get_bindings(pod);
    g_assert_nonnull(bindings);
    g_assert_cmpuint(bindings->len, ==, 0);
    g_object_unref(pod);
}

/* ------------------------------------------------------------------ */
/* Test: binding event name with path                                  */
/* ------------------------------------------------------------------ */

static void
test_binding_event_name_with_path(void)
{
    PodBinding *binding;

    binding = pod_binding_new("on_get(/api/v1/users)", "Handler", "List", NULL);
    g_assert_cmpstr(pod_binding_get_event_name(binding), ==,
                    "on_get(/api/v1/users)");
    g_object_unref(binding);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/pod-binding/create", test_binding_create);
    g_test_add_func("/pod-binding/null-args", test_binding_null_args);
    g_test_add_func("/pod-binding/handler-initially-null",
                    test_binding_handler_initially_null);
    g_test_add_func("/pod-binding/handler-args-deep-copy",
                    test_binding_handler_args_deep_copy);
    g_test_add_func("/pod-binding/event-name-with-path",
                    test_binding_event_name_with_path);
    g_test_add_func("/pod/create", test_pod_create);
    g_test_add_func("/pod/null-args", test_pod_null_args);
    g_test_add_func("/pod/add-binding", test_pod_add_binding);
    g_test_add_func("/pod/multiple-bindings", test_pod_multiple_bindings);
    g_test_add_func("/pod/constructor-args-deep-copy",
                    test_pod_constructor_args_deep_copy);
    g_test_add_func("/pod/name-property", test_pod_name_property);
    g_test_add_func("/pod/source-initially-null",
                    test_pod_source_initially_null);
    g_test_add_func("/pod/bindings-empty-from-creation",
                    test_pod_bindings_empty_from_creation);

    return g_test_run();
}
