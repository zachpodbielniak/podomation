/*
 * test-dsl-direct-call.c - Regression tests for unbound direct handler calls
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * A direct handler call -- "module->handler(args);" with no "pod->event =>"
 * prefix -- parses into a PodDslBinding whose pod_name and event_name are
 * both NULL. Only an inline "=> parallel { }" or "=> sync { }" block fills
 * those fields in; everywhere else the binding can never dispatch.
 *
 * Such a binding used to reach g_hash_table_lookup() on pods_by_name with a
 * NULL key, which crashed inside g_str_hash(). These tests pin the fix: the
 * engine must report a clean GError, and must still accept the inline
 * parallel/sync form where the direct call is legitimate.
 */

#include <podomation.h>

/*
 * Parse @dsl and assert it is rejected with POD_ERROR_DSL_INVALID_BINDING.
 *
 * The unbound-binding check runs in Step 3 of pod_engine_parse_dsl(), before
 * module resolution in Step 4, so this result does not depend on any modules
 * being loaded in the test environment.
 */
static void
assert_rejected_as_unbound(const gchar *dsl)
{
    PodEngine *engine;
    GError    *error = NULL;
    gboolean   ok;

    engine = pod_engine_new();

    /* Must return cleanly rather than crashing on the NULL pod name. */
    ok = pod_engine_parse_dsl(engine, dsl, &error);

    g_assert_false(ok);
    g_assert_error(error, POD_ERROR, POD_ERROR_DSL_INVALID_BINDING);

    /* The message should name the offending call so the user can find it. */
    g_assert_nonnull(g_strrstr(error->message, "write_info"));

    g_error_free(error);
    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: top-level direct handler call is rejected, not a crash        */
/* ------------------------------------------------------------------ */

static void
test_direct_call_top_level(void)
{
    assert_rejected_as_unbound("log->write_info(\"boot\");\n");
}

/* ------------------------------------------------------------------ */
/* Test: direct call in a standalone parallel block is rejected        */
/*                                                                     */
/* A standalone "parallel { }" statement is not attached to any event, */
/* so unlike the inline "=> parallel { }" form its inner direct calls  */
/* are never rewritten with a pod and event name.                      */
/* ------------------------------------------------------------------ */

static void
test_direct_call_in_standalone_parallel(void)
{
    assert_rejected_as_unbound(
        "pod t = timer->new(1000);\n"
        "parallel {\n"
        "    log->write_info(\"a\");\n"
        "};\n");
}

/* ------------------------------------------------------------------ */
/* Test: direct call inside a conditional block is rejected            */
/* ------------------------------------------------------------------ */

static void
test_direct_call_in_conditional(void)
{
    assert_rejected_as_unbound(
        "pod t = timer->new(1000);\n"
        "if t->mode == \"live\" {\n"
        "    log->write_info(\"a\");\n"
        "}\n");
}

/* ------------------------------------------------------------------ */
/* Test: direct call inside an inline "=> parallel" block is allowed   */
/*                                                                     */
/* Here the enclosing binding rewrites each inner call with the outer  */
/* pod and event, so the binding IS event-bound and must not be        */
/* rejected as unbound. Module resolution may still fail because no    */
/* modules are loaded in the unit test environment -- that is a        */
/* different error code, and is what this test discriminates against.  */
/* ------------------------------------------------------------------ */

static void
test_direct_call_in_inline_parallel_accepted(void)
{
    PodEngine *engine;
    GError    *error = NULL;
    gboolean   ok;

    engine = pod_engine_new();

    ok = pod_engine_parse_dsl(engine,
                              "pod t = timer->new(1000);\n"
                              "t->on_tick => parallel {\n"
                              "    log->write_info(\"a\");\n"
                              "};\n",
                              &error);

    if (!ok)
    {
        g_assert_nonnull(error);
        g_assert_cmpint(error->domain, ==, POD_ERROR);
        g_assert_cmpint(error->code, !=, POD_ERROR_DSL_INVALID_BINDING);
        g_error_free(error);
    }
    else
    {
        g_assert_no_error(error);
    }

    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: a direct call in a standalone sync block does not crash       */
/*                                                                     */
/* pod_engine_create_bindings_from_stmts() recurses into conditional,  */
/* retry, parallel, sequential, foreach, switch and try blocks, but    */
/* NOT into POD_DSL_STMT_SYNC, so an unbound direct call inside a      */
/* standalone "sync { }" is not reported at validate time the way the  */
/* parallel equivalent is. That inconsistency is tracked separately.   */
/*                                                                     */
/* What this test pins down is the property that matters here: the     */
/* NULL pod name must never reach g_str_hash(). Whether the engine     */
/* accepts or rejects it, it must not crash.                           */
/* ------------------------------------------------------------------ */

static void
test_direct_call_in_standalone_sync_does_not_crash(void)
{
    PodEngine *engine;
    GError    *error = NULL;

    engine = pod_engine_new();

    /* Return value deliberately unchecked -- the assertion is that this
     * call returns at all rather than faulting. */
    pod_engine_parse_dsl(engine,
                         "pod t = timer->new(1000);\n"
                         "sync {\n"
                         "    log->write_info(\"a\");\n"
                         "};\n",
                         &error);

    g_clear_error(&error);
    g_object_unref(engine);
}

/* ------------------------------------------------------------------ */
/* Test: an ordinary event binding is unaffected by the guard          */
/* ------------------------------------------------------------------ */

static void
test_normal_binding_not_rejected(void)
{
    PodEngine *engine;
    GError    *error = NULL;
    gboolean   ok;

    engine = pod_engine_new();

    ok = pod_engine_parse_dsl(engine,
                              "pod t = timer->new(1000);\n"
                              "t->on_tick => print->string_line(\"x\");\n",
                              &error);

    if (!ok)
    {
        g_assert_nonnull(error);
        g_assert_cmpint(error->code, !=, POD_ERROR_DSL_INVALID_BINDING);
        g_error_free(error);
    }
    else
    {
        g_assert_no_error(error);
    }

    g_object_unref(engine);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/dsl/direct-call/top-level",
                    test_direct_call_top_level);
    g_test_add_func("/dsl/direct-call/standalone-parallel",
                    test_direct_call_in_standalone_parallel);
    g_test_add_func("/dsl/direct-call/conditional",
                    test_direct_call_in_conditional);
    g_test_add_func("/dsl/direct-call/inline-parallel-accepted",
                    test_direct_call_in_inline_parallel_accepted);
    g_test_add_func("/dsl/direct-call/standalone-sync-no-crash",
                    test_direct_call_in_standalone_sync_does_not_crash);
    g_test_add_func("/dsl/direct-call/normal-binding",
                    test_normal_binding_not_rejected);

    return g_test_run();
}
