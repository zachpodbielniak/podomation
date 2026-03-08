/*
 * test-event-name-match.c - Unit tests for event_name_matches()
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * Tests the event name pattern matching function that supports
 * exact, glob, and regex matching modes.
 */

#include <podomation.h>
#include <string.h>

/*
 * event_name_matches is a static function in pod-engine.c.
 * Include the source directly to access it.
 */
#include "../src/core/pod-engine.c"

/* ------------------------------------------------------------------ */
/* Test: exact match still works (regression)                          */
/* ------------------------------------------------------------------ */

static void
test_exact_match(void)
{
	g_assert_true(event_name_matches("on_tick", "on_tick"));
	g_assert_true(event_name_matches("on_message", "on_message"));
}

/* ------------------------------------------------------------------ */
/* Test: exact match fails for non-equal names                         */
/* ------------------------------------------------------------------ */

static void
test_exact_no_match(void)
{
	g_assert_false(event_name_matches("on_tick", "on_tock"));
	g_assert_false(event_name_matches("on_tick", "on_tick2"));
}

/* ------------------------------------------------------------------ */
/* Test: glob on_* matches on_tick, on_message                         */
/* ------------------------------------------------------------------ */

static void
test_glob_star(void)
{
	g_assert_true(event_name_matches("on_*", "on_tick"));
	g_assert_true(event_name_matches("on_*", "on_message"));
	g_assert_true(event_name_matches("on_*", "on_anything"));
}

/* ------------------------------------------------------------------ */
/* Test: glob on_* doesn't match off_tick                              */
/* ------------------------------------------------------------------ */

static void
test_glob_star_no_match(void)
{
	g_assert_false(event_name_matches("on_*", "off_tick"));
	g_assert_false(event_name_matches("on_*", "ON_tick"));
}

/* ------------------------------------------------------------------ */
/* Test: glob on_t?ck matches on_tick but not on_track                 */
/* ------------------------------------------------------------------ */

static void
test_glob_question_mark(void)
{
	g_assert_true(event_name_matches("on_t?ck", "on_tick"));
	g_assert_true(event_name_matches("on_t?ck", "on_tock"));
	g_assert_false(event_name_matches("on_t?ck", "on_track"));
	g_assert_false(event_name_matches("on_t?ck", "on_tck"));
}

/* ------------------------------------------------------------------ */
/* Test: regex /on_(tick|tock)/ matches both                           */
/* ------------------------------------------------------------------ */

static void
test_regex_alternation(void)
{
	g_assert_true(event_name_matches("/on_(tick|tock)/", "on_tick"));
	g_assert_true(event_name_matches("/on_(tick|tock)/", "on_tock"));
	g_assert_false(event_name_matches("/on_(tick|tock)/", "on_tack"));
}

/* ------------------------------------------------------------------ */
/* Test: regex /^on_/ matches on_anything                              */
/* ------------------------------------------------------------------ */

static void
test_regex_anchor(void)
{
	g_assert_true(event_name_matches("/^on_/", "on_anything"));
	g_assert_true(event_name_matches("/^on_/", "on_"));
	g_assert_false(event_name_matches("/^on_/", "off_tick"));
}

/* ------------------------------------------------------------------ */
/* Test: invalid regex doesn't crash                                   */
/* ------------------------------------------------------------------ */

static void
test_regex_invalid_no_crash(void)
{
	/* Invalid regex pattern — should return FALSE without crashing */
	g_assert_false(event_name_matches("/[invalid/", "on_tick"));
}

/* ------------------------------------------------------------------ */
/* Test: pattern with no special chars is exact match                  */
/* ------------------------------------------------------------------ */

static void
test_plain_pattern_exact(void)
{
	/* No *, ?, or / delimiters — treated as exact match */
	g_assert_true(event_name_matches("on_tick", "on_tick"));
	g_assert_false(event_name_matches("on_tick", "on_tock"));
}

/* ------------------------------------------------------------------ */
/* Test: empty regex // never matches                                  */
/* ------------------------------------------------------------------ */

static void
test_regex_empty(void)
{
	g_assert_false(event_name_matches("//", "on_tick"));
	g_assert_false(event_name_matches("//", ""));
}

/* ------------------------------------------------------------------ */
/* Test: NULL arguments                                                */
/* ------------------------------------------------------------------ */

static void
test_null_args(void)
{
	g_assert_false(event_name_matches(NULL, "on_tick"));
	g_assert_false(event_name_matches("on_tick", NULL));
	g_assert_false(event_name_matches(NULL, NULL));
}

/* ------------------------------------------------------------------ */
/* Test: glob with multiple wildcards                                  */
/* ------------------------------------------------------------------ */

static void
test_glob_multiple_wildcards(void)
{
	g_assert_true(event_name_matches("*_tick", "on_tick"));
	g_assert_true(event_name_matches("*_tick", "off_tick"));
	g_assert_true(event_name_matches("*_*", "on_tick"));
	g_assert_false(event_name_matches("*_tick", "on_tock"));
}

/* ------------------------------------------------------------------ */
/* Test: regex with character classes                                   */
/* ------------------------------------------------------------------ */

static void
test_regex_char_classes(void)
{
	g_assert_true(event_name_matches("/on_[a-z]+/", "on_tick"));
	g_assert_false(event_name_matches("/^on_[A-Z]+$/", "on_tick"));
	g_assert_true(event_name_matches("/^on_[A-Z]+$/", "on_TICK"));
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/event-name-match/exact-match",
	                test_exact_match);
	g_test_add_func("/event-name-match/exact-no-match",
	                test_exact_no_match);
	g_test_add_func("/event-name-match/glob-star",
	                test_glob_star);
	g_test_add_func("/event-name-match/glob-star-no-match",
	                test_glob_star_no_match);
	g_test_add_func("/event-name-match/glob-question-mark",
	                test_glob_question_mark);
	g_test_add_func("/event-name-match/regex-alternation",
	                test_regex_alternation);
	g_test_add_func("/event-name-match/regex-anchor",
	                test_regex_anchor);
	g_test_add_func("/event-name-match/regex-invalid-no-crash",
	                test_regex_invalid_no_crash);
	g_test_add_func("/event-name-match/plain-exact",
	                test_plain_pattern_exact);
	g_test_add_func("/event-name-match/regex-empty",
	                test_regex_empty);
	g_test_add_func("/event-name-match/null-args",
	                test_null_args);
	g_test_add_func("/event-name-match/glob-multiple-wildcards",
	                test_glob_multiple_wildcards);
	g_test_add_func("/event-name-match/regex-char-classes",
	                test_regex_char_classes);

	return g_test_run();
}
