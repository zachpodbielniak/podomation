/*
 * test-journal-module.c - Unit tests for PodJournalModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <glib/gstdio.h>
#include <string.h>

#include "pod-test-cpu.h"
#include "pod-test-quiet.h"

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/journal/pod-journal-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_journal_module_type_registration(void)
{
	GType type;

	type = pod_journal_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodJournalModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_TYPE_JOURNAL_MODULE macro matches get_type()              */
/* ------------------------------------------------------------------ */

static void
test_journal_module_type_macro(void)
{
	g_assert_true(POD_TYPE_JOURNAL_MODULE == pod_journal_module_get_type());
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_journal_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_JOURNAL_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: constructor creates a valid object with correct type casts     */
/* ------------------------------------------------------------------ */

static void
test_journal_module_new_basic(void)
{
	PodJournalModule *m;

	m = pod_journal_module_new("UNIT=sshd.service");
	g_assert_nonnull(m);
	g_assert_true(POD_IS_JOURNAL_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: constructor with NULL match does not crash                    */
/* ------------------------------------------------------------------ */

static void
test_journal_module_new_null_match(void)
{
	PodJournalModule *m;

	m = pod_journal_module_new(NULL);
	g_assert_nonnull(m);
	g_assert_true(POD_IS_JOURNAL_MODULE(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "journal"                              */
/* ------------------------------------------------------------------ */

static void
test_journal_module_get_name(void)
{
	PodJournalModule *m;
	const gchar *name;

	m = pod_journal_module_new("UNIT=test.service");
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "journal");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL string                       */
/* ------------------------------------------------------------------ */

static void
test_journal_module_get_description(void)
{
	PodJournalModule *m;
	const gchar *desc;

	m = pod_journal_module_new(NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events includes "on_entry"                      */
/* ------------------------------------------------------------------ */

static void
test_journal_module_supported_events(void)
{
	PodJournalModule *m;
	const gchar *const *events;
	gboolean found_on_entry = FALSE;
	gint i;

	m = pod_journal_module_new(NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_entry") == 0)
			found_on_entry = TRUE;
	}

	g_assert_true(found_on_entry);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events list is NULL-terminated with exactly 1 entry */
/* ------------------------------------------------------------------ */

static void
test_journal_module_supported_events_count(void)
{
	PodJournalModule *m;
	const gchar *const *events;
	gint count = 0;

	m = pod_journal_module_new(NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 1);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_JOURNAL                  */
/* ------------------------------------------------------------------ */

static void
test_journal_module_event_kind(void)
{
	PodJournalModule *m;
	PodEventKind kind;

	m = pod_journal_module_new(NULL);
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_JOURNAL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: match-filter property round-trip via g_object_get             */
/* ------------------------------------------------------------------ */

static void
test_journal_module_property_match_filter(void)
{
	PodJournalModule *m;
	gchar *val = NULL;

	m = pod_journal_module_new("UNIT=sshd.service");

	g_object_get(m, "match-filter", &val, NULL);
	g_assert_cmpstr(val, ==, "UNIT=sshd.service");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: match-filter property is NULL when constructed with NULL       */
/* ------------------------------------------------------------------ */

static void
test_journal_module_property_null_match(void)
{
	PodJournalModule *m;
	gchar *val = NULL;

	m = pod_journal_module_new(NULL);

	g_object_get(m, "match-filter", &val, NULL);
	g_assert_null(val);
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: module is not an event handler                                */
/* ------------------------------------------------------------------ */

static void
test_journal_module_not_event_handler(void)
{
	PodJournalModule *m;

	m = pod_journal_module_new(NULL);
	g_assert_false(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_journal_module_activate(void)
{
	PodJournalModule *m;
	gboolean result;

	m = pod_journal_module_new(NULL);
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: repeated get_type calls return the same GType                 */
/* ------------------------------------------------------------------ */

static void
test_journal_module_type_stable(void)
{
	GType a, b;

	a = pod_journal_module_get_type();
	b = pod_journal_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_journal_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_journal_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: empty string match filter is stored correctly                  */
/* ------------------------------------------------------------------ */

static void
test_journal_module_empty_match(void)
{
	PodJournalModule *m;
	gchar *val = NULL;

	m = pod_journal_module_new("");

	g_object_get(m, "match-filter", &val, NULL);
	g_assert_cmpstr(val, ==, "");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* match_pattern, with a journalctl of the test's own                   */
/* ------------------------------------------------------------------ */

#define UNSOUND "([a-z]+ ?)+!"

/* A module that reads @lines, each a MESSAGE as JSON, and what it fires. */
typedef struct
{
	gchar            *dir;
	gchar            *path;      /* PATH as it was */
	PodJournalModule *module;
	GPtrArray        *got;       /* "message" or "message?" if undecided */
	gboolean          whole;     /* whether not to cut them to 8 letters */
} Journal;

static void
on_entry(PodEventSource *source,
         const gchar    *name,
         GVariant       *data,
         gpointer        user_data)
{
	Journal     *j = user_data;
	const gchar *message = NULL;
	gboolean     undecided = FALSE;

	(void)source;

	g_assert_cmpstr(name, ==, "on_entry");
	g_assert_true(g_variant_lookup(data, "message", "&s", &message));
	g_assert_true(g_variant_lookup(data, "undecided", "b", &undecided));
	g_ptr_array_add(j->got, g_strdup_printf("%.*s%s",
	                                        j->whole ? -1 : 8, message,
	                                        undecided ? "?" : ""));
}

static void
journal_init(Journal     *j,
             const gchar *pattern,
             const gchar *lines)
{
	g_autoptr(GError)  error = NULL;
	g_autofree gchar  *script = NULL;
	g_autofree gchar  *entries = NULL;
	g_autofree gchar  *text = NULL;
	g_autofree gchar  *path = NULL;

	j->dir = g_dir_make_tmp("pod-journal-XXXXXX", &error);
	g_assert_no_error(error);
	script = g_build_filename(j->dir, "journalctl", NULL);
	entries = g_build_filename(j->dir, "entries", NULL);
	text = g_strdup_printf("#!/bin/sh\nexec cat '%s'\n", entries);
	g_assert_true(g_file_set_contents(entries, lines, -1, NULL));
	g_assert_true(g_file_set_contents(script, text, -1, NULL));
	g_assert_cmpint(g_chmod(script, 0700), ==, 0);
	j->path = g_strdup(g_getenv("PATH"));
	path = g_strconcat(j->dir, ":", j->path, NULL);
	g_setenv("PATH", path, TRUE);

	j->whole = FALSE;
	j->got = g_ptr_array_new_with_free_func(g_free);
	j->module = pod_journal_module_new(NULL);
	j->module->match_pattern = g_strdup(pattern);
	g_signal_connect(j->module, "event-fired", G_CALLBACK(on_entry), j);
	pod_event_source_start(POD_EVENT_SOURCE(j->module), NULL, &error);
	g_assert_no_error(error);
}

static void
journal_clear(Journal *j)
{
	g_autofree gchar *script = g_build_filename(j->dir, "journalctl", NULL);
	g_autofree gchar *entries = g_build_filename(j->dir, "entries", NULL);

	pod_event_source_stop(POD_EVENT_SOURCE(j->module));
	while (g_main_context_iteration(NULL, FALSE))
		;
	g_object_unref(j->module);
	g_ptr_array_unref(j->got);
	g_setenv("PATH", j->path, TRUE);
	g_unlink(script);
	g_unlink(entries);
	g_rmdir(j->dir);
	g_free(j->path);
	g_free(j->dir);
}

static gboolean
on_late(gpointer data)
{
	*(gboolean *)data = TRUE;
	return G_SOURCE_REMOVE;
}

/* Runs the main loop until the entry @last has come, for 5 s at most. */
static void
journal_run(Journal     *j,
            const gchar *last)
{
	gboolean late = FALSE;
	guint    timeout = g_timeout_add(5000, on_late, &late);

	while (!late && (j->got->len == 0 ||
	                 strcmp(g_ptr_array_index(j->got, j->got->len - 1),
	                        last) != 0))
		g_main_context_iteration(NULL, TRUE);
	g_assert_false(late);
	g_source_remove(timeout);
}

static void
append_entry(GString     *lines,
             const gchar *message)
{
	g_string_append_printf(lines, "{\"MESSAGE\":\"%s\",\"_PID\":\"1\"}\n",
	                       message);
}

/* A text UNSOUND is not decided on, beginning with the number @i. */
static void
append_evil(GString *lines,
            guint    i)
{
	g_autoptr(GString) text = g_string_new(NULL);

	g_string_append_printf(text, "%03u ", i);
	while (text->len < 1024)
		g_string_append(text, "aaaa");
	g_string_append(text, "? a!");
	append_entry(lines, text->str);
}

/*
 * Breaks if an entry that match_pattern cannot be decided on is dropped, or
 * does not say what it is; if one that is known not to match gets through;
 * or if they no longer come in the order they were logged in.
 */
static void
test_journal_module_undecided(void)
{
	static const gchar *const want[] = {
		"yes!", "000 aaaa?", "001 aaaa?", "?", "last!"
	};
	g_autoptr(GString)  lines = g_string_new(NULL);
	g_autofree gchar   *said = NULL;
	PodTestQuiet        quiet;
	Journal             j;
	guint               i;

	append_entry(lines, "yes!");
	append_entry(lines, "no");
	append_evil(lines, 0);
	append_evil(lines, 1);
	append_entry(lines, "NO!");
	/* What journalctl has for a message that is too long for it. */
	g_string_append(lines, "{\"MESSAGE\":null}\n");
	g_string_append(lines, "no entry\n");
	append_entry(lines, "last!");

	pod_test_quiet_begin(&quiet);
	journal_init(&j, UNSOUND, lines->str);
	journal_run(&j, "last!");
	said = pod_test_quiet_end(&quiet);

	g_assert_cmpuint(j.got->len, ==, G_N_ELEMENTS(want));
	for (i = 0; i < G_N_ELEMENTS(want); i++)
		g_assert_cmpstr(g_ptr_array_index(j.got, i), ==, want[i]);
	g_assert_nonnull(strstr(said, "match_pattern is undecided"));
	g_assert_nonnull(strstr(said, "was given up after 50 ms"));
	journal_clear(&j);
}

/* Breaks if, without a match_pattern, an entry whose text is missing looks
 * like one with an empty message. */
static void
test_journal_module_missing_text(void)
{
	static const gchar lines[] =
		"{\"MESSAGE\":[104,105,255]}\n"
		"{\"MESSAGE\":null}\n"
		"{\"MESSAGE\":\"\"}\n"
		"{\"MESSAGE\":\"last!\"}\n";
	static const gchar *const want[] = { "?", "?", "", "last!" };
	Journal j;
	guint   i;

	journal_init(&j, NULL, lines);
	journal_run(&j, "last!");
	g_assert_cmpuint(j.got->len, ==, G_N_ELEMENTS(want));
	for (i = 0; i < G_N_ELEMENTS(want); i++)
		g_assert_cmpstr(g_ptr_array_index(j.got, i), ==, want[i]);
	journal_clear(&j);
}

/*
 * Breaks if the pattern is tried on the main loop's thread, or if a flood of
 * entries that it is not decided on holds up those behind them for 50 ms
 * each: journal_run() would give up at a hundred.
 */
static void
test_journal_module_flood(void)
{
	g_autoptr(GString)  lines = g_string_new(NULL);
	g_autofree gchar   *said = NULL;
	PodTestQuiet        quiet;
	Journal             j;
	gint64              used;
	guint               i;

	for (i = 0; i < 300; i++)
		append_evil(lines, i);
	g_string_append(lines, "{\"MESSAGE\":\"last!\"}\n");

	pod_test_quiet_begin(&quiet);
	journal_init(&j, UNSOUND, lines->str);
	used = pod_test_cpu_ms();
	journal_run(&j, "last!?");
	used = pod_test_cpu_ms() - used;
	said = pod_test_quiet_end(&quiet);

	g_test_message("main thread: %" G_GINT64_FORMAT " ms", used);
	g_assert_cmpuint(j.got->len, ==, 301);
	g_assert_cmpint(used, <, UNDECIDED_MAX * POD_REGEX_BUDGET_MS / 2);
	g_assert_nonnull(strstr(said, "untried"));
	journal_clear(&j);
}

/* Breaks if whoever logs something that is not text, or a field twice, puts
 * a critical into the log for it, or hides it. */
static void
test_journal_module_not_text(void)
{
	static const gchar lines[] =
		"{\"MESSAGE\":[104,105,255],\"PRIORITY\":\"3\"}\n"
		"{\"MESSAGE\":\"abc!\",\"_PID\":[\"1\",\"2\"],\"PRIORITY\":3,"
		"\"_SYSTEMD_UNIT\":{},\"SYSLOG_IDENTIFIER\":null}\n"
		"{\"MESSAGE\":{\"a\":1}}\n"
		"{\"MESSAGE\":7}\n"
		"{\"MESSAGE\":\"last!\"}\n";
	static const gchar *const want[] = { "?", "abc!", "?", "?", "last!" };
	Journal j;
	guint   i;

	/* Not quietly: a critical ends the test. */
	journal_init(&j, UNSOUND, lines);
	journal_run(&j, "last!");
	g_assert_cmpuint(j.got->len, ==, G_N_ELEMENTS(want));
	for (i = 0; i < G_N_ELEMENTS(want); i++)
		g_assert_cmpstr(g_ptr_array_index(j.got, i), ==, want[i]);
	journal_clear(&j);
}

/* Breaks if an entry that a worker has is fired after the source was
 * stopped, or if the two then share something that one has freed. */
static void
test_journal_module_stop_while_trying(void)
{
	g_autoptr(GString)  lines = g_string_new(NULL);
	guint               i;

	for (i = 0; i < 3; i++)
		append_evil(lines, i);

	for (i = 0; i < 20; i++)
	{
		g_autofree gchar *said = NULL;
		PodTestQuiet      quiet;
		gboolean          late = FALSE;
		Journal           j;
		guint             got;

		pod_test_quiet_begin(&quiet);
		journal_init(&j, UNSOUND, lines->str);
		g_timeout_add(5 * i, on_late, &late);
		while (!late)
			g_main_context_iteration(NULL, TRUE);
		got = j.got->len;
		pod_event_source_stop(POD_EVENT_SOURCE(j.module));
		late = FALSE;
		g_timeout_add(70, on_late, &late);
		while (!late)
			g_main_context_iteration(NULL, TRUE);
		said = pod_test_quiet_end(&quiet);
		g_assert_cmpuint(j.got->len, ==, got);
		journal_clear(&j);
	}
}

/* Breaks if the main loop reads an entry's JSON, or if an entry that is too
 * long for it is held in memory, dropped, or taken for an ordinary one. */
static void
test_journal_module_long_lines(void)
{
	g_autoptr(GString) lines = g_string_new(NULL);
	g_autoptr(GString) most = NULL;
	Journal            j;
	gint64             used;
	guint              i;
	guint              k;

	/* Fields that whoever logged it made up, 14 MB of them. */
	g_string_append(lines, "{\"MESSAGE\":\"first!\"");
	for (i = 0; i < 1000; i++)
	{
		g_string_append_printf(lines, ",\"FIELD%u\":\"", i);
		for (k = 0; k < 2400; k++)
			g_string_append(lines, "\\u0001");
		g_string_append_c(lines, '"');
	}
	g_string_append(lines, "}\n");

	/* As long as is read, and together a second's work for json-glib. */
	most = g_string_new("1");
	while (most->len < 900 * 1024)
		g_string_append(most, ",{}");
	for (i = 0; i < 4; i++)
		g_string_append_printf(lines,
			"{\"MESSAGE\":\"%02u\",\"FIELD\":[%s]}\n", i, most->str);
	g_string_append(lines, "{\"MESSAGE\":\"last!\"}\n");

	journal_init(&j, NULL, lines->str);
	used = pod_test_cpu_ms();
	journal_run(&j, "last!");
	used = pod_test_cpu_ms() - used;
	g_test_message("main thread: %" G_GINT64_FORMAT " ms", used);

	g_assert_cmpuint(j.got->len, ==, 6);
	g_assert_cmpstr(g_ptr_array_index(j.got, 0), ==, "?");
	for (i = 0; i < 4; i++)
	{
		g_autofree gchar *want = g_strdup_printf("%02u", i);

		g_assert_cmpstr(g_ptr_array_index(j.got, i + 1), ==, want);
	}
	/* To read 18 MB from the pipe, and no more than that. */
	g_assert_cmpint(used, <, POD_TEST_CPU_LIMIT(200));
	journal_clear(&j);
}

/* Breaks if journalctl is not asked for the fields that are used, and for
 * none but them. */
static void
test_journal_module_fields(void)
{
	static const gchar script[] =
		"#!/bin/sh\nprintf '{\"MESSAGE\":\"%s\"}\\n' \"$*\"\n";
	g_autofree gchar *path = NULL;
	Journal           j;
	const gchar      *said;

	journal_init(&j, NULL, "");
	path = g_build_filename(j.dir, "journalctl", NULL);
	g_assert_true(g_file_set_contents(path, script, -1, NULL));
	pod_event_source_stop(POD_EVENT_SOURCE(j.module));
	pod_event_source_start(POD_EVENT_SOURCE(j.module), NULL, NULL);
	j.whole = TRUE;
	while (j.got->len == 0)
		g_main_context_iteration(NULL, TRUE);
	said = g_ptr_array_index(j.got, 0);
	g_assert_nonnull(strstr(said, "--output=json"));
	g_assert_nonnull(strstr(said, "--output-fields=MESSAGE,PRIORITY,"
	                              "SYSLOG_IDENTIFIER,_PID,_SYSTEMD_UNIT"));
	journal_clear(&j);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/journal-module/type-registration",
	                test_journal_module_type_registration);
	g_test_add_func("/journal-module/type-macro",
	                test_journal_module_type_macro);
	g_test_add_func("/journal-module/register",
	                test_journal_module_register);
	g_test_add_func("/journal-module/new-basic",
	                test_journal_module_new_basic);
	g_test_add_func("/journal-module/new-null-match",
	                test_journal_module_new_null_match);
	g_test_add_func("/journal-module/get-name",
	                test_journal_module_get_name);
	g_test_add_func("/journal-module/get-description",
	                test_journal_module_get_description);
	g_test_add_func("/journal-module/supported-events",
	                test_journal_module_supported_events);
	g_test_add_func("/journal-module/supported-events-count",
	                test_journal_module_supported_events_count);
	g_test_add_func("/journal-module/event-kind",
	                test_journal_module_event_kind);
	g_test_add_func("/journal-module/property-match-filter",
	                test_journal_module_property_match_filter);
	g_test_add_func("/journal-module/property-null-match",
	                test_journal_module_property_null_match);
	g_test_add_func("/journal-module/not-event-handler",
	                test_journal_module_not_event_handler);
	g_test_add_func("/journal-module/activate",
	                test_journal_module_activate);
	g_test_add_func("/journal-module/type-stable",
	                test_journal_module_type_stable);
	g_test_add_func("/journal-module/parent-type",
	                test_journal_module_parent_type);
	g_test_add_func("/journal-module/empty-match",
	                test_journal_module_empty_match);

	g_test_add_func("/journal-module/pattern/undecided",
	                test_journal_module_undecided);
	g_test_add_func("/journal-module/missing-text",
	                test_journal_module_missing_text);
	g_test_add_func("/journal-module/pattern/not-text",
	                test_journal_module_not_text);
	g_test_add_func("/journal-module/pattern/flood",
	                test_journal_module_flood);
	g_test_add_func("/journal-module/pattern/stop-while-trying",
	                test_journal_module_stop_while_trying);

	g_test_add_func("/journal-module/long-lines",
	                test_journal_module_long_lines);
	g_test_add_func("/journal-module/fields", test_journal_module_fields);

	return g_test_run();
}
