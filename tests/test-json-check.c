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

#include "core/pod-json-private.h"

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

/* pod_json_parse() of the whole of a string. */
static JsonNode *
parse(const gchar *text, gsize max_bytes, GError **error)
{
	return pod_json_parse(text, strlen(text), max_bytes, error);
}

/* Breaks if the three refusals are not told apart, which a listener needs
 * to answer 413 or 400, or if the order of them changes. */
static void
test_parse_errors(void)
{
	g_autofree gchar   *collide = pod_test_names("{", "\"", "\":1", ",", "}",
	                                             10000, TRUE);
	g_autoptr(JsonNode) node = NULL;
	g_autoptr(GError)   error = NULL;
	static const gchar *const not_json[] = { "{", "nul", " ", "\n\t",
	                                         "// x" };
	guint               i;

	node = parse("{\"a\":[1]}", 9, &error);
	g_assert_no_error(error);
	g_assert_cmpint(json_node_get_node_type(node), ==, JSON_NODE_OBJECT);
	g_clear_pointer(&node, json_node_unref);

	/* One byte over, whatever the text is. */
	g_assert_null(parse("{\"a\":[1]}", 8, &error));
	g_assert_error(error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE);
	g_clear_error(&error);
	g_assert_null(parse(collide, 8, &error));
	g_assert_error(error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE);
	g_clear_error(&error);

	g_assert_null(parse(collide, G_MAXSIZE, &error));
	g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
	g_clear_error(&error);

	for (i = 0; i < G_N_ELEMENTS(not_json); i++)
	{
		g_assert_null(parse(not_json[i], 100, &error));
		g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
		g_clear_error(&error);
	}
	g_assert_null(parse(collide, 100000000, NULL));
}

/* Breaks if an empty text, or one with a NUL, gets to json-glib. */
static void
test_parse_empty_and_nul(void)
{
	static const gchar  nul[] = "[1]\0[2]";
	g_autoptr(GError)   error = NULL;

	g_assert_null(pod_json_parse("", 0, 100, &error));
	g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_clear_error(&error);
	g_assert_null(pod_json_parse(NULL, 0, 100, &error));
	g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_clear_error(&error);

	g_assert_null(pod_json_parse(nul, sizeof(nul) - 1, 100, &error));
	g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_clear_error(&error);
	/* One at the end, which json-glib would not mind. */
	g_assert_null(pod_json_parse(nul, 4, 100, &error));
	g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_clear_error(&error);
	g_assert_false(pod_json_check_length(nul, sizeof(nul) - 1, &error));
	g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
}

/* Breaks if the form with a length reads past it, or differs from the one
 * without. Every text is a block of its own of exactly its length, so that
 * AddressSanitizer sees one byte too many. */
static void
test_check_length(void)
{
	static const gchar *const texts[] = {
		"[1]", "/* x", "/*", "/", "//", "\"", "\"\\", "\"\\u12", "{\"a\":",
		"[1] /* a */", "/ x / [1]", "'", "[\"\\ud83d"
	};
	g_autofree gchar *collide = pod_test_names("{", "\"", "\":1", ",", "}",
	                                           10000, TRUE);
	gsize             length = strlen(collide);
	g_autofree gchar *bare = g_memdup2(collide, length);
	guint             i;

	for (i = 0; i < G_N_ELEMENTS(texts); i++)
	{
		gsize             n = strlen(texts[i]);
		g_autofree gchar *copy = g_memdup2(texts[i], n);
		g_autoptr(JsonNode) node = NULL;

		g_assert_true(pod_json_check_length(copy, n, NULL));
		node = pod_json_parse(copy, n, 100, NULL);
	}
	g_assert_false(pod_json_check_length(bare, length, NULL));
	g_assert_false(pod_json_check(collide, NULL));
	g_assert_true(pod_json_check_length(NULL, 0, NULL));
}

