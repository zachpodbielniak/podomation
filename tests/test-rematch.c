/*
 * test-rematch.c - Unit tests for the rematch scope populated by =~/!~
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * These tests exercise the evaluate_condition() rematch scope behaviour
 * indirectly by constructing a PodDslCondition, a result scope hash table,
 * and calling the engine's evaluate_condition() via a small static wrapper.
 *
 * The evaluate_condition function is static in pod-engine.c, so we
 * include it directly (same pattern as test-transform-module.c).
 */

#include <podomation.h>
#include <string.h>

/*
 * We need access to the static evaluate_condition() function.
 * Include the engine .c directly as a translation unit.  This pulls in
 * more than we need, but it is the pattern established by the project.
 * Some engine functions need additional stubs, so we only call
 * evaluate_condition here.
 */
#include "../src/core/pod-engine.c"

/* ------------------------------------------------------------------ */
/* Helper: build a result scope with a single a{sv} result             */
/* ------------------------------------------------------------------ */

static GHashTable *
make_scope_with_value(const gchar *name,
                      const gchar *prop,
                      const gchar *prop_value)
{
	GHashTable      *scope;
	GVariantBuilder  builder;
	GVariant        *dict;

	scope = g_hash_table_new_full(g_str_hash, g_str_equal,
	                               g_free,
	                               (GDestroyNotify)g_variant_unref);

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&builder, "{sv}", prop,
	                      g_variant_new_string(prop_value));
	dict = g_variant_ref_sink(g_variant_builder_end(&builder));

	g_hash_table_insert(scope, g_strdup(name), dict);

	return scope;
}

/* Helper: build a PodDslCondition */
static PodDslCondition *
make_condition(const gchar     *result_name,
               const gchar     *property_name,
               PodDslCompareOp  op,
               const gchar     *value)
{
	PodDslCondition *cond = g_new0(PodDslCondition, 1);

	cond->result_name   = g_strdup(result_name);
	cond->property_name = g_strdup(property_name);
	cond->op            = op;
	cond->value         = g_strdup(value);

	return cond;
}

/* Helper: look up rematch dict from scope */
static GVariant *
get_rematch_dict(GHashTable *scope)
{
	return (GVariant *)g_hash_table_lookup(scope, "rematch");
}

/* Helper: get a string value from the rematch dict */
static const gchar *
rematch_get_string(GVariant *rematch_dict, const gchar *key)
{
	GVariant    *val;
	const gchar *str;

	val = g_variant_lookup_value(rematch_dict, key, G_VARIANT_TYPE_STRING);
	if (val == NULL)
		return NULL;

	str = g_variant_get_string(val, NULL);
	g_variant_unref(val);
	return str;
}

/* Helper: get a boolean from the rematch dict */
static gboolean
rematch_get_boolean(GVariant *rematch_dict, const gchar *key)
{
	gboolean val = FALSE;

	g_variant_lookup(rematch_dict, key, "b", &val);
	return val;
}

/* Helper: get an int32 from the rematch dict */
static gint32
rematch_get_int32(GVariant *rematch_dict, const gchar *key)
{
	gint32 val = -1;

	g_variant_lookup(rematch_dict, key, "i", &val);
	return val;
}

/* ------------------------------------------------------------------ */
/* Test: basic rematch — full match is in rematch "0"                  */
/* ------------------------------------------------------------------ */

