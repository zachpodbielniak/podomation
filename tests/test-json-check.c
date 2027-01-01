/*
 * test-json-check.c - JSON that somebody else wrote
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <json-glib/json-glib.h>
#include <string.h>

#include "pod-test-cpu.h"

/* What json-glib says of it. */
static gboolean
json_glib_takes(const gchar *text)
{
	g_autoptr(JsonParser) parser = json_parser_new();

	return json_parser_load_from_data(parser, text, -1, NULL);
}

static void
compare(const gchar *text)
{
	gboolean want = json_glib_takes(text);

	if (pod_json_is_valid(text) != want)
		g_error("json-glib %s: %s", want ? "takes" : "refuses", text);
	g_assert_true(pod_json_check(text, NULL));
}

/* Breaks if something that json-glib is particular about, or lax, is taken
 * for the other. */
static void
test_particular(void)
{
	static const gchar *const texts[] = {
		"", " ", "null", "nul", "true false", "1", "-1", "-", "01", "1.",
		"1.5e3", "1e", "1e+5", "1+5", ".5", "{}", "[]", "{} {}", "{}[]",
		"{},", "[1,]", "[,1]", "[1 2]", "{\"a\":1}", "{\"a\":1,}",
		"{\"a\" 1}", "{\"a\":}", "{a:1}", "{'a':1}", "{\"\":1}", "{'':1}",
		"{\"a\":1 \"b\":2}", "{\"a\":1 2}", "[\"a\nb\"]", "[\"a\tb\"]",
		"[\"a\001b\"]", "[\"\\n\\t\\r\\b\\f\\/\\\\\\\"\"]", "[\"\\x\"]", "[\"\\\303\251\"]", "[\"\\\360\237\230\200a\"]",
		"[\"\\101\"]", "[\"\\8\"]", "[\"\\u0041\"]", "[\"\\u004\"]",
		"[\"\\u00zz\"]", "[\"\\u0000\"]", "{\"\\u0000a\":1}",
		"[\"\\ud83d\\ude00\"]", "[\"\\ud83d\"]", "[\"\\ude00\"]",
		"[\"\\ud83d\\u0041\"]", "[\"\\ud83dxxde00\"]", "[\"\\ud83dx\"]", "[\"\\uffff\"]", "[\"a",
		"[\"a\\", "[\"a\\\"", "['a", "['a\\'b']", "['a\"b']", "[\"a'b\"]",
		"// \"a\n[1]", "//[1]", "/ \" / [1]", "[1] // x", "[1] / x /",
		"/\n\"/ [ / \"/", "/* \" */ [1]", "/* [1]", "/* ' */ {\"a\" /* : */ : 1}", "/",
		"var a = {\"b\":1};", "var a = [1]", "var = 1", "{\"a\":1};",
		"[1];", "\"a\"", "\"a\" \"b\"", "'a'", "[truefalse]", "[a\"b\"]",
		"[1\"b\"]", "[\"a\" \"b\"]", "[\"a\"\"b\"]", "{\"a\"\"b\":1}",
		"\303\251", "[\"\303\251\"]", "[\303\251]", "\357\273\277[1]"
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(texts); i++)
		compare(texts[i]);
	for (i = 1000; i < 1050; i++)
	{
		g_autoptr(GString) deep = g_string_new(NULL);
		guint              k;

		for (k = 0; k < i; k++)
			g_string_append_c(deep, '[');
		for (k = 0; k < i; k++)
			g_string_append_c(deep, ']');
		compare(deep->str);
	}
	g_assert_false(pod_json_is_valid("[\"\377\"]"));
}