/*
 * The largest text of colliding names that the check lets through, for a
 * text of about @size bytes: what is left is filled with a string, which
 * costs nothing but its length. Returns how many names it has.
 */
static gchar *
slowest_passing(gsize size, guint *n_names)
{
	guint low = 0;
	guint high = (guint)(size / 12);

	while (low < high)
	{
		guint              mid = low + (high - low + 1) / 2;
		g_autofree gchar  *names = pod_test_names("{", "\"", "\":1", ",", "",
		                                          mid, TRUE);
		gsize              have = strlen(names);
		g_autoptr(GString) text = g_string_new(names);
		gsize              i;

		g_string_append(text, ",\"pad\":\"");
		for (i = have + 10; i < size; i++)
			g_string_append_c(text, 'x');
		g_string_append(text, "\"}");
		if (have < size && pod_json_check(text->str, NULL))
			low = mid;
		else
			high = mid - 1;
	}

	{
		g_autofree gchar *names = pod_test_names("{", "\"", "\":1", ",", "",
		                                         low, TRUE);
		GString          *text = g_string_new(names);
		gsize             i;

		g_string_append(text, ",\"pad\":\"");
		for (i = strlen(names) + 10; i < size; i++)
			g_string_append_c(text, 'x');
		g_string_append(text, "\"}");
		*n_names = low;
		return g_string_free(text, FALSE);
	}
}

/* Not a pass or a fail: how long the worst that passes takes. Run with
 * -m perf. */
static void
test_slowest_passing(void)
{
	static const gsize sizes[] = { 64 << 10, 256 << 10, 1 << 20, 2 << 20 };
	guint              i;

	if (!g_test_perf())
	{
		g_test_skip("timing; run with -m perf");
		return;
	}
	for (i = 0; i < G_N_ELEMENTS(sizes); i++)
	{
		guint               names = 0;
		g_autofree gchar   *text = slowest_passing(sizes[i], &names);
		g_autoptr(JsonNode) node = NULL;
		g_autoptr(GError)   error = NULL;
		gint64              check = pod_test_cpu_ms();
		gint64              from;

		g_assert_true(pod_json_check(text, NULL));
		check = pod_test_cpu_ms() - check;
		from  = pod_test_cpu_ms();
		node  = parse(text, G_MAXSIZE, &error);
		g_assert_no_error(error);
		g_test_message("%" G_GSIZE_FORMAT " KB: %u colliding names; check "
		               "%" G_GINT64_FORMAT " ms, parse %" G_GINT64_FORMAT
		               " ms of thread CPU", sizes[i] >> 10, names, check,
		               pod_test_cpu_ms() - from);
	}
}

/* --- The parts of a text that is not parsed --- */

/* Each element of the array at "a" is what json-glib has at that place. */
static void
compare_elements(const gchar *text)
{
	static const gchar *const path[] = { "a", NULL };
	g_autoptr(JsonParser) parser = json_parser_new();
	g_autoptr(GError)     error = NULL;
	PodJsonSpans          spans;
	PodJsonSpan           span;
	JsonArray            *array;
	guint                 n = 0;

	json_parser_load_from_data(parser, text, -1, &error);
	g_assert_no_error(error);
	array = json_object_get_array_member(
		json_node_get_object(json_parser_get_root(parser)), "a");

	g_assert_true(pod_json_elements(text, strlen(text), path, &spans));
	while (pod_json_spans_next(&spans, &span))
	{
		g_autoptr(JsonNode) node = NULL;

		node = pod_json_parse(span.value, span.length, G_MAXSIZE, &error);
		g_assert_no_error(error);
		g_assert_cmpuint(n, <, json_array_get_length(array));
		g_assert_true(json_node_equal(node,
			json_array_get_element(array, n)));
		n++;
	}
	g_assert_false(spans.broken);
	g_assert_cmpuint(n, ==, json_array_get_length(array));
}

