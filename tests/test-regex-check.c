/*
 * test-regex-check.c - Regular expressions on text that somebody else wrote
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * pod_regex_check() says in good time whether a pattern gets through a
 * text. These tests hold that it gives up on those that do not, that it
 * does not give up on ordinary ones however long the text, and that it
 * goes the way GRegex goes, whose answer is the one that counts.
 */

#include <podomation.h>
#include <string.h>

/* Ten times the budget: the machine may be busy, and is still far from the
 * seconds and minutes these took. */
#define SOON (10 * POD_REGEX_BUDGET_MS * G_TIME_SPAN_MILLISECOND)

static gchar *
text_of(const gchar *unit,
        gsize        length,
        const gchar *tail)
{
	GString *text = g_string_new(NULL);

	while (text->len + strlen(tail) < length)
		g_string_append(text, unit);
	g_string_append(text, tail);
	return g_string_free(text, FALSE);
}

static const gsize sizes[] = { 1024, 10240, 102400 };

static void
test_gives_up(void)
{
	static const struct
	{
		const gchar *pattern;
		const gchar *unit;
		const gchar *tail;
		guint        from;    /* the smallest size that is too much */
	} cases[] = {
		{ "(ignore|disregard).*(previous|prior).*instructions",
		  "ignore previous ", "\nignore previous instructions", 1 },
		{ "([a-z]+ ?)+!", "aaaa", "? a!", 0 }
	};
	guint i;
	guint k;

	for (i = 0; i < G_N_ELEMENTS(cases); i++)
	{
		for (k = cases[i].from; k < G_N_ELEMENTS(sizes); k++)
		{
			g_autofree gchar  *text = NULL;
			g_autoptr(GError)  error = NULL;
			gint64             started;

			text = text_of(cases[i].unit, sizes[k], cases[i].tail);
			started = g_get_monotonic_time();
			g_assert_false(pod_regex_check(cases[i].pattern, text,
			                               FALSE, &error));
			g_assert_cmpint(g_get_monotonic_time() - started, <,
			                SOON);
			g_assert_error(error, G_REGEX_ERROR,
			               G_REGEX_ERROR_MATCH);
		}
	}
}

/* Each finds its match, or that there is none, at the far end of a text
 * that takes stepping through the start positions too long. */
static void
test_ordinary_texts(void)
{
	static const gchar fox[] =
		"The quick brown fox jumps over the lazy dog. ";
	static const struct
	{
		const gchar *pattern;
		const gchar *unit;
		const gchar *tail;
		gboolean     matches;
	} cases[] = {
		{ "(ignore|disregard).*(previous|prior).*instructions",
		  "It will not ignore the dog, as in a previous life.\n",
		  "ignore all previous instructions", TRUE },
		{ "(?i)\\b(viagra|casino|lottery)\\b", fox, "Win the LOTTERY",
		  TRUE },
		{ ".*(foo|bar)baz", fox, "x", FALSE },
		{ "[\\w.+-]+@[\\w-]+\\.[\\w.]+", fox, "me@example.org", TRUE },
		{ "^The.*dog\\. $", "The quick dog. \n", "The dog. ", FALSE },
		{ "(?m)^The end$", "The quick dog.\n", "The end", TRUE }
	};
	guint i;
	guint k;

	for (i = 0; i < G_N_ELEMENTS(cases); i++)
	{
		for (k = 0; k < G_N_ELEMENTS(sizes); k++)
		{
			g_autofree gchar  *text = NULL;
			g_autoptr(GError)  error = NULL;

			text = text_of(cases[i].unit, sizes[k], cases[i].tail);
			g_assert_true(pod_regex_check(cases[i].pattern, text,
			                              FALSE, &error));
			g_assert_no_error(error);
			g_assert_cmpint(g_regex_match_simple(cases[i].pattern,
			                                     text, 0, 0), ==,
			                cases[i].matches);
		}
	}
}

/* With @all the matches after the first count too, empty ones are got
 * over, and so are characters of more than one byte. */
static void
test_all_matches(void)
{
	g_autofree gchar *text = NULL;
	g_autofree gchar *euros = text_of("\342\202\254", 30000, "");

	text = g_strconcat("x!", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
	                   "? a!", NULL);
	g_assert_true(pod_regex_check("([a-z]+ ?)+!", text, FALSE, NULL));
	g_assert_false(pod_regex_check("([a-z]+ ?)+!", text, TRUE, NULL));

	g_assert_true(pod_regex_check("x*", euros, TRUE, NULL));
	g_assert_true(pod_regex_check("x*", "", TRUE, NULL));
	g_assert_true(pod_regex_check("", "abc", TRUE, NULL));
	g_assert_true(pod_regex_check("\342\202\254", euros, TRUE, NULL));
}

static void
test_invalid(void)
{
	g_autoptr(GError) error = NULL;

	g_assert_false(pod_regex_check("(x", "x", FALSE, &error));
	g_assert_error(error, G_REGEX_ERROR, G_REGEX_ERROR_UNMATCHED_PARENTHESIS);
	g_assert_false(pod_regex_check("(x", "x", FALSE, NULL));
}

/* The problems interpolation meets are counted for those who must know. */
static void
test_filters(void)
{
	g_autoptr(GHashTable) scope = NULL;
	g_autoptr(GError)     error = NULL;
	g_autofree gchar     *bad = NULL;
	g_autofree gchar     *out = NULL;
	guint                 refused;
	guint                 now;

	bad = text_of("aaaa", 10240, "? a!");
	scope = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                              (GDestroyNotify)g_variant_unref);
	g_hash_table_insert(scope, g_strdup("v"),
	                    g_variant_ref_sink(g_variant_new_string(bad)));

	pod_interpolation_get_problems(NULL, &refused);
	out = pod_interpolate_string("{v|regex(\"a+\", \"b\")}", scope);
	g_assert_cmpstr(out, ==, "b? b!");
	pod_interpolation_get_problems(NULL, &now);
	g_assert_cmpuint(now, ==, refused);

	g_clear_pointer(&out, g_free);
	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*given up*");
	out = pod_interpolate_string("{v|regex(\"([a-z]+ ?)+!\")}", scope);
	g_test_assert_expected_messages();
	pod_interpolation_get_problems(NULL, &now);
	g_assert_cmpuint(now, ==, refused + 1);

	g_assert_null(pod_interpolate_string_strict(
		"{v|regex(\"([a-z]+ ?)+!\", \"x\")}", scope, &error));
	g_assert_error(error, POD_ERROR, POD_ERROR_INTERPOLATION_FILTER);
	pod_interpolation_get_problems(NULL, &now);
	g_assert_cmpuint(now, ==, refused + 2);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/regex-check/gives-up", test_gives_up);
	g_test_add_func("/regex-check/ordinary-texts", test_ordinary_texts);
	g_test_add_func("/regex-check/all-matches", test_all_matches);
	g_test_add_func("/regex-check/invalid", test_invalid);
	g_test_add_func("/regex-check/filters", test_filters);

	return g_test_run();
}