/* The same for whatever can be put together of it. */
static void
test_random(void)
{
	static const gchar *const pieces[] = {
		"{", "}", "[", "]", ":", ",", "\"", "'", "\\", "/", "*", "\"a\"",
		"\"b\":", "1", "-", ".5", "e", " ", "\n", "true", "null", "var",
		"u", "\\u0041", "\\ud83d\\ude00", "\\ud83d", "0", "//", "/*", "*/",
		"\303\251", "\001", "=", ";", "x", "\"c\":1", "[1]", "{\"d\":2}"
	};
	guint valid = 0;
	guint i;

	for (i = 0; i < 300000; i++)
	{
		g_autoptr(GString) text = g_string_new(NULL);
		gint               n = g_test_rand_int_range(0, 9);
		gboolean           in = g_test_rand_bit();

		if (in)
			g_string_append(text, "{\"x\":[");
		while (n-- > 0)
			g_string_append(text, pieces[g_test_rand_int_range(
				0, (gint)G_N_ELEMENTS(pieces))]);
		if (in)
			g_string_append(text, "]}");
		compare(text->str);
		valid += pod_json_is_valid(text->str) ? 1 : 0;
	}
	g_test_message("%u valid", valid);
	g_assert_cmpuint(valid, >, 1000);
}

/* Breaks if names that were made to collide, or that repeat, keep json-glib
 * busy, or if ordinary ones are refused however many there are. */
static void
test_names(void)
{
	static const struct
	{
		const gchar *head;
		const gchar *before;
		const gchar *after;
		guint        n;
		gboolean     collide;
		gboolean     passes;
	} cases[] = {
		{ "{", "\"", "\":1", 100000, FALSE, TRUE },
		{ "{", "\"", "\":1", 100, TRUE, TRUE },
		{ "{", "\"", "\":1", 10000, TRUE, FALSE },
		{ "{", "'", "':1", 10000, TRUE, FALSE },
		{ "{", "\"\\u0061", "\" /*:*/ :1", 10000, TRUE, FALSE },
		{ "{", "\"\\n\\/", "\":1", 10000, TRUE, FALSE },
		{ "[[{\"a\":{", "\"", "\":[{}]", 10000, TRUE, FALSE },
		/* They are no names here. */
		{ "[", "\"", "\"", 10000, TRUE, TRUE }
	};
	g_autofree gchar *half = NULL;
	g_autofree gchar *twice = NULL;
	g_autofree gchar *same = NULL;
	g_autoptr(GError) error = NULL;
	guint             i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++)
	{
		/* None ends, which json-glib finds out last of all. */
		g_autofree gchar *text = pod_test_names(
			cases[i].head, cases[i].before, cases[i].after, ",", "",
			cases[i].n, cases[i].collide);
		gint64            from = pod_test_cpu_ms();

		g_assert_cmpint(pod_json_check(text, NULL), ==, cases[i].passes);
		g_assert_cmpint(pod_test_cpu_ms() - from, <, POD_TEST_CPU_LIMIT(400));
	}

	half  = pod_test_names("{", "\"", "\":1", ",", ",", 20000, FALSE);
	twice = pod_test_names(half, "\"", "\":1", ",", "}", 20000, FALSE);
	g_assert_false(pod_json_check(twice, &error));
	g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);

	/* One name again and again is found at once. */
	same = pod_test_names("{", "\"a\":\"", "\"", ",", "}", 50000, FALSE);
	g_assert_true(pod_json_check(same, NULL));
}

/* Breaks if whether a text is valid takes longer for what its names are. */
static void
test_valid_linear(void)
{
	g_autofree gchar *collide = pod_test_names("{", "\"", "\":1", ",", "}",
	                                           30000, TRUE);
	g_autofree gchar *broken = pod_test_names("{", "\"", "\":1", ",", ",}",
	                                          30000, TRUE);
	gint64            from = pod_test_cpu_ms();

	g_assert_true(pod_json_is_valid(collide));
	g_assert_false(pod_json_is_valid(broken));
	g_assert_cmpint(pod_test_cpu_ms() - from, <, POD_TEST_CPU_LIMIT(500));
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/json-check/particular", test_particular);
	g_test_add_func("/json-check/random", test_random);
	g_test_add_func("/json-check/names", test_names);
	g_test_add_func("/json-check/valid-linear", test_valid_linear);

	return g_test_run();
}