static void
random_value(GString *text, guint depth)
{
	static const gchar *const leaves[] = {
		"1", "-2.5e3", "true", "null", "\"\"", "\"}\"", "\"]{[\"",
		"\"a\\\"]\"", "\"\\\\\"", "\"\\\\\\\"}\"", "\"//\"", "\"/*\"",
		"\"\\u005d\"", "'}\"]'"
	};
	static const gchar *const space[] = { "", " ", "\n", "/* ]} \" */", "/x\"]/" };
	guint n = (guint)g_test_rand_int_range(0, 4);
	gint  kind = depth < 4 ? g_test_rand_int_range(0, 4) : 0;
	guint i;

	g_string_append(text, space[g_test_rand_int_range(0, G_N_ELEMENTS(space))]);
	if (kind < 2)
		g_string_append(text,
			leaves[g_test_rand_int_range(0, G_N_ELEMENTS(leaves))]);
	else
	{
		g_string_append_c(text, kind == 2 ? '[' : '{');
		for (i = 0; i < n; i++)
		{
			if (i > 0)
				g_string_append_c(text, ',');
			if (kind == 3)
				g_string_append_printf(text, "\"%u}]\\\"\":", i);
			random_value(text, depth + 1);
		}
		g_string_append_c(text, kind == 2 ? ']' : '}');
	}
	g_string_append(text, space[g_test_rand_int_range(0, G_N_ELEMENTS(space))]);
}

static void
test_spans_agree(void)
{
	guint round;

	compare_elements("{\"a\":[]}");
	compare_elements(" {\"b\":{\"a\":[9]},\"a\":[1],\"\\u0061\":[\"}\",{\"]\":\"\\\"\"}]} ");
	for (round = 0; round < 3000; round++)
	{
		g_autoptr(GString) text = g_string_new("{\"x\":");
		guint              n = (guint)g_test_rand_int_range(0, 6);
		guint              i;

		random_value(text, 0);
		g_string_append(text, ",\"a\":[");
		for (i = 0; i < n; i++)
		{
			if (i > 0)
				g_string_append_c(text, ',');
			random_value(text, 0);
		}
		g_string_append(text, "]}");
		compare_elements(text->str);
	}
}

static void
test_spans_broken(void)
{
	static const gchar *const path[] = { "r", "a", NULL };
	static const gchar *const broken[] = {
		"", "{", "{\"r\":{\"a\":[1,]}}", "{\"r\":{\"a\":[1 2]}}",
		"{\"r\":{\"a\":[1}}}", "{\"r\":{\"a\":[\"]}}", "{\"r\":{\"a\":[{}}}",
		"{\"r\":{\"a\":[]}} x", "{\"r\":{\"a\":[]}", "{\"r\" {}}",
		"{\"r\":{\"a\":[]},}", "{r:{}}", "{\"r\":}", "{\"r\":{\"a\":[]]}"
	};
	static const gchar *const absent[] = {
		"{}", "[]", "{\"r\":1}", "{\"r\":[]}", "{\"r\":{}}",
		"{\"r\":{\"a\":{}}}", "{\"r\":{\"a\":\"x\"}}", "{\"rr\":{\"a\":[1]}}"
	};
	PodJsonSpans spans;
	PodJsonSpan  span;
	guint        i;

	for (i = 0; i < G_N_ELEMENTS(broken); i++)
		if (pod_json_elements(broken[i], strlen(broken[i]), path, &spans))
			g_error("taken apart: %s", broken[i]);
	for (i = 0; i < G_N_ELEMENTS(absent); i++)
	{
		g_assert_true(pod_json_elements(absent[i], strlen(absent[i]),
		                                path, &spans));
		g_assert_false(pod_json_spans_next(&spans, &span));
	}
}

