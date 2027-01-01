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
#include <sys/mman.h>
#include <unistd.h>

#include "core/pod-regex-private.h"

#include "pod-test-cpu.h"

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

static const gchar *const pieces[] = {
	"a", "b", "A", "1", " ", ",", "\n", "\r\n", "\303\251", "\342\202\254",
	"ab", "aXb", "\\", "$"
};

static gchar *
random_text(void)
{
	GString *text = g_string_new(NULL);
	gint     n = g_test_rand_int_range(0, 14);

	while (n-- > 0)
		g_string_append(text, pieces[g_test_rand_int_range(
			0, (gint)G_N_ELEMENTS(pieces))]);
	return g_string_free(text, FALSE);
}

static gchar **
gregex_find_all(GRegex      *regex,
                const gchar *text)
{
	g_autoptr(GMatchInfo) match = NULL;
	GPtrArray            *found = g_ptr_array_new();

	g_regex_match(regex, text, 0, &match);
	while (g_match_info_matches(match))
	{
		g_ptr_array_add(found, g_match_info_fetch(match, 0));
		g_match_info_next(match, NULL);
	}
	g_ptr_array_add(found, NULL);
	return (gchar **)g_ptr_array_free(found, FALSE);
}

/* Breaks if finding, splitting or replacing makes something else of a text
 * than GRegex does. */
static void
test_same_as_gregex(void)
{
	static const gchar *const patterns[] = {
		"a", "b*", "", "x*", "(a)|(b)", "(?=[A-Z0-9])", "(?<=a)", "\\b",
		"(a)?(b)?", "^", "$", "(?m)^", "(?m)$", "(?<x>a)(?<y>.)?",
		"(a)(?=(.*))", "\\s*", "[^a]", "(?i)a(x)?b", "\\R", ".", "(?s).",
		"a\\Kb", "a\\K", "(?J)(?:(?<n>a)|(?<n>b))", "\\X", ",|\\n",
		"(?|(a)|(b))(1)?", "\303\251", "(?:(a)|b)*", "\\G.", "\\z",
		"(1)|()", "(?<!b)a|"
	};
	static const gchar *const replacements[] = {
		"", "x", "\\0", "<\\1>", "\\2\\1", "\\g<0>\\0", "\\U\\0\\E\\0",
		"\\l\\0", "\\u\\1-\\2", "\\g<x>\\g<y>\\g<n>", "\\n\\t\\x41",
		"\\x{20ac}\\1", "\\", "\\g<", "\\9", "\303\251\\Ua\\1b", "\\g<1>",
		"\\LAB\\0CD"
	};
	guint matched = 0;
	guint i;

	for (i = 0; i < 60000; i++)
	{
		const gchar       *pattern;
		const gchar       *replacement;
		g_autofree gchar  *text = random_text();
		g_autoptr(GRegex)  regex = NULL;
		g_autoptr(GError)  error = NULL;
		g_autoptr(GError)  error_was = NULL;
		g_auto(GStrv)      found = NULL;
		g_auto(GStrv)      found_was = NULL;
		g_auto(GStrv)      parts = NULL;
		g_auto(GStrv)      parts_were = NULL;
		g_autofree gchar  *out = NULL;
		g_autofree gchar  *out_was = NULL;
		guint              count = G_MAXUINT;

		pattern = patterns[g_test_rand_int_range(
			0, (gint)G_N_ELEMENTS(patterns))];
		replacement = replacements[g_test_rand_int_range(
			0, (gint)G_N_ELEMENTS(replacements))];
		regex = g_regex_new(pattern, 0, 0, NULL);
		g_assert_nonnull(regex);

		found = pod_regex_find_all(pattern, text, i % 2 == 0, &error);
		g_assert_no_error(error);
		found_was = gregex_find_all(regex, text);
		g_assert_cmpstrv(found, found_was);
		matched += g_strv_length(found);

		parts = pod_regex_split(pattern, text, &error);
		g_assert_no_error(error);
		parts_were = g_regex_split(regex, text, 0);
		g_assert_cmpstrv(parts, parts_were);

		out = pod_regex_replace(pattern, text, replacement, &count,
		                        &error);
		out_was = g_regex_replace(regex, text, -1, 0, replacement, 0,
		                          &error_was);
		g_assert_cmpstr(out, ==, out_was);
		g_assert_cmpuint(count, ==, g_strv_length(found_was));
		if (error_was == NULL)
			g_assert_no_error(error);
		else
			g_assert_error(error, error_was->domain, error_was->code);
	}
	g_assert_cmpuint(matched, >, 10000);
}

