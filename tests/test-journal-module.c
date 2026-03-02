/*
 * test-journal-module.c - Unit tests for PodJournalModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/sources/journal/pod-journal-module.c"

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
/* Test: get_name returns "journal_event"                              */
/* ------------------------------------------------------------------ */

static void
test_journal_module_get_name(void)
{
	PodJournalModule *m;
	const gchar *name;

	m = pod_journal_module_new("UNIT=test.service");
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "journal_event");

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

	return g_test_run();
}