/* Deeper than json-glib goes: said of that element, and got past. */
static void
test_spans_deep(void)
{
	static const gchar *const path[] = { "a", NULL };
	g_autoptr(GString) text = g_string_new("{\"a\":[");
	PodJsonSpans       spans;
	PodJsonSpan        span;
	guint              i;

	for (i = 0; i < 100000; i++)
		g_string_append_c(text, '[');
	for (i = 0; i < 100000; i++)
		g_string_append_c(text, ']');
	g_string_append(text, ",7]}");

	g_assert_true(pod_json_elements(text->str, text->len, path, &spans));
	g_assert_true(pod_json_spans_next(&spans, &span));
	g_assert_true(span.deep);
	g_assert_true(pod_json_spans_next(&spans, &span));
	g_assert_false(span.deep);
	g_assert_cmpuint(span.length, ==, 1);
	g_assert_false(pod_json_spans_next(&spans, &span));
}

/* One budget for many texts, measured in steps. */
static void
test_shared_budget(void)
{
	g_autofree gchar *dear = pod_test_names("{", "\"", "\":1", ",", "}",
	                                        2000, TRUE);
	g_autofree gchar *cheap = pod_test_names("{", "\"", "\":1", ",", "}",
	                                         500, FALSE);
	guint64           spare = POD_KEY_STEPS_MIN;
	guint64           after;
	guint             taken = 0;
	guint             i;

	for (i = 0; i < 100; i++)
	{
		g_autoptr(JsonNode) node = pod_json_parse_shared(dear,
			strlen(dear), G_MAXSIZE, &spare, NULL);

		taken += node != NULL;
	}
	g_assert_cmpuint(taken, ==, 1);
	g_assert_cmpuint(spare, ==, 0);
	after = spare;
	{
		g_autoptr(JsonNode) node = pod_json_parse_shared(cheap,
			strlen(cheap), G_MAXSIZE, &spare, NULL);

		g_assert_nonnull(node);
	}
	g_assert_cmpuint(spare, ==, after);
}

/* Objects that are too small to be counted at once add up. */
static void
test_small_objects(void)
{
	g_autofree gchar  *one = pod_test_names("{", "\"", "\":1", ",", "}",
	                                        256, TRUE);
	g_autofree gchar  *plain = pod_test_names("{", "\"", "\":1", ",", "}",
	                                          200, FALSE);
	g_autoptr(GString) colliding = g_string_new("[");
	g_autoptr(GString) ordinary = g_string_new("[");
	g_autoptr(GError)  error = NULL;
	guint              i;

	for (i = 0; i < 222; i++)
		g_string_append_printf(colliding, "%s%s", i > 0 ? "," : "", one);
	g_string_append_c(colliding, ']');
	/* All in one place they would be past the budget, and ordinary names are
	 * not. */
	for (i = 0; i < 1000; i++)
		g_string_append_printf(ordinary, "%s%s", i > 0 ? "," : "", plain);
	g_string_append_c(ordinary, ']');
	g_assert_cmpuint(1000 * 200 * 199 / 2, >,
	                 POD_KEY_STEPS_MIN + ordinary->len);

	g_assert_true(pod_json_check(ordinary->str, &error));
	g_assert_no_error(error);
	g_assert_false(pod_json_check(colliding->str, &error));
	g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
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
	g_test_add_func("/json-check/parse-errors", test_parse_errors);
	g_test_add_func("/json-check/parse-empty-and-nul", test_parse_empty_and_nul);
	g_test_add_func("/json-check/check-length", test_check_length);
	g_test_add_func("/json-check/slowest-passing", test_slowest_passing);

	g_test_add_func("/json-check/spans-agree", test_spans_agree);
	g_test_add_func("/json-check/spans-broken", test_spans_broken);
	g_test_add_func("/json-check/spans-deep", test_spans_deep);
	g_test_add_func("/json-check/shared-budget", test_shared_budget);
	g_test_add_func("/json-check/small-objects", test_small_objects);
	return g_test_run();
}
