/*
 * test-transform-module.c - Unit tests for PodTransformModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>
#include "pod-test-variant.h"
#include "pod-test-filter.h"
#include "pod-test-cpu.h"

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/transform/pod-transform-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration                                           */
/* ------------------------------------------------------------------ */

static void
test_transform_type_registration(void)
{
	GType type;

	type = pod_transform_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodTransformModule");
}

/* ------------------------------------------------------------------ */
/* Test: repeated GType calls return same value                       */
/* ------------------------------------------------------------------ */

static void
test_transform_type_stable(void)
{
	GType a, b;

	a = pod_transform_module_get_type();
	b = pod_transform_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: create instance and verify type hierarchy                     */
/* ------------------------------------------------------------------ */

static void
test_transform_instance_type(void)
{
	GObject *m;

	m = g_object_new(POD_TYPE_TRANSFORM_MODULE, NULL);
	g_assert_nonnull(m);
	g_assert_true(POD_IS_TRANSFORM_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));
	g_assert_false(POD_IS_EVENT_SOURCE(m));
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "transform"                                  */
/* ------------------------------------------------------------------ */

static void
test_transform_get_name(void)
{
	GObject *m;
	const gchar *name;

	m = g_object_new(POD_TYPE_TRANSFORM_MODULE, NULL);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "transform");
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns a non-NULL string                     */
/* ------------------------------------------------------------------ */

static void
test_transform_get_description(void)
{
	GObject *m;
	const gchar *desc;

	m = g_object_new(POD_TYPE_TRANSFORM_MODULE, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_cmpuint(strlen(desc), >, 0);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers includes expected handlers             */
/* ------------------------------------------------------------------ */

static void
test_transform_supported_handlers(void)
{
	GObject *m;
	const gchar *const *handlers;
	gboolean found_json_extract = FALSE;
	gboolean found_regex_extract = FALSE;
	gboolean found_to_upper = FALSE;
	gboolean found_to_lower = FALSE;
	gboolean found_template = FALSE;
	gboolean found_filter = FALSE;
	guint i;

	m = g_object_new(POD_TYPE_TRANSFORM_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "json_extract") == 0)
			found_json_extract = TRUE;
		else if (g_strcmp0(handlers[i], "regex_extract") == 0)
			found_regex_extract = TRUE;
		else if (g_strcmp0(handlers[i], "to_upper") == 0)
			found_to_upper = TRUE;
		else if (g_strcmp0(handlers[i], "to_lower") == 0)
			found_to_lower = TRUE;
		else if (g_strcmp0(handlers[i], "template") == 0)
			found_template = TRUE;
		else if (g_strcmp0(handlers[i], "filter") == 0)
			found_filter = TRUE;
	}

	g_assert_true(found_json_extract);
	g_assert_true(found_regex_extract);
	g_assert_true(found_to_upper);
	g_assert_true(found_to_lower);
	g_assert_true(found_template);
	g_assert_true(found_filter);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count is correct                                      */
/* ------------------------------------------------------------------ */

static void
test_transform_handler_count(void)
{
	GObject *m;
	const gchar *const *handlers;
	guint count = 0;

	m = g_object_new(POD_TYPE_TRANSFORM_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	/* json_extract, regex_extract, to_upper, to_lower, template, filter */
	g_assert_cmpuint(count, ==, 6);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_transform_activate(void)
{
	GObject *m;
	gboolean ret;

	m = g_object_new(POD_TYPE_TRANSFORM_MODULE, NULL);
	ret = pod_module_activate(POD_MODULE(m));
	g_assert_true(ret);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle_event to_upper works via interface                     */
/* ------------------------------------------------------------------ */

static void
test_transform_to_upper_interface(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_TRANSFORM_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	params = pod_test_variant_owned(g_variant_new("(s)", "hello world"));
	ret = pod_event_handler_handle_event(handler, "to_upper",
	                                     NULL, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	/* Verify the result contains the uppercased value */
	{
		GVariant *val;

		val = g_variant_lookup_value(result, "value",
		                             G_VARIANT_TYPE_STRING);
		g_assert_nonnull(val);
		g_assert_cmpstr(g_variant_get_string(val, NULL), ==,
		                "HELLO WORLD");
		g_variant_unref(val);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle_event to_lower works via interface                     */
/* ------------------------------------------------------------------ */

static void
test_transform_to_lower_interface(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_TRANSFORM_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	params = pod_test_variant_owned(g_variant_new("(s)", "HELLO WORLD"));
	ret = pod_event_handler_handle_event(handler, "to_lower",
	                                     NULL, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *val;

		val = g_variant_lookup_value(result, "value",
		                             G_VARIANT_TYPE_STRING);
		g_assert_nonnull(val);
		g_assert_cmpstr(g_variant_get_string(val, NULL), ==,
		                "hello world");
		g_variant_unref(val);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle_event with unknown event returns FALSE                 */
/* ------------------------------------------------------------------ */

static void
test_transform_unknown_event(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_TRANSFORM_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*unsupported event*");
	ret = pod_event_handler_handle_event(handler, "nonexistent",
	                                     NULL, NULL, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_transform_multiple_instances(void)
{
	GObject *m1;
	GObject *m2;

	m1 = g_object_new(POD_TYPE_TRANSFORM_MODULE, NULL);
	m2 = g_object_new(POD_TYPE_TRANSFORM_MODULE, NULL);
	g_assert_true(m1 != m2);
	g_assert_true(POD_IS_TRANSFORM_MODULE(m1));
	g_assert_true(POD_IS_TRANSFORM_MODULE(m2));
	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                          */
/* ------------------------------------------------------------------ */

static void
test_transform_unref(void)
{
	GObject *m;

	m = g_object_new(POD_TYPE_TRANSFORM_MODULE, NULL);
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Helper: create event_data dict with a field                         */
/* ------------------------------------------------------------------ */

static GVariant *
make_event_data_with_field(const gchar *field_name,
                           const gchar *field_value)
{
	GVariantBuilder builder;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&builder, "{sv}", field_name,
	                      g_variant_new_string(field_value));
	/* the handler takes it (transfer none): see pod-test-variant.h */
	return pod_test_variant_owned(g_variant_builder_end(&builder));
}

/* ------------------------------------------------------------------ */
/* Test: filter "matches" operator - regex match passes                */
/* ------------------------------------------------------------------ */

static void
test_transform_filter_matches_pass(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_TRANSFORM_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_event_data_with_field("path", "/api/v2/users");
	params = pod_test_variant_owned(g_variant_new("(sss)", "path", "matches", "^/api/v[0-9]+/"));

	ret = pod_event_handler_handle_event(handler, "filter",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *passed_val;

		passed_val = g_variant_lookup_value(result, "passed",
		                                    G_VARIANT_TYPE_BOOLEAN);
		g_assert_nonnull(passed_val);
		g_assert_true(g_variant_get_boolean(passed_val));
		g_variant_unref(passed_val);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: filter "matches" operator - regex doesn't match               */
/* ------------------------------------------------------------------ */

static void
test_transform_filter_matches_fail(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_TRANSFORM_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_event_data_with_field("path", "/web/static/index.html");
	params = pod_test_variant_owned(g_variant_new("(sss)", "path", "matches", "^/api/v[0-9]+/"));

	ret = pod_event_handler_handle_event(handler, "filter",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *passed_val;

		passed_val = g_variant_lookup_value(result, "passed",
		                                    G_VARIANT_TYPE_BOOLEAN);
		g_assert_nonnull(passed_val);
		g_assert_false(g_variant_get_boolean(passed_val));
		g_variant_unref(passed_val);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: filter "matches" operator - invalid regex                     */
/* ------------------------------------------------------------------ */

static void
test_transform_filter_matches_invalid_regex(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_TRANSFORM_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_event_data_with_field("msg", "some text");
	/* g_regex_match_simple returns FALSE for invalid regex */
	params = pod_test_variant_owned(g_variant_new("(sss)", "msg", "matches", "[invalid"));

	ret = pod_event_handler_handle_event(handler, "filter",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *passed_val;

		passed_val = g_variant_lookup_value(result, "passed",
		                                    G_VARIANT_TYPE_BOOLEAN);
		g_assert_nonnull(passed_val);
		/* Invalid regex should not match */
		g_assert_false(g_variant_get_boolean(passed_val));
		g_variant_unref(passed_val);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: filter "matches" operator - case insensitive via (?i)         */
/* ------------------------------------------------------------------ */

static void
test_transform_filter_matches_case_insensitive(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_TRANSFORM_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_event_data_with_field("level", "ERROR");
	params = pod_test_variant_owned(g_variant_new("(sss)", "level", "matches", "(?i)error"));

	ret = pod_event_handler_handle_event(handler, "filter",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *passed_val;

		passed_val = g_variant_lookup_value(result, "passed",
		                                    G_VARIANT_TYPE_BOOLEAN);
		g_assert_nonnull(passed_val);
		g_assert_true(g_variant_get_boolean(passed_val));
		g_variant_unref(passed_val);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Texts a pattern cannot be decided on                                */
/* ------------------------------------------------------------------ */

static void
test_transform_undecided(void)
{
	static const PodTestFilterCase cases[] = {
		{ "transform->regex_extract(\"" POD_TEST_ORDER "\")",
		  "matched", "true" },
		{ "transform->filter(\"body\", \"matches\", \"" POD_TEST_ORDER "\")",
		  "passed", "true" }
	};

	pod_test_filter_undecided(POD_TYPE_TRANSFORM_MODULE, cases, G_N_ELEMENTS(cases));
}

/* template() with the text as the template and as "body" of the event. */
static GVariant *
run_template(GVariant    *event,
             const gchar *text,
             gboolean    *ok,
             gint64      *took)
{
	g_autoptr(PodTransformModule) module = NULL;
	g_autoptr(GVariant)           params = NULL;
	GVariant                     *result = NULL;

	module = g_object_new(POD_TYPE_TRANSFORM_MODULE, NULL);
	params = g_variant_ref_sink(g_variant_new("(s)", text));
	*took  = pod_test_cpu_ms();
	*ok    = pod_event_handler_handle_event(POD_EVENT_HANDLER(module),
	                                        "template", event, params,
	                                        &result);
	*took  = pod_test_cpu_ms() - *took;
	return result != NULL ? g_variant_take_ref(result) : NULL;
}

/* Breaks if a template that came with the event makes more of it than there
 * is room for, or takes time by the square of its length. */
static void
test_transform_template_bounded(void)
{
	g_autofree gchar   *bodies = pod_test_text("{body}", 96 * 1024, "");
	g_autofree gchar   *open = pod_test_text("{", 1000 * 1000, "");
	g_autofree gchar   *names = pod_test_text("{name}", 96 * 1024, "");
	g_autofree gchar   *said = NULL;
	g_autoptr(GVariant) event = NULL;
	g_autoptr(GVariant) many = NULL;
	GVariantBuilder     builder;
	PodTestQuiet        quiet;
	guint               i;

	/* 16,000 times 96 KB. */
	event = g_variant_ref_sink(g_variant_new_parsed("{'body': <%s>}",
	                                                bodies));
	{
		g_autoptr(GVariant) result = NULL;
		gboolean            ok;
		gint64              took;

		pod_test_quiet_begin(&quiet);
		result = run_template(event, bodies, &ok, &took);
		said   = pod_test_quiet_end(&quiet);
		g_assert_false(ok);
		g_assert_cmpint(took, <, POD_TEST_CPU_LIMIT(500));
		g_assert_nonnull(strstr(said, "16 MiB"));
		g_assert_cmpuint(g_variant_n_children(result), ==, 1);
		g_assert_true(g_variant_lookup(result, "error", "s", NULL));
	}

	/* A brace that none closes, a million times. */
	{
		g_autoptr(GVariant) result = NULL;
		const gchar        *value = NULL;
		gboolean            ok;
		gint64              took;

		result = run_template(event, open, &ok, &took);
		g_assert_true(ok);
		g_assert_cmpint(took, <, POD_TEST_CPU_LIMIT(200));
		g_assert_true(g_variant_lookup(result, "value", "&s", &value));
		g_assert_cmpstr(value, ==, open);
	}

	/* A great many placeholders in an event with a great many fields. */
	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
	for (i = 0; i < 10000; i++)
	{
		g_autofree gchar *name = g_strdup_printf("field%u", i);

		g_variant_builder_add(&builder, "{sv}", name,
		                      g_variant_new_int32((gint32)i));
	}
	g_variant_builder_add(&builder, "{sv}", "name",
	                      g_variant_new_string("x"));
	many = g_variant_ref_sink(g_variant_builder_end(&builder));
	{
		g_autoptr(GVariant) result = NULL;
		const gchar        *value = NULL;
		gboolean            ok;
		gint64              took;

		result = run_template(many, names, &ok, &took);
		g_assert_true(ok);
		g_assert_cmpint(took, <, POD_TEST_CPU_LIMIT(500));
		g_assert_true(g_variant_lookup(result, "value", "&s", &value));
		g_assert_cmpuint(strlen(value), ==, strlen(names) / 6);
	}
}

/* What the handler was. */
static gchar *
template_was(GVariant    *event,
             const gchar *p)
{
	GString *output = g_string_new(NULL);

	while (*p != '\0')
	{
		const gchar         *end = *p == '{' ? strchr(p, '}') : NULL;
		g_autofree gchar    *key = NULL;
		g_autoptr(GVariant)  value = NULL;

		if (end == NULL)
		{
			g_string_append_c(output, *p++);
			continue;
		}
		key   = g_strndup(p + 1, (gsize)(end - p - 1));
		value = g_variant_lookup_value(event, key, NULL);
		if (value != NULL)
		{
			g_autofree gchar *text = variant_to_string(value);

			g_string_append(output, text);
		}
		else
			g_string_append_printf(output, "{%s}", key);
		p = end + 1;
	}
	return g_string_free(output, FALSE);
}

/* Breaks if an ordinary template is filled in another way than it was. */
static void
test_transform_template_same_as_before(void)
{
	static const gchar *const pieces[] = {
		"{", "}", "{a}", "{b}", "{n}", "{d}", "{x}", "{}", "a", " ",
		"\303\251", "{{a}}", "{a b}"
	};
	g_autoptr(GVariant) event = g_variant_ref_sink(g_variant_new_parsed(
		"{'a': <'one'>, 'b': <'{a}'>, 'a': <'two'>, 'n': <7>, "
		"'d': <{'k': <[1, 2]>}>, '': <'empty'>, 'a b': <true>}"));
	guint               i;

	for (i = 0; i < 20000; i++)
	{
		g_autoptr(GString)  text = g_string_new(NULL);
		g_autoptr(GVariant) result = NULL;
		g_autofree gchar   *want = NULL;
		const gchar        *got = NULL;
		gint                n = g_test_rand_int_range(0, 12);
		gboolean            ok;
		gint64              took;

		while (n-- > 0)
			g_string_append(text, pieces[g_test_rand_int_range(
				0, (gint)G_N_ELEMENTS(pieces))]);
		want   = template_was(event, text->str);
		result = run_template(event, text->str, &ok, &took);
		g_assert_true(ok);
		g_assert_true(g_variant_lookup(result, "value", "&s", &got));
		g_assert_cmpstr(got, ==, want);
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

	g_test_add_func("/transform/type-registration",
	                test_transform_type_registration);
	g_test_add_func("/transform/type-stable",
	                test_transform_type_stable);
	g_test_add_func("/transform/instance-type",
	                test_transform_instance_type);
	g_test_add_func("/transform/get-name",
	                test_transform_get_name);
	g_test_add_func("/transform/get-description",
	                test_transform_get_description);
	g_test_add_func("/transform/supported-handlers",
	                test_transform_supported_handlers);
	g_test_add_func("/transform/handler-count",
	                test_transform_handler_count);
	g_test_add_func("/transform/activate",
	                test_transform_activate);
	g_test_add_func("/transform/to-upper-interface",
	                test_transform_to_upper_interface);
	g_test_add_func("/transform/to-lower-interface",
	                test_transform_to_lower_interface);
	g_test_add_func("/transform/unknown-event",
	                test_transform_unknown_event);
	g_test_add_func("/transform/multiple-instances",
	                test_transform_multiple_instances);
	g_test_add_func("/transform/unref",
	                test_transform_unref);

	/* filter "matches" regex operator */
	g_test_add_func("/transform/filter-matches-pass",
	                test_transform_filter_matches_pass);
	g_test_add_func("/transform/filter-matches-fail",
	                test_transform_filter_matches_fail);
	g_test_add_func("/transform/filter-matches-invalid-regex",
	                test_transform_filter_matches_invalid_regex);
	g_test_add_func("/transform/filter-matches-case-insensitive",
	                test_transform_filter_matches_case_insensitive);

	g_test_add_func("/transform/undecided", test_transform_undecided);
	g_test_add_func("/transform/template-bounded",
	                test_transform_template_bounded);
	g_test_add_func("/transform/template-same-as-before",
	                test_transform_template_same_as_before);

	return g_test_run();
}
