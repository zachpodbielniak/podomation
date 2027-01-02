/*
 * test-regex-module.c - Unit tests for PodRegexModule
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
#include "../modules/regex/pod-regex-module.c"

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

static GVariant *
make_string_event_data(const gchar *input)
{
	GVariantBuilder builder;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&builder, "{sv}", "body",
	                      g_variant_new_string(input));
	/* the handler takes it (transfer none): see pod-test-variant.h */
	return pod_test_variant_owned(g_variant_builder_end(&builder));
}

static GVariant *
make_value_event_data(const gchar *input)
{
	GVariantBuilder builder;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&builder, "{sv}", "value",
	                      g_variant_new_string(input));
	/* the handler takes it (transfer none): see pod-test-variant.h */
	return pod_test_variant_owned(g_variant_builder_end(&builder));
}

/* ------------------------------------------------------------------ */
/* GType / boilerplate tests                                          */
/* ------------------------------------------------------------------ */

static void
test_regex_type_registration(void)
{
	GType type;

	type = pod_regex_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodRegexModule");
}

static void
test_regex_instance_type(void)
{
	GObject *m;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	g_assert_nonnull(m);
	g_assert_true(POD_IS_REGEX_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));
	g_object_unref(m);
}

static void
test_regex_get_name(void)
{
	GObject *m;
	const gchar *name;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "regex");
	g_object_unref(m);
}

static void
test_regex_get_description(void)
{
	GObject *m;
	const gchar *desc;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_cmpuint(strlen(desc), >, 0);
	g_object_unref(m);
}

static void
test_regex_supported_handlers(void)
{
	GObject *m;
	const gchar *const *handlers;
	gboolean found_match = FALSE;
	gboolean found_replace = FALSE;
	gboolean found_split = FALSE;
	gboolean found_find_all = FALSE;
	gboolean found_extract_named = FALSE;
	guint i;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "match") == 0)
			found_match = TRUE;
		else if (g_strcmp0(handlers[i], "replace") == 0)
			found_replace = TRUE;
		else if (g_strcmp0(handlers[i], "split") == 0)
			found_split = TRUE;
		else if (g_strcmp0(handlers[i], "find_all") == 0)
			found_find_all = TRUE;
		else if (g_strcmp0(handlers[i], "extract_named") == 0)
			found_extract_named = TRUE;
	}

	g_assert_true(found_match);
	g_assert_true(found_replace);
	g_assert_true(found_split);
	g_assert_true(found_find_all);
	g_assert_true(found_extract_named);

	g_object_unref(m);
}

static void
test_regex_handler_count(void)
{
	GObject *m;
	const gchar *const *handlers;
	guint count = 0;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 5);

	g_object_unref(m);
}

static void
test_regex_activate(void)
{
	GObject *m;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	ret = pod_module_activate(POD_MODULE(m));
	g_assert_true(ret);
	g_object_unref(m);
}