/* Breaks if a great many matches take time by the square of them where
 * patterns cannot be compiled to machine code. */
static void
test_without_jit(void)
{
	g_autofree gchar      *text = NULL;
	g_autoptr(GHashTable)  scope = NULL;
	g_autofree gchar      *filtered = NULL;
	g_autofree gchar      *strict = NULL;
	gint64                 from;

	if (!POD_TEST_WITHOUT_JIT(60))
		return;

	text  = text_of("1 ", 100 * 1024, "");
	scope = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                              (GDestroyNotify)g_variant_unref);
	g_hash_table_insert(scope, g_strdup("v"),
	                    g_variant_ref_sink(g_variant_new_string(text)));

	from     = pod_test_cpu_ms();
	filtered = pod_interpolate_string("{v|replace(\"1 \", \"ab\")}", scope);
	strict   = pod_interpolate_string_strict("{v|replace(\"1 \", \"ab\")}",
	                                         scope, NULL);
	g_assert_cmpint(pod_test_cpu_ms() - from, <, POD_TEST_CPU_LIMIT(200));
	g_assert_cmpuint(strlen(filtered), ==, strlen(text));
	g_assert_true(g_str_has_prefix(filtered, "abab"));
	g_assert_cmpstr(strict, ==, filtered);

	g_clear_pointer(&filtered, g_free);
	from     = pod_test_cpu_ms();
	filtered = pod_interpolate_string("{v|regex(\"(1) \", \"a\\1\")}",
	                                  scope);
	g_assert_cmpint(pod_test_cpu_ms() - from, <, POD_TEST_CPU_LIMIT(400));
	g_assert_cmpuint(strlen(filtered), ==, strlen(text));
}

/* Breaks if replace() finds other places than the pattern it was, an empty
 * one among them. */
static void
test_replace_filter(void)
{
	static const gchar *const found[] = {
		"", "a", "ab", " ", "\303\251", "aa", ".", "1 a", "$"
	};
	guint i;

	for (i = 0; i < 20000; i++)
	{
		const gchar          *what = found[g_test_rand_int_range(
			0, (gint)G_N_ELEMENTS(found))];
		g_autofree gchar     *text = random_text();
		g_autofree gchar     *escaped = g_regex_escape_string(what, -1);
		g_autofree gchar     *call = NULL;
		g_autofree gchar     *got = NULL;
		g_autofree gchar     *was = NULL;
		g_autoptr(GRegex)     regex = g_regex_new(escaped, 0, 0, NULL);
		g_autoptr(GHashTable) scope = NULL;

		scope = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
		                              (GDestroyNotify)g_variant_unref);
		g_hash_table_insert(scope, g_strdup("v"), g_variant_ref_sink(
			g_variant_new_string(text)));
		call = g_strdup_printf("{v|replace(\"%s\", \"<\\1>\")}", what);
		got  = pod_interpolate_string(call, scope);
		was  = g_regex_replace_literal(regex, text, -1, 0, "<\\1>", 0,
		                               NULL);
		g_assert_cmpstr(got, ==, was);
	}
}

/* Breaks if a text that machine code has too little stack for is not matched
 * the slower way: GRegex does that. */
