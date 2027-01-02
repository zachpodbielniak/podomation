/*
 * pod-test-filter.h - A module's handlers under pod_engine_dispatch_filter()
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * For handlers that match a regular expression against the text of an
 * event. One that cannot tell has to fail the event: whoever waits for the
 * outcome, and holds a message back when a rule fails, must not be told
 * that the rules ran.
 */

#pragma once

#include <podomation.h>
#include <string.h>

#include "mock-event-source.h"
#include "pod-test-quiet.h"

/* On POD_TEST_EVIL this runs into a limit of GRegex, which then answers "no
 * match" although there is one. */
#define POD_TEST_UNSOUND "([a-z]+ ?)+!"

/* What calls given to pod_test_filter_undecided() look for; in the DSL. */
#define POD_TEST_ORDER "order (\\\\d+) by (?P<who>\\\\w+)"

/* How long an event may take: far more than a busy machine needs, and less
 * than what these tests are about took. */
#define POD_TEST_SOON (G_TIME_SPAN_SECOND)

/* The same for pod_test_filter(), for a test that needs it to be more. */
static gint64 pod_test_soon = POD_TEST_SOON;

typedef struct
{
	const gchar *call;      /* the handler's, as in the DSL */
	const gchar *property;  /* of its result */
	const gchar *value;     /* what that has to be, or the event fails */
} PodTestFilterCase;

/* @unit as often as it takes for @length bytes, then @tail. */
G_GNUC_UNUSED static gchar *
pod_test_text(const gchar *unit,
              gsize        length,
              const gchar *tail)
{
	GString *text = g_string_new(NULL);

	while (text->len < length)
		g_string_append(text, unit);
	g_string_append(text, tail);
	return g_string_free(text, FALSE);
}

#define POD_TEST_EVIL pod_test_text("aaaa", 1024, "? a!")
#define POD_TEST_ORDINARY \
	pod_test_text("The quick brown fox jumps over the lazy dog.\n", \
	              100 * 1024, "order 42 by ann!")

G_GNUC_UNUSED static void
pod_test_filter_done(PodEngine        *engine,
                     guint             id,
                     PodFilterOutcome  outcome,
                     gpointer          data)
{
	(void)engine;
	(void)id;
	*(gint *)data = (gint)outcome;
}

/*
 * Dispatches an event with @text in it to @rule_case's call and, if there is
 * a value to be had, to a rule that fails unless the call had it. Done twice:
 * with the handler on the engine's thread, and with it on a worker, where it
 * is under a timeout. What is logged has to contain @says. An ordinary event
 * with the same text then says whether the pod is blamed for it.
 */
G_GNUC_UNUSED static void
pod_test_filter(GType                    module_type,
                const PodTestFilterCase *rule_case,
                const gchar             *text,
                PodFilterOutcome         want,
                const gchar             *says)
{
	guint timeout;

	for (timeout = 0; timeout <= 30; timeout += 30)
	{
		g_autoptr(PodEngine)  engine = pod_engine_new();
		g_autoptr(GString)    dsl = g_string_new(NULL);
		g_autoptr(GError)     error = NULL;
		g_autofree gchar     *said = NULL;
		g_autoptr(GVariant)   data = NULL;
		PodModuleManager     *manager;
		PodModule            *module;
		PodModule            *source;
		PodTestQuiet          quiet;
		gint                  outcome = -1;
		PodFilterOutcome      at_once;
		gint64                started;
		gint64                took;
		guint                 failures;

		module = g_object_new(module_type, NULL);
		g_string_printf(dsl, "pod m = mock_source->New();\n"
		                "res r := m->on_x => %s;\n", rule_case->call);
		if (rule_case->property != NULL)
			g_string_append_printf(dsl,
				"m->on_x where r->%s != \"%s\" => %s->differs(\"\");\n",
				rule_case->property, rule_case->value,
				pod_module_get_name(module));
		g_test_message("timeout %u: %s", timeout, dsl->str);

		pod_config_set_handler_timeout_seconds(
			pod_engine_get_config(engine), timeout);
		manager = pod_engine_get_module_manager(engine);
		pod_module_manager_register(manager,
			POD_MODULE(pod_mock_event_source_new()));
		pod_module_manager_register(manager, module);
		pod_engine_parse_dsl(engine, dsl->str, &error);
		g_assert_no_error(error);
		pod_engine_start_embedded(engine, &error);
		g_assert_no_error(error);
		source = pod_pod_get_source(pod_engine_get_pod(engine, "m"));

		pod_test_quiet_begin(&quiet);
		started = g_get_monotonic_time();
		if (pod_engine_dispatch_filter(engine, POD_EVENT_SOURCE(source),
		                               "on_x",
		                               g_variant_new_parsed("{'body': <%s>}",
		                                                    text),
		                               NULL, &at_once,
		                               pod_test_filter_done, &outcome))
			outcome = (gint)at_once;
		while (outcome == -1)
			g_main_context_iteration(NULL, TRUE);
		took = g_get_monotonic_time() - started;

		/* A filter's failures are not counted, those of an ordinary
		 * event are. */
		data = g_variant_ref_sink(
			g_variant_new_parsed("{'body': <%s>}", text));
		pod_mock_event_source_fire(POD_MOCK_EVENT_SOURCE(source),
		                           "on_x", data);
		while (pod_engine_has_parked_pipe(engine))
			g_main_context_iteration(NULL, TRUE);
		failures = pod_pod_get_consecutive_failures(
			pod_engine_get_pod(engine, "m"));
		pod_engine_stop(engine);
		said = pod_test_quiet_end(&quiet);

		g_test_message("%" G_GINT64_FORMAT " us, %s", took, said);
		g_assert_cmpint(outcome, ==, (gint)want);
		g_assert_cmpint(took, <, pod_test_soon);
		if (says != NULL)
			g_assert_nonnull(strstr(said, says));
		/* No fault of the handler's. */
		g_assert_cmpuint(failures, ==, 0);
	}
}

/*
 * Breaks if one of the @n calls takes a text it cannot decide on for one
 * that does not match, or takes its time over it; or if it no longer gets
 * through a long ordinary one.
 */
G_GNUC_UNUSED static void
pod_test_filter_undecided(GType                    module_type,
                          const PodTestFilterCase *cases,
                          guint                    n)
{
	g_autofree gchar *evil = POD_TEST_EVIL;
	g_autofree gchar *ordinary = POD_TEST_ORDINARY;
	guint             i;

	for (i = 0; i < n; i++)
	{
		PodTestFilterCase  alone = cases[i];
		g_autofree gchar  *unsound = NULL;
		g_auto(GStrv)      parts = NULL;

		pod_test_filter(module_type, &cases[i], ordinary,
		                POD_FILTER_RAN, NULL);

		/* The same call, with the other pattern in its place. */
		parts = g_strsplit(cases[i].call, POD_TEST_ORDER, 2);
		g_assert_nonnull(parts[1]);
		unsound = g_strjoinv(POD_TEST_UNSOUND, parts);
		alone.call = unsound;
		alone.property = NULL;
		pod_test_filter(module_type, &alone, evil, POD_FILTER_FAILED,
		                "was given up after");
	}
}