static void
test_regex_unknown_event(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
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

/* ================================================================== */
/* match() handler tests                                              */
/* ================================================================== */

static void
test_match_basic(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("hello world 42");
	params = pod_test_variant_owned(g_variant_new("(s)", "[0-9]+"));

	ret = pod_event_handler_handle_event(handler, "match",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		gboolean matched = FALSE;
		GVariant *match_val;

		g_variant_lookup(result, "matched", "b", &matched);
		g_assert_true(matched);

		match_val = g_variant_lookup_value(result, "match",
		                                   G_VARIANT_TYPE_STRING);
		g_assert_nonnull(match_val);
		g_assert_cmpstr(g_variant_get_string(match_val, NULL), ==, "42");
		g_variant_unref(match_val);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/*
 * An event whose only string sits under "value" still matches.
 *
 * find_string_in_data() looks for "body", then "message", then "value",
 * then the first string in the mapping, and only "body" had a test.
 * make_value_event_data() was written for this in the commit that added
 * the feature; the test was never written with it, which is why it sat
 * unused and warned.
 *
 * This pins the behaviour, not the rung: with one string in the mapping
 * the "value" lookup and the first-string fallback cannot be told apart,
 * and removing the lookup leaves this test passing -- measured, not
 * assumed.  The test below distinguishes them.
 */
static void
test_match_finds_the_value_key(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	/* No "body" and no "message", so only the "value" rung can answer. */
	event_data = make_value_event_data("order 17 shipped");
	params = pod_test_variant_owned(g_variant_new("(s)", "[0-9]+"));

	ret = pod_event_handler_handle_event(handler, "match",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		gboolean matched = FALSE;
		GVariant *match_val;

		g_variant_lookup(result, "matched", "b", &matched);
		g_assert_true(matched);

		match_val = g_variant_lookup_value(result, "match",
		                                   G_VARIANT_TYPE_STRING);
		g_assert_nonnull(match_val);
		g_assert_cmpstr(g_variant_get_string(match_val, NULL), ==, "17");
		g_variant_unref(match_val);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/*
 * "value" is preferred over an earlier key, which is what separates the
 * rung from the fallback beneath it.
 *
 * The decoy is inserted first and holds no digits, so a build that had
 * lost the "value" lookup would take the first string in the mapping,
 * find nothing to match, and fail here.  Verified by deleting that
 * lookup and watching this test -- and only this one -- fail.
 */
static void
test_match_prefers_value_over_the_first_string(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariantBuilder builder;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&builder, "{sv}", "aaa_decoy",
	                      g_variant_new_string("no digits here"));
	g_variant_builder_add(&builder, "{sv}", "value",
	                      g_variant_new_string("order 17 shipped"));
	event_data = pod_test_variant_owned(g_variant_builder_end(&builder));

	params = pod_test_variant_owned(g_variant_new("(s)", "[0-9]+"));

	ret = pod_event_handler_handle_event(handler, "match",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		gboolean matched = FALSE;
		GVariant *match_val;

		g_variant_lookup(result, "matched", "b", &matched);
		g_assert_true(matched);

		match_val = g_variant_lookup_value(result, "match",
		                                   G_VARIANT_TYPE_STRING);
		g_assert_nonnull(match_val);
		g_assert_cmpstr(g_variant_get_string(match_val, NULL), ==, "17");
		g_variant_unref(match_val);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_match_no_match(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("no numbers here");
	params = pod_test_variant_owned(g_variant_new("(s)", "[0-9]+"));

	ret = pod_event_handler_handle_event(handler, "match",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		gboolean matched = TRUE;

		g_variant_lookup(result, "matched", "b", &matched);
		g_assert_false(matched);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_match_invalid_regex(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("test");
	params = pod_test_variant_owned(g_variant_new("(s)", "[invalid"));

	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
	                      "*invalid pattern*");
	ret = pod_event_handler_handle_event(handler, "match",
	                                     event_data, params, &result);
	g_test_assert_expected_messages();
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		gboolean matched = TRUE;
		GVariant *error_val;

		g_variant_lookup(result, "matched", "b", &matched);
		g_assert_false(matched);

		error_val = g_variant_lookup_value(result, "error",
		                                   G_VARIANT_TYPE_STRING);
		g_assert_nonnull(error_val);
		g_variant_unref(error_val);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_match_empty_input(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("");
	params = pod_test_variant_owned(g_variant_new("(s)", ".*"));

	ret = pod_event_handler_handle_event(handler, "match",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		gboolean matched = FALSE;

		g_variant_lookup(result, "matched", "b", &matched);
		g_assert_true(matched);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_match_no_capture_groups(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("abc");
	params = pod_test_variant_owned(g_variant_new("(s)", "abc"));

	ret = pod_event_handler_handle_event(handler, "match",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		gint32 count = -1;

		g_variant_lookup(result, "count", "i", &count);
		g_assert_cmpint(count, ==, 0);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_match_with_capture_groups(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("version: 3.14.1");
	params = pod_test_variant_owned(g_variant_new("(s)", "(\\d+)\\.(\\d+)\\.(\\d+)"));

	ret = pod_event_handler_handle_event(handler, "match",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *groups;
		gsize n;
		const gchar *g0, *g1, *g2;
		gint32 count = -1;

		g_variant_lookup(result, "count", "i", &count);
		g_assert_cmpint(count, ==, 3);

		groups = g_variant_lookup_value(result, "groups",
		                                G_VARIANT_TYPE_STRING_ARRAY);
		g_assert_nonnull(groups);
		n = g_variant_n_children(groups);
		g_assert_cmpuint(n, ==, 3);

		/* "&s" borrows from @groups; a child value would be a reference */
		g_variant_get_child(groups, 0, "&s", &g0);
		g_variant_get_child(groups, 1, "&s", &g1);
		g_variant_get_child(groups, 2, "&s", &g2);
		g_assert_cmpstr(g0, ==, "3");
		g_assert_cmpstr(g1, ==, "14");
		g_assert_cmpstr(g2, ==, "1");

		g_variant_unref(groups);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_match_named_capture_groups(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("ERROR: disk full");
	params = pod_test_variant_owned(g_variant_new("(s)", "(?P<level>\\w+): (?P<msg>.*)"));

	ret = pod_event_handler_handle_event(handler, "match",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *level_val;
		GVariant *msg_val;

		level_val = g_variant_lookup_value(result, "level",
		                                   G_VARIANT_TYPE_STRING);
		g_assert_nonnull(level_val);
		g_assert_cmpstr(g_variant_get_string(level_val, NULL), ==, "ERROR");
		g_variant_unref(level_val);

		msg_val = g_variant_lookup_value(result, "msg",
		                                 G_VARIANT_TYPE_STRING);
		g_assert_nonnull(msg_val);
		g_assert_cmpstr(g_variant_get_string(msg_val, NULL), ==, "disk full");
		g_variant_unref(msg_val);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_match_unicode_input(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	/* UTF-8 string with accented chars */
	event_data = make_string_event_data("caf\xc3\xa9 cr\xc3\xa8me");
	params = pod_test_variant_owned(g_variant_new("(s)", "caf\xc3\xa9"));

	ret = pod_event_handler_handle_event(handler, "match",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		gboolean matched = FALSE;

		g_variant_lookup(result, "matched", "b", &matched);
		g_assert_true(matched);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_match_special_regex_chars(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("price is $42.00");
	/* Escaped special chars in the pattern */
	params = pod_test_variant_owned(g_variant_new("(s)", "\\$\\d+\\.\\d+"));

	ret = pod_event_handler_handle_event(handler, "match",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		gboolean matched = FALSE;
		GVariant *match_val;

		g_variant_lookup(result, "matched", "b", &matched);
		g_assert_true(matched);

		match_val = g_variant_lookup_value(result, "match",
		                                   G_VARIANT_TYPE_STRING);
		g_assert_nonnull(match_val);
		g_assert_cmpstr(g_variant_get_string(match_val, NULL), ==,
		                "$42.00");
		g_variant_unref(match_val);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_match_case_insensitive(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("Hello WORLD");
	params = pod_test_variant_owned(g_variant_new("(s)", "(?i)hello world"));

	ret = pod_event_handler_handle_event(handler, "match",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		gboolean matched = FALSE;

		g_variant_lookup(result, "matched", "b", &matched);
		g_assert_true(matched);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/* ================================================================== */
/* replace() handler tests                                            */
/* ================================================================== */

static void
test_replace_basic(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("hello world 123");
	params = pod_test_variant_owned(g_variant_new("(ss)", "[0-9]+", "NUM"));

	ret = pod_event_handler_handle_event(handler, "replace",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *val;

		val = g_variant_lookup_value(result, "value",
		                             G_VARIANT_TYPE_STRING);
		g_assert_nonnull(val);
		g_assert_cmpstr(g_variant_get_string(val, NULL), ==,
		                "hello world NUM");
		g_variant_unref(val);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_replace_backreferences(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("John Smith");
	params = pod_test_variant_owned(g_variant_new("(ss)", "(\\w+) (\\w+)", "\\2, \\1"));

	ret = pod_event_handler_handle_event(handler, "replace",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *val;

		val = g_variant_lookup_value(result, "value",
		                             G_VARIANT_TYPE_STRING);
		g_assert_nonnull(val);
		g_assert_cmpstr(g_variant_get_string(val, NULL), ==,
		                "Smith, John");
		g_variant_unref(val);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_replace_no_match(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("no numbers here");
	params = pod_test_variant_owned(g_variant_new("(ss)", "[0-9]+", "X"));

	ret = pod_event_handler_handle_event(handler, "replace",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *val;
		gint32 count = -1;

		val = g_variant_lookup_value(result, "value",
		                             G_VARIANT_TYPE_STRING);
		g_assert_nonnull(val);
		g_assert_cmpstr(g_variant_get_string(val, NULL), ==,
		                "no numbers here");
		g_variant_unref(val);

		g_variant_lookup(result, "count", "i", &count);
		g_assert_cmpint(count, ==, 0);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_replace_empty_replacement(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("hello 42 world");
	params = pod_test_variant_owned(g_variant_new("(ss)", " \\d+ ", " "));

	ret = pod_event_handler_handle_event(handler, "replace",
	                                     event_data, params, &result);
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

static void
test_replace_multiple_matches(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("a1 b2 c3");
	params = pod_test_variant_owned(g_variant_new("(ss)", "[0-9]", "X"));

	ret = pod_event_handler_handle_event(handler, "replace",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *val;
		gint32 count = -1;

		val = g_variant_lookup_value(result, "value",
		                             G_VARIANT_TYPE_STRING);
		g_assert_nonnull(val);
		g_assert_cmpstr(g_variant_get_string(val, NULL), ==, "aX bX cX");
		g_variant_unref(val);

		g_variant_lookup(result, "count", "i", &count);
		g_assert_cmpint(count, ==, 3);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_replace_invalid_regex(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("test");
	params = pod_test_variant_owned(g_variant_new("(ss)", "[invalid", "X"));

	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
	                      "*invalid pattern*");
	ret = pod_event_handler_handle_event(handler, "replace",
	                                     event_data, params, &result);
	g_test_assert_expected_messages();
	/* Invalid regex causes replace to fail, and the result says why */
	g_assert_false(ret);
	g_assert_nonnull(result);
	g_variant_unref(g_variant_ref_sink(result));

	g_object_unref(m);
}

static void
test_replace_empty_input(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("");
	params = pod_test_variant_owned(g_variant_new("(ss)", ".*", "replaced"));

	ret = pod_event_handler_handle_event(handler, "replace",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *val;

		val = g_variant_lookup_value(result, "value",
		                             G_VARIANT_TYPE_STRING);
		g_assert_nonnull(val);
		/* .* matches the empty string, so replacement happens */
		g_assert_nonnull(g_variant_get_string(val, NULL));
		g_variant_unref(val);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/* ================================================================== */
/* split() handler tests                                              */
/* ================================================================== */

static void
test_split_basic(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("a,b,c");
	params = pod_test_variant_owned(g_variant_new("(s)", ","));

	ret = pod_event_handler_handle_event(handler, "split",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *parts;
		gint32 count = -1;

		parts = g_variant_lookup_value(result, "parts",
		                               G_VARIANT_TYPE_STRING_ARRAY);
		g_assert_nonnull(parts);
		g_assert_cmpuint(g_variant_n_children(parts), ==, 3);
		g_variant_unref(parts);

		g_variant_lookup(result, "count", "i", &count);
		g_assert_cmpint(count, ==, 3);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_split_no_match(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("noseparator");
	params = pod_test_variant_owned(g_variant_new("(s)", ","));

	ret = pod_event_handler_handle_event(handler, "split",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *parts;
		gint32 count = -1;

		parts = g_variant_lookup_value(result, "parts",
		                               G_VARIANT_TYPE_STRING_ARRAY);
		g_assert_nonnull(parts);
		g_assert_cmpuint(g_variant_n_children(parts), ==, 1);
		g_variant_unref(parts);

		g_variant_lookup(result, "count", "i", &count);
		g_assert_cmpint(count, ==, 1);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_split_single_char_delimiter(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("a-b-c");
	/* Split on single character */
	params = pod_test_variant_owned(g_variant_new("(s)", "-"));

	ret = pod_event_handler_handle_event(handler, "split",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *parts;
		gint32 count = -1;

		parts = g_variant_lookup_value(result, "parts",
		                               G_VARIANT_TYPE_STRING_ARRAY);
		g_assert_nonnull(parts);
		g_assert_cmpuint(g_variant_n_children(parts), ==, 3);
		g_variant_unref(parts);

		g_variant_lookup(result, "count", "i", &count);
		g_assert_cmpint(count, ==, 3);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_split_empty_input(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("");
	params = pod_test_variant_owned(g_variant_new("(s)", ","));

	ret = pod_event_handler_handle_event(handler, "split",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_split_consecutive_delimiters(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("a,,b,,,c");
	params = pod_test_variant_owned(g_variant_new("(s)", ","));

	ret = pod_event_handler_handle_event(handler, "split",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *parts;
		gint32 count = -1;

		parts = g_variant_lookup_value(result, "parts",
		                               G_VARIANT_TYPE_STRING_ARRAY);
		g_assert_nonnull(parts);
		/* a, empty, b, empty, empty, c = 6 parts */
		g_assert_cmpuint(g_variant_n_children(parts), ==, 6);
		g_variant_unref(parts);

		g_variant_lookup(result, "count", "i", &count);
		g_assert_cmpint(count, ==, 6);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/* ================================================================== */
/* find_all() handler tests                                           */
/* ================================================================== */

static void
test_find_all_multiple(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("abc 123 def 456 ghi");
	params = pod_test_variant_owned(g_variant_new("(s)", "[0-9]+"));

	ret = pod_event_handler_handle_event(handler, "find_all",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *matches;
		gint32 count = -1;

		matches = g_variant_lookup_value(result, "matches",
		                                 G_VARIANT_TYPE_STRING_ARRAY);
		g_assert_nonnull(matches);
		g_assert_cmpuint(g_variant_n_children(matches), ==, 2);
		g_variant_unref(matches);

		g_variant_lookup(result, "count", "i", &count);
		g_assert_cmpint(count, ==, 2);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_find_all_no_matches(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("no numbers here");
	params = pod_test_variant_owned(g_variant_new("(s)", "[0-9]+"));

	ret = pod_event_handler_handle_event(handler, "find_all",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *matches;
		gint32 count = -1;

		matches = g_variant_lookup_value(result, "matches",
		                                 G_VARIANT_TYPE_STRING_ARRAY);
		g_assert_nonnull(matches);
		g_assert_cmpuint(g_variant_n_children(matches), ==, 0);
		g_variant_unref(matches);

		g_variant_lookup(result, "count", "i", &count);
		g_assert_cmpint(count, ==, 0);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_find_all_single_match(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("hello 42 world");
	params = pod_test_variant_owned(g_variant_new("(s)", "[0-9]+"));

	ret = pod_event_handler_handle_event(handler, "find_all",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		gint32 count = -1;

		g_variant_lookup(result, "count", "i", &count);
		g_assert_cmpint(count, ==, 1);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/* ================================================================== */
/* extract_named() handler tests                                      */
/* ================================================================== */

static void
test_extract_named_basic(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("2026-03-07 ERROR disk full");
	params = pod_test_variant_owned(g_variant_new("(s)",
	                       "(?P<date>\\S+) (?P<level>\\w+) (?P<msg>.*)"));

	ret = pod_event_handler_handle_event(handler, "extract_named",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		gboolean matched = FALSE;
		GVariant *v;

		g_variant_lookup(result, "matched", "b", &matched);
		g_assert_true(matched);

		v = g_variant_lookup_value(result, "date", G_VARIANT_TYPE_STRING);
		g_assert_nonnull(v);
		g_assert_cmpstr(g_variant_get_string(v, NULL), ==, "2026-03-07");
		g_variant_unref(v);

		v = g_variant_lookup_value(result, "level", G_VARIANT_TYPE_STRING);
		g_assert_nonnull(v);
		g_assert_cmpstr(g_variant_get_string(v, NULL), ==, "ERROR");
		g_variant_unref(v);

		v = g_variant_lookup_value(result, "msg", G_VARIANT_TYPE_STRING);
		g_assert_nonnull(v);
		g_assert_cmpstr(g_variant_get_string(v, NULL), ==, "disk full");
		g_variant_unref(v);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_extract_named_no_named_groups(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("abc 123");
	/* Pattern with unnamed groups only */
	params = pod_test_variant_owned(g_variant_new("(s)", "(\\w+) (\\d+)"));

	ret = pod_event_handler_handle_event(handler, "extract_named",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		gboolean matched = FALSE;

		g_variant_lookup(result, "matched", "b", &matched);
		g_assert_true(matched);
		/* No named keys to look up — just matched should be set */
	}

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_extract_named_mixed_groups(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("version 3.14");
	/* Mix of named and unnamed groups */
	params = pod_test_variant_owned(g_variant_new("(s)", "(\\w+) (?P<version>[\\d.]+)"));

	ret = pod_event_handler_handle_event(handler, "extract_named",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		gboolean matched = FALSE;
		GVariant *v;

		g_variant_lookup(result, "matched", "b", &matched);
		g_assert_true(matched);

		v = g_variant_lookup_value(result, "version",
		                           G_VARIANT_TYPE_STRING);
		g_assert_nonnull(v);
		g_assert_cmpstr(g_variant_get_string(v, NULL), ==, "3.14");
		g_variant_unref(v);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

static void
test_extract_named_no_match(void)
{
	GObject *m;
	PodEventHandler *handler;
	GVariant *event_data;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_REGEX_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	event_data = make_string_event_data("no match here");
	params = pod_test_variant_owned(g_variant_new("(s)", "(?P<num>\\d+)"));

	ret = pod_event_handler_handle_event(handler, "extract_named",
	                                     event_data, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		gboolean matched = TRUE;

		g_variant_lookup(result, "matched", "b", &matched);
		g_assert_false(matched);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/* ================================================================== */
/* main                                                                */
/* ================================================================== */

/* ------------------------------------------------------------------ */
/* Texts a pattern cannot be decided on                                */
/* ------------------------------------------------------------------ */

static void
test_regex_undecided(void)
{
	static const PodTestFilterCase cases[] = {
		{ "regex->match(\"" POD_TEST_ORDER "\")",
		  "who", "ann" },
		{ "regex->replace(\"" POD_TEST_ORDER "\", \"x\")",
		  "count", "1" },
		{ "regex->split(\"" POD_TEST_ORDER "\")",
		  "count", "4" },
		{ "regex->find_all(\"" POD_TEST_ORDER "\")",
		  "count", "1" },
		{ "regex->extract_named(\"" POD_TEST_ORDER "\")",
		  "who", "ann" }
	};

	pod_test_filter_undecided(POD_TYPE_REGEX_MODULE, cases, G_N_ELEMENTS(cases));
}

/*
 * Breaks if who sends texts that cannot be decided can turn a pod off, or
 * open a breaker, for everybody else's. Three and five of them did.
 */
static void
test_regex_undecided_not_counted(void)
{
	static const gchar *const breaker[] = {
		"", " circuit_breaker(threshold: 3, reset: \"1h\")"
	};
	g_autofree gchar *evil = POD_TEST_EVIL;
	guint             timeout;
	guint             i;
	guint             k;

	for (timeout = 0; timeout <= 30; timeout += 30)
		for (i = 0; i < G_N_ELEMENTS(breaker); i++)
		{
			g_autoptr(PodEngine)  engine = pod_engine_new();
			g_autoptr(GError)     error = NULL;
			g_autofree gchar     *dsl = NULL;
			PodModuleManager     *manager;
			PodEventSource       *source;

			pod_config_set_handler_timeout_seconds(
				pod_engine_get_config(engine), timeout);
			manager = pod_engine_get_module_manager(engine);
			pod_module_manager_register(manager,
				POD_MODULE(pod_mock_event_source_new()));
			pod_module_manager_register(manager,
				g_object_new(POD_TYPE_REGEX_MODULE, NULL));
			dsl = g_strdup_printf("pod m = mock_source->New();\n"
				"m->on_x => regex->match(\"" POD_TEST_UNSOUND
				"\")%s;\n", breaker[i]);
			pod_engine_parse_dsl(engine, dsl, &error);
			g_assert_no_error(error);
			pod_engine_start_embedded(engine, &error);
			g_assert_no_error(error);
			source = POD_EVENT_SOURCE(pod_pod_get_source(
				pod_engine_get_pod(engine, "m")));

			for (k = 0; k <= 20; k++)
			{
				PodTestQuiet      quiet;
				g_autofree gchar *said = NULL;
				PodFilterOutcome  outcome;
				gboolean          finished;

				pod_test_quiet_begin(&quiet);
				if (k < 20)
				{
					g_autoptr(GVariant) data = NULL;

					/* An ordinary event, whose failures
					 * count against the pod. */
					data = g_variant_ref_sink(
						g_variant_new_parsed(
							"{'body': <%s>}",
							evil));
					pod_mock_event_source_fire(
						POD_MOCK_EVENT_SOURCE(source),
						"on_x", data);
				}
				finished = pod_engine_dispatch_filter(
					engine, source, "on_x",
					g_variant_new_parsed("{'body': <%s>}",
						k < 20 ? evil : "hello!"),
					NULL, &outcome, NULL, NULL);
				said = pod_test_quiet_end(&quiet);
				g_assert_true(finished);
				g_assert_cmpint(outcome, ==,
				                k < 20 ? POD_FILTER_FAILED
				                       : POD_FILTER_RAN);
			}
			pod_engine_stop(engine);
		}
}

/* Breaks if finding a great many matches takes time by the square of them,
 * which no check of the pattern can see: this took half a second and more. */
static void
test_regex_many_matches(void)
{
	static const struct
	{
		const gchar *handler;
		gint         count;
	} cases[] = {
		{ "replace", 40960 }, { "split", 40961 }, { "find_all", 40960 }
	};
	g_autofree gchar         *text = pod_test_text("1 ", 80 * 1024, "");
	g_autoptr(PodRegexModule) module = g_object_new(POD_TYPE_REGEX_MODULE,
	                                                NULL);
	g_autoptr(GVariant)       data = NULL;
	g_autoptr(GVariant)       params = NULL;
	guint                     i;

	data = g_variant_ref_sink(g_variant_new_parsed("{'body': <%s>}", text));
	params = g_variant_ref_sink(g_variant_new("(ss)", "1", "x"));
	for (i = 0; i < G_N_ELEMENTS(cases); i++)
	{
		g_autoptr(GVariant) result = NULL;
		gint64              used;
		gint                count = 0;

		used = pod_test_cpu_ms();
		g_assert_true(pod_event_handler_handle_event(
			POD_EVENT_HANDLER(module), cases[i].handler, data, params,
			&result));
		used = pod_test_cpu_ms() - used;
		g_variant_take_ref(result);
		g_test_message("%s: %d ms", cases[i].handler, (gint)used);
		g_assert_true(g_variant_lookup(result, "count", "i", &count));
		g_assert_cmpint(count, ==, cases[i].count);
		g_assert_cmpint(used, <, POD_TEST_CPU_LIMIT(200));
	}
}

/* The same where patterns cannot be compiled to machine code. */
static void
test_regex_many_matches_without_jit(void)
{
	if (POD_TEST_WITHOUT_JIT(60))
		test_regex_many_matches();
}

/*
 * Breaks if what a handler leaves behind when it cannot tell reads as an
 * answer: with no timeout it is captured, and a try's on_error may ask it.
 */
static void
test_regex_undecided_result(void)
{
	static const gchar *const handlers[] = {
		"match", "replace", "split", "find_all", "extract_named"
	};
	g_autofree gchar         *evil = POD_TEST_EVIL;
	g_autoptr(PodRegexModule) module = g_object_new(POD_TYPE_REGEX_MODULE,
	                                                NULL);
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS(handlers); i++)
	{
		g_autoptr(GVariant)  params = NULL;
		g_autoptr(GVariant)  data = NULL;
		g_autoptr(GVariant)  result = NULL;
		g_autoptr(GVariant)  why = NULL;
		g_autofree gchar    *said = NULL;
		PodTestQuiet         quiet;
		gboolean             ok;

		params = g_variant_ref_sink(
			g_variant_new("(ss)", POD_TEST_UNSOUND, "x"));
		data = g_variant_ref_sink(
			g_variant_new_parsed("{'body': <%s>}", evil));
		pod_test_quiet_begin(&quiet);
		ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(module),
		                                    handlers[i], data, params,
		                                    &result);
		said = pod_test_quiet_end(&quiet);
		g_assert_false(ok);
		g_assert_nonnull(result);
		g_variant_take_ref(result);
		g_assert_cmpuint(g_variant_n_children(result), ==, 1);
		why = g_variant_lookup_value(result, "error",
		                             G_VARIANT_TYPE_STRING);
		g_assert_nonnull(why);
	}
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	/* GType / boilerplate */
	g_test_add_func("/regex-module/type-registration",
	                test_regex_type_registration);
	g_test_add_func("/regex-module/instance-type",
	                test_regex_instance_type);
	g_test_add_func("/regex-module/get-name",
	                test_regex_get_name);
	g_test_add_func("/regex-module/get-description",
	                test_regex_get_description);
	g_test_add_func("/regex-module/supported-handlers",
	                test_regex_supported_handlers);
	g_test_add_func("/regex-module/handler-count",
	                test_regex_handler_count);
	g_test_add_func("/regex-module/activate",
	                test_regex_activate);
	g_test_add_func("/regex-module/unknown-event",
	                test_regex_unknown_event);

	/* match() handler */
	g_test_add_func("/regex-module/match/basic",
	                test_match_basic);
	g_test_add_func("/regex-module/match/finds-the-value-key",
	                test_match_finds_the_value_key);
	g_test_add_func("/regex-module/match/prefers-value-over-first-string",
	                test_match_prefers_value_over_the_first_string);
	g_test_add_func("/regex-module/match/no-match",
	                test_match_no_match);
	g_test_add_func("/regex-module/match/invalid-regex",
	                test_match_invalid_regex);
	g_test_add_func("/regex-module/match/empty-input",
	                test_match_empty_input);
	g_test_add_func("/regex-module/match/no-capture-groups",
	                test_match_no_capture_groups);
	g_test_add_func("/regex-module/match/with-capture-groups",
	                test_match_with_capture_groups);
	g_test_add_func("/regex-module/match/named-capture-groups",
	                test_match_named_capture_groups);
	g_test_add_func("/regex-module/match/unicode-input",
	                test_match_unicode_input);
	g_test_add_func("/regex-module/match/special-regex-chars",
	                test_match_special_regex_chars);
	g_test_add_func("/regex-module/match/case-insensitive",
	                test_match_case_insensitive);

	/* replace() handler */
	g_test_add_func("/regex-module/replace/basic",
	                test_replace_basic);
	g_test_add_func("/regex-module/replace/backreferences",
	                test_replace_backreferences);
	g_test_add_func("/regex-module/replace/no-match",
	                test_replace_no_match);
	g_test_add_func("/regex-module/replace/empty-replacement",
	                test_replace_empty_replacement);
	g_test_add_func("/regex-module/replace/multiple-matches",
	                test_replace_multiple_matches);
	g_test_add_func("/regex-module/replace/invalid-regex",
	                test_replace_invalid_regex);
	g_test_add_func("/regex-module/replace/empty-input",
	                test_replace_empty_input);

	/* split() handler */
	g_test_add_func("/regex-module/split/basic",
	                test_split_basic);
	g_test_add_func("/regex-module/split/no-match",
	                test_split_no_match);
	g_test_add_func("/regex-module/split/single-char-delimiter",
	                test_split_single_char_delimiter);
	g_test_add_func("/regex-module/split/empty-input",
	                test_split_empty_input);
	g_test_add_func("/regex-module/split/consecutive-delimiters",
	                test_split_consecutive_delimiters);

	/* find_all() handler */
	g_test_add_func("/regex-module/find-all/multiple",
	                test_find_all_multiple);
	g_test_add_func("/regex-module/find-all/no-matches",
	                test_find_all_no_matches);
	g_test_add_func("/regex-module/find-all/single-match",
	                test_find_all_single_match);

	/* extract_named() handler */
	g_test_add_func("/regex-module/extract-named/basic",
	                test_extract_named_basic);
	g_test_add_func("/regex-module/extract-named/no-named-groups",
	                test_extract_named_no_named_groups);
	g_test_add_func("/regex-module/extract-named/mixed-groups",
	                test_extract_named_mixed_groups);
	g_test_add_func("/regex-module/extract-named/no-match",
	                test_extract_named_no_match);

	g_test_add_func("/regex-module/undecided/outcome", test_regex_undecided);
	g_test_add_func("/regex-module/undecided/not-counted",
	                test_regex_undecided_not_counted);
	g_test_add_func("/regex-module/many-matches", test_regex_many_matches);
	g_test_add_func("/regex-module/many-matches-without-jit",
	                test_regex_many_matches_without_jit);
	g_test_add_func("/regex-module/undecided/result",
	                test_regex_undecided_result);

	return g_test_run();
}