static void
test_small_stack(void)
{
	g_autofree gchar  *text = text_of("ab", 100 * 1000, "!");
	g_autoptr(GError)  error = NULL;
	g_auto(GStrv)      found = NULL;

	found = pod_regex_find_all("(?:(a)|b)*!", text, FALSE, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(g_strv_length(found), ==, 1);
	g_assert_cmpstr(found[0], ==, text);
}

/* Breaks if what is made of a text grows without end: here every match has
 * all the rest of it in a group. */
static void
test_output_bounded(void)
{
	g_autofree gchar  *text = text_of("aaaa", 8 * 1000, "");
	g_autoptr(GError)  error = NULL;
	g_autofree gchar  *out = NULL;

	out = pod_regex_replace("(?s)(?=(.*))a", text, "\\1", NULL, &error);
	g_assert_null(out);
	g_assert_error(error, G_REGEX_ERROR, G_REGEX_ERROR_MATCH);
	g_assert_nonnull(strstr(error->message, "too much"));
}

/* @text in memory that ends (or begins) where no other may be read. */
static gchar *
guarded_new(const gchar *text,
            gboolean     at_end)
{
	gsize  page = (gsize)sysconf(_SC_PAGESIZE);
	gsize  size = strlen(text) + 1;
	gchar *pages;

	pages = mmap(NULL, 3 * page, PROT_READ | PROT_WRITE,
	             MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	g_assert_true(pages != MAP_FAILED);
	g_assert_cmpint(mprotect(pages, page, PROT_NONE), ==, 0);
	g_assert_cmpint(mprotect(pages + 2 * page, page, PROT_NONE), ==, 0);
	pages += at_end ? 2 * page - size : page;
	memcpy(pages, text, size);
	return pages;
}

static void
guarded_free(gchar *text)
{
	gsize page = (gsize)sysconf(_SC_PAGESIZE);

	munmap((gchar *)((gsize)text & ~(page - 1)) - page, 3 * page);
}

/* Breaks if a text or a pattern that is not UTF-8 is stepped through as if
 * it were, past its end or its beginning, or is found not to match. */
static void
test_not_utf8(void)
{
	static const struct
	{
		const gchar *pattern;
		const gchar *text;
	} cases[] = {
		{ "a*", "\x80\x80\x80" }, { "a*", "\xf0" }, { "a*", "ab\xf0" },
		{ "b", "a\x80" }, { "^a", "a\xff" }, { "", "\xc3" },
		{ "\xf0", "abc" }, { "[\xf0", "abc" }, { "a|\x80", "a" }
	};
	guint i;
	guint how;

#define REFUSED(call)                                                   \
	G_STMT_START {                                                  \
		g_autoptr(GError) error = NULL;                         \
		g_assert_false(call);                                   \
		g_assert_error(error, G_REGEX_ERROR,                    \
		               G_REGEX_ERROR_MATCH);                    \
		g_assert_true(g_utf8_validate(error->message, -1, NULL)); \
	} G_STMT_END

	for (i = 0; i < G_N_ELEMENTS(cases); i++)
	{
		for (how = 0; how < 2; how++)
		{
			gchar *pattern = guarded_new(cases[i].pattern, how);
			gchar *text = guarded_new(cases[i].text, how);

			REFUSED(pod_regex_check(pattern, text, FALSE, &error));
			REFUSED(pod_regex_check(pattern, text, TRUE, &error));
			REFUSED(pod_regex_find_all(pattern, text, TRUE, &error));
			REFUSED(pod_regex_find_all(pattern, text, FALSE,
			                           &error));
			REFUSED(pod_regex_split(pattern, text, &error));
			REFUSED(pod_regex_replace(pattern, text, "x", NULL,
			                          &error));
			REFUSED(pod_regex_match_within(pattern, text, NULL,
			                               &error));
			REFUSED(pod_regex_replace_within(pattern, text, "x",
			                                 &error));
			guarded_free(pattern);
			guarded_free(text);
		}
	}
#undef REFUSED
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

	g_test_add_func("/regex-check/same-as-gregex", test_same_as_gregex);
	g_test_add_func("/regex-check/without-jit", test_without_jit);
	g_test_add_func("/regex-check/replace-filter", test_replace_filter);
	g_test_add_func("/regex-check/small-stack", test_small_stack);
	g_test_add_func("/regex-check/output-bounded", test_output_bounded);

	g_test_add_func("/regex-check/not-utf8", test_not_utf8);

	return g_test_run();
}