static void
test_rematch_basic_full_match(void)
{
	GHashTable      *scope;
	PodDslCondition *cond;
	gboolean         result;
	GVariant        *rematch;

	scope = make_scope_with_value("r", "body", "hello world 42");
	cond  = make_condition("r", "body", POD_DSL_CMP_MATCH, "[0-9]+");

	result = evaluate_condition(cond, scope);
	g_assert_true(result);

	rematch = get_rematch_dict(scope);
	g_assert_nonnull(rematch);
	g_assert_cmpstr(rematch_get_string(rematch, "0"), ==, "42");
	g_assert_true(rematch_get_boolean(rematch, "matched"));

	pod_dsl_condition_free(cond);
	g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: capture groups accessible via rematch "1", "2"                */
/* ------------------------------------------------------------------ */

static void
test_rematch_capture_groups(void)
{
	GHashTable      *scope;
	PodDslCondition *cond;
	gboolean         result;
	GVariant        *rematch;

	scope = make_scope_with_value("r", "line",
	                              "2026-03-07 ERROR timeout");
	cond  = make_condition("r", "line", POD_DSL_CMP_MATCH,
	                       "(\\d{4}-\\d{2}-\\d{2}) (\\w+) (.*)");

	result = evaluate_condition(cond, scope);
	g_assert_true(result);

	rematch = get_rematch_dict(scope);
	g_assert_nonnull(rematch);
	g_assert_cmpstr(rematch_get_string(rematch, "1"), ==, "2026-03-07");
	g_assert_cmpstr(rematch_get_string(rematch, "2"), ==, "ERROR");
	g_assert_cmpstr(rematch_get_string(rematch, "3"), ==, "timeout");

	pod_dsl_condition_free(cond);
	g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: named capture groups accessible via rematch__name in scope    */
/* ------------------------------------------------------------------ */

static void
test_rematch_named_groups(void)
{
	GHashTable      *scope;
	PodDslCondition *cond;
	gboolean         result;
	GVariant        *named_val;

	scope = make_scope_with_value("r", "line",
	                              "ERROR: disk full");
	cond  = make_condition("r", "line", POD_DSL_CMP_MATCH,
	                       "(?P<level>\\w+): (?P<msg>.*)");

	result = evaluate_condition(cond, scope);
	g_assert_true(result);

	/* Named groups stored as rematch__<name> in scope */
	named_val = g_hash_table_lookup(scope, "rematch__level");
	g_assert_nonnull(named_val);
	g_assert_cmpstr(g_variant_get_string(named_val, NULL), ==, "ERROR");

	named_val = g_hash_table_lookup(scope, "rematch__msg");
	g_assert_nonnull(named_val);
	g_assert_cmpstr(g_variant_get_string(named_val, NULL), ==, "disk full");

	pod_dsl_condition_free(cond);
	g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: rematch count is correct                                      */
/* ------------------------------------------------------------------ */

static void
test_rematch_count(void)
{
	GHashTable      *scope;
	PodDslCondition *cond;
	gboolean         result;
	GVariant        *rematch;

	scope = make_scope_with_value("r", "body", "abc 123 def");
	cond  = make_condition("r", "body", POD_DSL_CMP_MATCH,
	                       "(\\w+) (\\d+) (\\w+)");

	result = evaluate_condition(cond, scope);
	g_assert_true(result);

	rematch = get_rematch_dict(scope);
	g_assert_nonnull(rematch);
	/* 4 groups: full match (0) + 3 captures */
	g_assert_cmpint(rematch_get_int32(rematch, "count"), ==, 4);

	pod_dsl_condition_free(cond);
	g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: rematch matched is TRUE on match                              */
/* ------------------------------------------------------------------ */

static void
test_rematch_matched_true(void)
{
	GHashTable      *scope;
	PodDslCondition *cond;
	GVariant        *rematch;

	scope = make_scope_with_value("r", "body", "hello");
	cond  = make_condition("r", "body", POD_DSL_CMP_MATCH, "hello");

	evaluate_condition(cond, scope);

	rematch = get_rematch_dict(scope);
	g_assert_nonnull(rematch);
	g_assert_true(rematch_get_boolean(rematch, "matched"));

	pod_dsl_condition_free(cond);
	g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: rematch matched is FALSE on no match                          */
/* ------------------------------------------------------------------ */

static void
test_rematch_matched_false(void)
{
	GHashTable      *scope;
	PodDslCondition *cond;
	GVariant        *rematch;

	scope = make_scope_with_value("r", "body", "hello");
	cond  = make_condition("r", "body", POD_DSL_CMP_MATCH, "^goodbye$");

	evaluate_condition(cond, scope);

	rematch = get_rematch_dict(scope);
	g_assert_nonnull(rematch);
	g_assert_false(rematch_get_boolean(rematch, "matched"));
	g_assert_cmpint(rematch_get_int32(rematch, "count"), ==, 0);

	pod_dsl_condition_free(cond);
	g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: rematch scope cleared on next condition evaluation            */
/* ------------------------------------------------------------------ */

static void
test_rematch_cleared_between_evaluations(void)
{
	GHashTable      *scope;
	PodDslCondition *cond1;
	PodDslCondition *cond2;
	GVariant        *rematch;

	scope = make_scope_with_value("r", "body", "abc 123");
	cond1 = make_condition("r", "body", POD_DSL_CMP_MATCH,
	                       "(\\w+) (\\d+)");

	evaluate_condition(cond1, scope);

	/* Verify first match populated groups */
	rematch = get_rematch_dict(scope);
	g_assert_nonnull(rematch);
	g_assert_cmpstr(rematch_get_string(rematch, "1"), ==, "abc");

	/* Now evaluate a condition that doesn't match */
	cond2 = make_condition("r", "body", POD_DSL_CMP_MATCH,
	                       "^zzz$");
	evaluate_condition(cond2, scope);

	/* Old rematch__1 should be gone from scope */
	g_assert_null(g_hash_table_lookup(scope, "rematch__1"));

	/* New rematch should show no match */
	rematch = get_rematch_dict(scope);
	g_assert_nonnull(rematch);
	g_assert_false(rematch_get_boolean(rematch, "matched"));

	pod_dsl_condition_free(cond1);
	pod_dsl_condition_free(cond2);
	g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: !~ match — rematch shows no regex match even though           */
/* the condition evaluates to TRUE                                     */
/* ------------------------------------------------------------------ */

static void
test_rematch_nmatch_empty(void)
{
	GHashTable      *scope;
	PodDslCondition *cond;
	gboolean         result;
	GVariant        *rematch;

	scope = make_scope_with_value("r", "body", "hello world");
	/* !~ "^zzz" — the regex does NOT match, so !~ evaluates to TRUE */
	cond  = make_condition("r", "body", POD_DSL_CMP_NMATCH, "^zzz");

	result = evaluate_condition(cond, scope);
	g_assert_true(result);

	/* Rematch should exist but show matched=FALSE since actual regex
	 * didn't match (the condition passed because of negation) */
	rematch = get_rematch_dict(scope);
	g_assert_nonnull(rematch);
	g_assert_false(rematch_get_boolean(rematch, "matched"));

	pod_dsl_condition_free(cond);
	g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: zero capture groups — only rematch "0" exists                 */
/* ------------------------------------------------------------------ */

static void
test_rematch_zero_capture_groups(void)
{
	GHashTable      *scope;
	PodDslCondition *cond;
	GVariant        *rematch;

	scope = make_scope_with_value("r", "body", "hello");
	cond  = make_condition("r", "body", POD_DSL_CMP_MATCH, "hello");

	evaluate_condition(cond, scope);

	rematch = get_rematch_dict(scope);
	g_assert_nonnull(rematch);
	g_assert_cmpstr(rematch_get_string(rematch, "0"), ==, "hello");
	/* count = 1 (just the full match) */
	g_assert_cmpint(rematch_get_int32(rematch, "count"), ==, 1);
	/* No group "1" */
	g_assert_null(g_variant_lookup_value(rematch, "1",
	                                     G_VARIANT_TYPE_STRING));

	pod_dsl_condition_free(cond);
	g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: multiple capture groups (5+) all accessible                   */
/* ------------------------------------------------------------------ */

static void
test_rematch_many_capture_groups(void)
{
	GHashTable      *scope;
	PodDslCondition *cond;
	GVariant        *rematch;

	scope = make_scope_with_value("r", "body", "a-b-c-d-e-f");
	cond  = make_condition("r", "body", POD_DSL_CMP_MATCH,
	                       "(\\w)-(\\w)-(\\w)-(\\w)-(\\w)-(\\w)");

	evaluate_condition(cond, scope);

	rematch = get_rematch_dict(scope);
	g_assert_nonnull(rematch);
	g_assert_cmpstr(rematch_get_string(rematch, "1"), ==, "a");
	g_assert_cmpstr(rematch_get_string(rematch, "2"), ==, "b");
	g_assert_cmpstr(rematch_get_string(rematch, "3"), ==, "c");
	g_assert_cmpstr(rematch_get_string(rematch, "4"), ==, "d");
	g_assert_cmpstr(rematch_get_string(rematch, "5"), ==, "e");
	g_assert_cmpstr(rematch_get_string(rematch, "6"), ==, "f");
	/* count = 7 (full match + 6 captures) */
	g_assert_cmpint(rematch_get_int32(rematch, "count"), ==, 7);

	pod_dsl_condition_free(cond);
	g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: stale rematch values don't leak across bindings               */
/* ------------------------------------------------------------------ */

static void
test_rematch_no_stale_leak(void)
{
	GHashTable      *scope;
	PodDslCondition *cond1;
	PodDslCondition *cond2;
	GVariant        *rematch;

	scope = make_scope_with_value("r", "body", "abc 123");

	/* First match with 2 capture groups */
	cond1 = make_condition("r", "body", POD_DSL_CMP_MATCH,
	                       "(\\w+) (\\d+)");
	evaluate_condition(cond1, scope);

	rematch = get_rematch_dict(scope);
	g_assert_cmpstr(rematch_get_string(rematch, "1"), ==, "abc");
	g_assert_cmpstr(rematch_get_string(rematch, "2"), ==, "123");

	/* Second match with 0 capture groups */
	cond2 = make_condition("r", "body", POD_DSL_CMP_MATCH, "abc");
	evaluate_condition(cond2, scope);

	rematch = get_rematch_dict(scope);
	g_assert_nonnull(rematch);
	/* Only group "0" should exist now */
	g_assert_cmpstr(rematch_get_string(rematch, "0"), ==, "abc");
	/* Groups "1" and "2" from previous match should be gone */
	g_assert_null(g_variant_lookup_value(rematch, "1",
	                                     G_VARIANT_TYPE_STRING));
	g_assert_null(g_variant_lookup_value(rematch, "2",
	                                     G_VARIANT_TYPE_STRING));

	/* Indexed scope keys also cleaned */
	g_assert_null(g_hash_table_lookup(scope, "rematch__1"));
	g_assert_null(g_hash_table_lookup(scope, "rematch__2"));

	pod_dsl_condition_free(cond1);
	pod_dsl_condition_free(cond2);
	g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: invalid regex pattern does not crash                          */
/* ------------------------------------------------------------------ */

static void
test_rematch_invalid_regex(void)
{
	GHashTable      *scope;
	PodDslCondition *cond;
	PodVerdict       result;

	scope = make_scope_with_value("r", "body", "test");
	cond  = make_condition("r", "body", POD_DSL_CMP_MATCH, "[invalid");

	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
	                      "*invalid regex*");
	result = evaluate_condition(cond, scope);
	g_test_assert_expected_messages();

	/* Not "no": that would pass over the rule it guards. */
	g_assert_cmpint(result, ==, POD_VERDICT_UNDECIDED);

	pod_dsl_condition_free(cond);
	g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: rematch indexed access via rematch__N scope keys              */
/* ------------------------------------------------------------------ */

static void
test_rematch_indexed_scope_keys(void)
{
	GHashTable      *scope;
	PodDslCondition *cond;
	GVariant        *val;

	scope = make_scope_with_value("r", "body", "hello 42 world");
	cond  = make_condition("r", "body", POD_DSL_CMP_MATCH,
	                       "(\\w+) (\\d+) (\\w+)");

	evaluate_condition(cond, scope);

	/* rematch__0 through rematch__3 should be in scope */
	val = g_hash_table_lookup(scope, "rematch__0");
	g_assert_nonnull(val);
	g_assert_cmpstr(g_variant_get_string(val, NULL), ==, "hello 42 world");

	val = g_hash_table_lookup(scope, "rematch__1");
	g_assert_nonnull(val);
	g_assert_cmpstr(g_variant_get_string(val, NULL), ==, "hello");

	val = g_hash_table_lookup(scope, "rematch__2");
	g_assert_nonnull(val);
	g_assert_cmpstr(g_variant_get_string(val, NULL), ==, "42");

	val = g_hash_table_lookup(scope, "rematch__3");
	g_assert_nonnull(val);
	g_assert_cmpstr(g_variant_get_string(val, NULL), ==, "world");

	pod_dsl_condition_free(cond);
	g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* Test: __rematch_count is stored correctly                           */
/* ------------------------------------------------------------------ */

static void
test_rematch_count_scope_key(void)
{
	GHashTable      *scope;
	PodDslCondition *cond;
	GVariant        *val;

	scope = make_scope_with_value("r", "body", "abc");
	cond  = make_condition("r", "body", POD_DSL_CMP_MATCH, "(a)(b)(c)");

	evaluate_condition(cond, scope);

	val = g_hash_table_lookup(scope, "__rematch_count");
	g_assert_nonnull(val);
	/* count is stored as a string */
	g_assert_cmpstr(g_variant_get_string(val, NULL), ==, "4");

	pod_dsl_condition_free(cond);
	g_hash_table_unref(scope);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/rematch/basic-full-match",
	                test_rematch_basic_full_match);
	g_test_add_func("/rematch/capture-groups",
	                test_rematch_capture_groups);
	g_test_add_func("/rematch/named-groups",
	                test_rematch_named_groups);
	g_test_add_func("/rematch/count",
	                test_rematch_count);
	g_test_add_func("/rematch/matched-true",
	                test_rematch_matched_true);
	g_test_add_func("/rematch/matched-false",
	                test_rematch_matched_false);
	g_test_add_func("/rematch/cleared-between-evaluations",
	                test_rematch_cleared_between_evaluations);
	g_test_add_func("/rematch/nmatch-empty",
	                test_rematch_nmatch_empty);
	g_test_add_func("/rematch/zero-capture-groups",
	                test_rematch_zero_capture_groups);
	g_test_add_func("/rematch/many-capture-groups",
	                test_rematch_many_capture_groups);
	g_test_add_func("/rematch/no-stale-leak",
	                test_rematch_no_stale_leak);
	g_test_add_func("/rematch/invalid-regex",
	                test_rematch_invalid_regex);
	g_test_add_func("/rematch/indexed-scope-keys",
	                test_rematch_indexed_scope_keys);
	g_test_add_func("/rematch/count-scope-key",
	                test_rematch_count_scope_key);

	return g_test_run();
}
