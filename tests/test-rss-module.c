/*
 * test-rss-module.c - Unit tests for PodRssModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * PodRssModule implements both PodEventSource (on_new_item, on_feed_error)
 * and PodEventHandler (add_feed, remove_feed, clear_feeds, poll_now).
 */

#include <podomation.h>
#include <string.h>

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/rss/pod-rss-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_rss_module_type_registration(void)
{
	GType type;

	type = pod_rss_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodRssModule");
}

/* ------------------------------------------------------------------ */
/* Test: type macros — IS_SOURCE and IS_HANDLER both TRUE              */
/* ------------------------------------------------------------------ */

static void
test_rss_module_type_macro(void)
{
	PodRssModule *m;

	m = pod_rss_module_new();
	g_assert_true(POD_IS_RSS_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns POD_TYPE_RSS_MODULE             */
/* ------------------------------------------------------------------ */

static void
test_rss_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_RSS_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "rss"                                        */
/* ------------------------------------------------------------------ */

static void
test_rss_module_get_name(void)
{
	PodRssModule *m;
	const gchar  *name;

	m    = pod_rss_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "rss");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL, non-empty                   */
/* ------------------------------------------------------------------ */

static void
test_rss_module_get_description(void)
{
	PodRssModule *m;
	const gchar  *desc;

	m    = pod_rss_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events includes on_new_item and on_feed_error   */
/* ------------------------------------------------------------------ */

static void
test_rss_module_supported_events(void)
{
	PodRssModule       *m;
	const gchar *const *events;
	gboolean            found_on_new_item   = FALSE;
	gboolean            found_on_feed_error = FALSE;
	gint                i;

	m      = pod_rss_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_new_item") == 0)
			found_on_new_item = TRUE;
		else if (g_strcmp0(events[i], "on_feed_error") == 0)
			found_on_feed_error = TRUE;
	}

	g_assert_true(found_on_new_item);
	g_assert_true(found_on_feed_error);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count == 2                                   */
/* ------------------------------------------------------------------ */

static void
test_rss_module_supported_events_count(void)
{
	PodRssModule       *m;
	const gchar *const *events;
	gint                count = 0;

	m      = pod_rss_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 2);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_rss_module_event_kind(void)
{
	PodRssModule *m;
	PodEventKind  kind;

	m    = pod_rss_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: poll-interval-seconds default is 300                          */
/* ------------------------------------------------------------------ */

static void
test_rss_module_property_poll_interval_default(void)
{
	PodRssModule *m;
	guint         val = 9999;

	m = pod_rss_module_new();
	g_object_get(m, "poll-interval-seconds", &val, NULL);
	g_assert_cmpuint(val, ==, 300);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: max-items-per-feed default is 50                              */
/* ------------------------------------------------------------------ */

static void
test_rss_module_property_max_items_default(void)
{
	PodRssModule *m;
	guint         val = 9999;

	m = pod_rss_module_new();
	g_object_get(m, "max-items-per-feed", &val, NULL);
	g_assert_cmpuint(val, ==, 50);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: poll-interval-seconds set/get roundtrip                       */
/* ------------------------------------------------------------------ */

static void
test_rss_module_property_poll_interval_roundtrip(void)
{
	PodRssModule *m;
	guint         val = 0;

	m = pod_rss_module_new();
	g_object_set(m, "poll-interval-seconds", (guint)600, NULL);
	g_object_get(m, "poll-interval-seconds", &val, NULL);
	g_assert_cmpuint(val, ==, 600);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: max-items-per-feed set/get roundtrip                          */
/* ------------------------------------------------------------------ */

static void
test_rss_module_property_max_items_roundtrip(void)
{
	PodRssModule *m;
	guint         val = 0;

	m = pod_rss_module_new();
	g_object_set(m, "max-items-per-feed", (guint)100, NULL);
	g_object_get(m, "max-items-per-feed", &val, NULL);
	g_assert_cmpuint(val, ==, 100);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL, non-empty, mentions "rss"          */
/* ------------------------------------------------------------------ */

static void
test_rss_module_get_help(void)
{
	PodRssModule *m;
	const gchar  *help;

	m    = pod_rss_module_new();
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);
	g_assert_nonnull(strstr(help, "rss"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL, non-empty, mentions      */
/*       "rss"                                                         */
/* ------------------------------------------------------------------ */

static void
test_rss_module_get_config_example(void)
{
	PodRssModule *m;
	const gchar  *example;

	m       = pod_rss_module_new();
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);
	g_assert_nonnull(strstr(example, "rss"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate() returns TRUE                                       */
/* ------------------------------------------------------------------ */

static void
test_rss_module_activate(void)
{
	PodRssModule *m;
	gboolean      result;

	m      = pod_rss_module_new();
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_rss_module_unref(void)
{
	PodRssModule *m;

	m = pod_rss_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent objects                    */
/* ------------------------------------------------------------------ */

static void
test_rss_module_multiple_instances(void)
{
	PodRssModule *m1;
	PodRssModule *m2;

	m1 = pod_rss_module_new();
	m2 = pod_rss_module_new();

	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_RSS_MODULE(m1));
	g_assert_true(POD_IS_RSS_MODULE(m2));

	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_rss_module_parent_type(void)
{
	GType type;
	GType parent;

	type   = pod_rss_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: repeated get_type() calls return the same GType               */
/* ------------------------------------------------------------------ */

static void
test_rss_module_type_stable(void)
{
	GType a;
	GType b;

	a = pod_rss_module_get_type();
	b = pod_rss_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers includes all 4 expected handlers       */
/* ------------------------------------------------------------------ */

static void
test_rss_module_supported_handlers(void)
{
	PodRssModule       *m;
	const gchar *const *handlers;
	gboolean            found_add_feed    = FALSE;
	gboolean            found_remove_feed = FALSE;
	gboolean            found_clear_feeds = FALSE;
	gboolean            found_poll_now    = FALSE;
	guint               i;

	m        = pod_rss_module_new();
	handlers = pod_event_handler_get_supported_handlers(
	               POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "add_feed") == 0)
			found_add_feed = TRUE;
		else if (g_strcmp0(handlers[i], "remove_feed") == 0)
			found_remove_feed = TRUE;
		else if (g_strcmp0(handlers[i], "clear_feeds") == 0)
			found_clear_feeds = TRUE;
		else if (g_strcmp0(handlers[i], "poll_now") == 0)
			found_poll_now = TRUE;
	}

	g_assert_true(found_add_feed);
	g_assert_true(found_remove_feed);
	g_assert_true(found_clear_feeds);
	g_assert_true(found_poll_now);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported handler count == 4                                  */
/* ------------------------------------------------------------------ */

static void
test_rss_module_handler_count(void)
{
	PodRssModule       *m;
	const gchar *const *handlers;
	guint               count = 0;

	m        = pod_rss_module_new();
	handlers = pod_event_handler_get_supported_handlers(
	               POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 4);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — add_feed has 1 required "url" param          */
/* ------------------------------------------------------------------ */

static void
test_rss_module_handler_params_add_feed(void)
{
	PodRssModule              *m;
	PodEventHandler           *handler;
	const PodHandlerParamInfo *params;
	guint                      n_params;

	m       = pod_rss_module_new();
	handler = POD_EVENT_HANDLER(m);

	n_params = 0;
	params   = pod_event_handler_get_handler_params(
	               handler, "add_feed", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name,        ==, "url");
	g_assert_cmpstr(params[0].type_name,   ==, "string");
	g_assert_nonnull(params[0].description);
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — remove_feed has 1 required "url" param       */
/* ------------------------------------------------------------------ */

static void
test_rss_module_handler_params_remove_feed(void)
{
	PodRssModule              *m;
	PodEventHandler           *handler;
	const PodHandlerParamInfo *params;
	guint                      n_params;

	m       = pod_rss_module_new();
	handler = POD_EVENT_HANDLER(m);

	n_params = 0;
	params   = pod_event_handler_get_handler_params(
	               handler, "remove_feed", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name,        ==, "url");
	g_assert_cmpstr(params[0].type_name,   ==, "string");
	g_assert_nonnull(params[0].description);
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — clear_feeds has no params (NULL, n==0)       */
/* ------------------------------------------------------------------ */

static void
test_rss_module_handler_params_clear_feeds(void)
{
	PodRssModule              *m;
	PodEventHandler           *handler;
	const PodHandlerParamInfo *params;
	guint                      n_params;

	m       = pod_rss_module_new();
	handler = POD_EVENT_HANDLER(m);

	n_params = 99;
	params   = pod_event_handler_get_handler_params(
	               handler, "clear_feeds", &n_params);

	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — poll_now has no params (NULL, n==0)          */
/* ------------------------------------------------------------------ */

static void
test_rss_module_handler_params_poll_now(void)
{
	PodRssModule              *m;
	PodEventHandler           *handler;
	const PodHandlerParamInfo *params;
	guint                      n_params;

	m       = pod_rss_module_new();
	handler = POD_EVENT_HANDLER(m);

	n_params = 99;
	params   = pod_event_handler_get_handler_params(
	               handler, "poll_now", &n_params);

	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — unknown handler returns NULL with n == 0     */
/* ------------------------------------------------------------------ */

static void
test_rss_module_handler_params_unknown(void)
{
	PodRssModule              *m;
	PodEventHandler           *handler;
	const PodHandlerParamInfo *params;
	guint                      n_params;

	m       = pod_rss_module_new();
	handler = POD_EVENT_HANDLER(m);

	n_params = 99;
	params   = pod_event_handler_get_handler_params(
	               handler, "nonexistent_handler", &n_params);

	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler name logs warning and returns FALSE           */
/* ------------------------------------------------------------------ */

static void
test_rss_module_unknown_handler(void)
{
	PodRssModule    *m;
	PodEventHandler *handler;
	GVariant        *result = NULL;
	gboolean         ret;

	m       = pod_rss_module_new();
	handler = POD_EVENT_HANDLER(m);

	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*unknown handler*");
	ret = pod_event_handler_handle_event(handler, "nonexistent",
	                                     NULL, NULL, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: add_feed handler — adds a URL successfully                    */
/* ------------------------------------------------------------------ */

static void
test_rss_module_handle_add_feed(void)
{
	PodRssModule    *m;
	PodEventHandler *handler;
	GVariant        *params;
	GVariant        *result = NULL;
	gboolean         ret;

	m       = pod_rss_module_new();
	handler = POD_EVENT_HANDLER(m);

	params = g_variant_new_parsed("{'url': <'https://example.com/feed.xml'>}");
	g_variant_ref_sink(params);

	ret = pod_event_handler_handle_event(handler, "add_feed",
	                                     NULL, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	g_variant_unref(params);
	g_variant_unref(result);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: add_feed handler — missing url param logs warning, returns    */
/*       FALSE                                                         */
/* ------------------------------------------------------------------ */

static void
test_rss_module_handle_add_feed_no_url(void)
{
	PodRssModule    *m;
	PodEventHandler *handler;
	GVariant        *result = NULL;
	gboolean         ret;

	m       = pod_rss_module_new();
	handler = POD_EVENT_HANDLER(m);

	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*add_feed*url*");
	ret = pod_event_handler_handle_event(handler, "add_feed",
	                                     NULL, NULL, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: add_feed de-duplicates — adding the same URL twice succeeds   */
/*       both times but already_registered is TRUE on second call      */
/* ------------------------------------------------------------------ */

static void
test_rss_module_handle_add_feed_dedup(void)
{
	PodRssModule    *m;
	PodEventHandler *handler;
	GVariant        *params;
	GVariant        *result1 = NULL;
	GVariant        *result2 = NULL;
	gboolean         already1;
	gboolean         already2;

	m       = pod_rss_module_new();
	handler = POD_EVENT_HANDLER(m);

	params = g_variant_new_parsed("{'url': <'https://example.com/feed.xml'>}");
	g_variant_ref_sink(params);

	pod_event_handler_handle_event(handler, "add_feed",
	                               NULL, params, &result1);
	pod_event_handler_handle_event(handler, "add_feed",
	                               NULL, params, &result2);

	g_assert_nonnull(result1);
	g_assert_nonnull(result2);

	g_variant_lookup(result1, "already_registered", "b", &already1);
	g_variant_lookup(result2, "already_registered", "b", &already2);

	g_assert_false(already1);
	g_assert_true(already2);

	g_variant_unref(params);
	g_variant_unref(result1);
	g_variant_unref(result2);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: remove_feed handler — removes a previously added URL          */
/* ------------------------------------------------------------------ */

static void
test_rss_module_handle_remove_feed(void)
{
	PodRssModule    *m;
	PodEventHandler *handler;
	GVariant        *params;
	GVariant        *result = NULL;
	gboolean         ret;

	m       = pod_rss_module_new();
	handler = POD_EVENT_HANDLER(m);

	/* First add the feed */
	params = g_variant_new_parsed("{'url': <'https://example.com/feed.xml'>}");
	g_variant_ref_sink(params);
	pod_event_handler_handle_event(handler, "add_feed",
	                               NULL, params, NULL);
	g_variant_unref(params);

	/* Now remove it */
	params = g_variant_new_parsed("{'url': <'https://example.com/feed.xml'>}");
	g_variant_ref_sink(params);
	ret = pod_event_handler_handle_event(handler, "remove_feed",
	                                     NULL, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	g_variant_unref(params);
	g_variant_unref(result);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: remove_feed handler — returns FALSE for a URL not registered  */
/* ------------------------------------------------------------------ */

static void
test_rss_module_handle_remove_feed_not_found(void)
{
	PodRssModule    *m;
	PodEventHandler *handler;
	GVariant        *params;
	GVariant        *result = NULL;
	gboolean         ret;

	m       = pod_rss_module_new();
	handler = POD_EVENT_HANDLER(m);

	params = g_variant_new_parsed("{'url': <'https://not-registered.example.com/'>}");
	g_variant_ref_sink(params);
	ret = pod_event_handler_handle_event(handler, "remove_feed",
	                                     NULL, params, &result);

	g_assert_false(ret);

	g_variant_unref(params);
	if (result != NULL)
		g_variant_unref(result);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: remove_feed handler — missing url param logs warning,         */
/*       returns FALSE                                                 */
/* ------------------------------------------------------------------ */

static void
test_rss_module_handle_remove_feed_no_url(void)
{
	PodRssModule    *m;
	PodEventHandler *handler;
	GVariant        *result = NULL;
	gboolean         ret;

	m       = pod_rss_module_new();
	handler = POD_EVENT_HANDLER(m);

	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*remove_feed*url*");
	ret = pod_event_handler_handle_event(handler, "remove_feed",
	                                     NULL, NULL, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: clear_feeds handler — returns TRUE with success key           */
/* ------------------------------------------------------------------ */

static void
test_rss_module_handle_clear_feeds(void)
{
	PodRssModule    *m;
	PodEventHandler *handler;
	GVariant        *params;
	GVariant        *result = NULL;
	gboolean         ret;
	gboolean         success;

	m       = pod_rss_module_new();
	handler = POD_EVENT_HANDLER(m);

	/* Add two feeds first */
	params = g_variant_new_parsed("{'url': <'https://feed1.example.com/'>}");
	g_variant_ref_sink(params);
	pod_event_handler_handle_event(handler, "add_feed", NULL, params, NULL);
	g_variant_unref(params);

	params = g_variant_new_parsed("{'url': <'https://feed2.example.com/'>}");
	g_variant_ref_sink(params);
	pod_event_handler_handle_event(handler, "add_feed", NULL, params, NULL);
	g_variant_unref(params);

	/* Clear all */
	ret = pod_event_handler_handle_event(handler, "clear_feeds",
	                                     NULL, NULL, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	g_variant_lookup(result, "success", "b", &success);
	g_assert_true(success);

	g_variant_unref(result);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: poll_now handler — returns TRUE with success key              */
/* ------------------------------------------------------------------ */

static void
test_rss_module_handle_poll_now(void)
{
	PodRssModule    *m;
	PodEventHandler *handler;
	GVariant        *result = NULL;
	gboolean         ret;
	gboolean         success;

	m       = pod_rss_module_new();
	handler = POD_EVENT_HANDLER(m);

	ret = pod_event_handler_handle_event(handler, "poll_now",
	                                     NULL, NULL, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	g_variant_lookup(result, "success", "b", &success);
	g_assert_true(success);

	g_variant_unref(result);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: xml_find_tag — finds a simple tag pair                        */
/* ------------------------------------------------------------------ */

static void
test_rss_module_xml_find_tag_simple(void)
{
	const gchar *xml   = "<title>Hello World</title>";
	const gchar *start = NULL;
	const gchar *end   = NULL;
	gboolean     found;

	found = xml_find_tag(xml, "title", &start, &end);
	g_assert_true(found);
	g_assert_nonnull(start);
	g_assert_nonnull(end);
	g_assert_true(end > start);

	/* The captured text should be "Hello World" */
	{
		gchar *text = g_strndup(start, (gsize)(end - start));
		g_assert_cmpstr(text, ==, "Hello World");
		g_free(text);
	}
}

/* ------------------------------------------------------------------ */
/* Test: xml_find_tag — returns FALSE for missing tag                  */
/* ------------------------------------------------------------------ */

static void
test_rss_module_xml_find_tag_missing(void)
{
	const gchar *xml   = "<description>Some text</description>";
	const gchar *start = NULL;
	const gchar *end   = NULL;
	gboolean     found;

	found = xml_find_tag(xml, "title", &start, &end);
	g_assert_false(found);
}

/* ------------------------------------------------------------------ */
/* Test: xml_extract_text — returns correct stripped content           */
/* ------------------------------------------------------------------ */

static void
test_rss_module_xml_extract_text(void)
{
	const gchar *xml;
	gchar       *text;

	xml  = "<title>  Feed Title  </title>";
	text = xml_extract_text(xml, "title");
	g_assert_nonnull(text);
	g_assert_cmpstr(text, ==, "Feed Title");
	g_free(text);
}

/* ------------------------------------------------------------------ */
/* Test: xml_extract_text — strips CDATA wrapper                       */
/* ------------------------------------------------------------------ */

static void
test_rss_module_xml_extract_text_cdata(void)
{
	const gchar *xml;
	gchar       *text;

	xml  = "<description><![CDATA[Hello & World]]></description>";
	text = xml_extract_text(xml, "description");
	g_assert_nonnull(text);
	g_assert_cmpstr(text, ==, "Hello & World");
	g_free(text);
}

/* ------------------------------------------------------------------ */
/* Test: xml_extract_text — returns NULL for missing tag               */
/* ------------------------------------------------------------------ */

static void
test_rss_module_xml_extract_text_missing(void)
{
	const gchar *xml;
	gchar       *text;

	xml  = "<title>Something</title>";
	text = xml_extract_text(xml, "author");
	g_assert_null(text);
}

/* ------------------------------------------------------------------ */
/* Test: parse_feed_item — RSS item with all fields                    */
/* ------------------------------------------------------------------ */

static void
test_rss_module_parse_feed_item_rss(void)
{
	const gchar *item_text =
	    "<item>"
	    "<title>Test Title</title>"
	    "<link>https://example.com/post/1</link>"
	    "<description>A test post</description>"
	    "<guid>urn:guid:test-1</guid>"
	    "<pubDate>Mon, 01 Jan 2026 00:00:00 +0000</pubDate>"
	    "<author>author@example.com</author>"
	    "</item>";

	GVariant    *data;
	gchar       *guid = NULL;
	const gchar *val;

	data = parse_feed_item(item_text, "https://example.com/feed.xml",
	                       FALSE, &guid);

	g_assert_nonnull(data);
	g_assert_nonnull(guid);
	g_assert_cmpstr(guid, ==, "urn:guid:test-1");

	g_variant_lookup(data, "title",       "&s", &val);
	g_assert_cmpstr(val, ==, "Test Title");

	g_variant_lookup(data, "link",        "&s", &val);
	g_assert_cmpstr(val, ==, "https://example.com/post/1");

	g_variant_lookup(data, "description", "&s", &val);
	g_assert_cmpstr(val, ==, "A test post");

	g_variant_lookup(data, "url",         "&s", &val);
	g_assert_cmpstr(val, ==, "https://example.com/feed.xml");

	g_free(guid);
	g_variant_unref(data);
}

/* ------------------------------------------------------------------ */
/* Test: parse_feed_item — Atom entry with all fields                  */
/* ------------------------------------------------------------------ */

static void
test_rss_module_parse_feed_item_atom(void)
{
	const gchar *item_text =
	    "<entry>"
	    "<title>Atom Title</title>"
	    "<link href=\"https://example.com/atom/1\" />"
	    "<content>Atom content here</content>"
	    "<id>https://example.com/atom/1</id>"
	    "<updated>2026-01-01T00:00:00Z</updated>"
	    "<author><name>Jane Doe</name></author>"
	    "</entry>";

	GVariant    *data;
	gchar       *guid = NULL;
	const gchar *val;

	data = parse_feed_item(item_text, "https://example.com/atom.xml",
	                       TRUE, &guid);

	g_assert_nonnull(data);
	g_assert_nonnull(guid);
	g_assert_cmpstr(guid, ==, "https://example.com/atom/1");

	g_variant_lookup(data, "title",       "&s", &val);
	g_assert_cmpstr(val, ==, "Atom Title");

	g_variant_lookup(data, "description", "&s", &val);
	g_assert_cmpstr(val, ==, "Atom content here");

	g_variant_lookup(data, "url",         "&s", &val);
	g_assert_cmpstr(val, ==, "https://example.com/atom.xml");

	g_free(guid);
	g_variant_unref(data);
}

/* ------------------------------------------------------------------ */
/* Test: parse_feed_item — item without guid falls back to link        */
/* ------------------------------------------------------------------ */

static void
test_rss_module_parse_feed_item_no_guid_uses_link(void)
{
	const gchar *item_text =
	    "<item>"
	    "<title>No GUID Post</title>"
	    "<link>https://example.com/fallback</link>"
	    "<description>Uses link as GUID</description>"
	    "</item>";

	GVariant *data;
	gchar    *guid = NULL;

	data = parse_feed_item(item_text, "https://example.com/feed.xml",
	                       FALSE, &guid);

	g_assert_nonnull(data);
	g_assert_nonnull(guid);
	g_assert_cmpstr(guid, ==, "https://example.com/fallback");

	g_free(guid);
	g_variant_unref(data);
}

/* ------------------------------------------------------------------ */
/* Test: parse_feed_item — item without guid or link falls back to     */
/*       title                                                         */
/* ------------------------------------------------------------------ */

static void
test_rss_module_parse_feed_item_no_guid_no_link_uses_title(void)
{
	const gchar *item_text =
	    "<item>"
	    "<title>Title Only Post</title>"
	    "<description>No link, no guid</description>"
	    "</item>";

	GVariant *data;
	gchar    *guid = NULL;

	data = parse_feed_item(item_text, "https://example.com/feed.xml",
	                       FALSE, &guid);

	g_assert_nonnull(data);
	g_assert_nonnull(guid);
	g_assert_cmpstr(guid, ==, "Title Only Post");

	g_free(guid);
	g_variant_unref(data);
}

/* ------------------------------------------------------------------ */
/* Test: parse_feed_item — item with no guid, link, or title returns   */
/*       NULL                                                          */
/* ------------------------------------------------------------------ */

static void
test_rss_module_parse_feed_item_all_empty_returns_null(void)
{
	const gchar *item_text =
	    "<item>"
	    "<description>No title, no link, no guid</description>"
	    "</item>";

	GVariant *data;
	gchar    *guid = NULL;

	data = parse_feed_item(item_text, "https://example.com/feed.xml",
	                       FALSE, &guid);

	g_assert_null(data);
}

/* ------------------------------------------------------------------ */
/* Test: parse_feed_item — GVariant contains all 7 expected keys       */
/* ------------------------------------------------------------------ */

static void
test_rss_module_parse_feed_item_variant_keys(void)
{
	const gchar *item_text =
	    "<item>"
	    "<title>Full Item</title>"
	    "<link>https://example.com/full</link>"
	    "<description>Complete</description>"
	    "<guid>guid-full-1</guid>"
	    "<pubDate>Thu, 01 Jan 2026 12:00:00 +0000</pubDate>"
	    "<author>author@example.com</author>"
	    "</item>";

	GVariant    *data;
	gchar       *guid = NULL;
	const gchar *dummy;

	data = parse_feed_item(item_text, "https://example.com/feed.xml",
	                       FALSE, &guid);

	g_assert_nonnull(data);

	g_assert_true(g_variant_lookup(data, "url",         "&s", &dummy));
	g_assert_true(g_variant_lookup(data, "guid",        "&s", &dummy));
	g_assert_true(g_variant_lookup(data, "title",       "&s", &dummy));
	g_assert_true(g_variant_lookup(data, "link",        "&s", &dummy));
	g_assert_true(g_variant_lookup(data, "description", "&s", &dummy));
	g_assert_true(g_variant_lookup(data, "pub_date",    "&s", &dummy));
	g_assert_true(g_variant_lookup(data, "author",      "&s", &dummy));

	g_free(guid);
	g_variant_unref(data);
}

/* ------------------------------------------------------------------ */
/* Test: process_feed_body — RSS feed emits on_new_item signal for     */
/*       each new item                                                 */
/* ------------------------------------------------------------------ */

typedef struct
{
	gint   count;
	gchar *last_event_name;  /* owned; freed by the test that set it up */
} SignalCapture;

static void
on_event_fired(GObject     *source,
               const gchar *event_name,
               GVariant    *event_data,
               gpointer     user_data)
{
	SignalCapture *cap = (SignalCapture *)user_data;

	(void)source;
	(void)event_data;

	cap->count++;
	g_free(cap->last_event_name);
	cap->last_event_name = g_strdup(event_name);
}

static void
test_rss_module_process_feed_body_rss(void)
{
	PodRssModule  *m;
	SignalCapture  cap;
	const gchar   *rss_feed =
	    "<?xml version=\"1.0\"?>"
	    "<rss version=\"2.0\">"
	    "<channel>"
	    "<title>Test Feed</title>"
	    "<item>"
	    "<title>Item One</title>"
	    "<link>https://example.com/1</link>"
	    "<guid>guid-1</guid>"
	    "</item>"
	    "<item>"
	    "<title>Item Two</title>"
	    "<link>https://example.com/2</link>"
	    "<guid>guid-2</guid>"
	    "</item>"
	    "</channel>"
	    "</rss>";

	m = pod_rss_module_new();

	cap.count           = 0;
	cap.last_event_name = NULL;

	g_signal_connect(m, "event-fired",
	                 G_CALLBACK(on_event_fired), &cap);

	process_feed_body(m, "https://example.com/feed.xml", rss_feed);

	g_assert_cmpint(cap.count, ==, 2);
	g_assert_cmpstr(cap.last_event_name, ==, "on_new_item");

	g_object_unref(m);
	g_free(cap.last_event_name);
}

/* ------------------------------------------------------------------ */
/* Test: process_feed_body — Atom feed emits on_new_item               */
/* ------------------------------------------------------------------ */

static void
test_rss_module_process_feed_body_atom(void)
{
	PodRssModule  *m;
	SignalCapture  cap;
	const gchar   *atom_feed =
	    "<?xml version=\"1.0\"?>"
	    "<feed xmlns=\"http://www.w3.org/2005/Atom\">"
	    "<title>Atom Test</title>"
	    "<entry>"
	    "<title>Entry One</title>"
	    "<link href=\"https://example.com/atom/1\" />"
	    "<id>https://example.com/atom/1</id>"
	    "</entry>"
	    "</feed>";

	m = pod_rss_module_new();

	cap.count           = 0;
	cap.last_event_name = NULL;

	g_signal_connect(m, "event-fired",
	                 G_CALLBACK(on_event_fired), &cap);

	process_feed_body(m, "https://example.com/atom.xml", atom_feed);

	g_assert_cmpint(cap.count, ==, 1);
	g_assert_cmpstr(cap.last_event_name, ==, "on_new_item");

	g_object_unref(m);
	g_free(cap.last_event_name);
}

/* ------------------------------------------------------------------ */
/* Test: process_feed_body — same item seen twice emits only once      */
/*       (GUID de-duplication)                                         */
/* ------------------------------------------------------------------ */

static void
test_rss_module_process_feed_body_dedup(void)
{
	PodRssModule  *m;
	SignalCapture  cap;
	const gchar   *rss_feed =
	    "<?xml version=\"1.0\"?>"
	    "<rss version=\"2.0\">"
	    "<channel>"
	    "<item>"
	    "<title>Same Item</title>"
	    "<link>https://example.com/same</link>"
	    "<guid>guid-same</guid>"
	    "</item>"
	    "</channel>"
	    "</rss>";

	m = pod_rss_module_new();

	cap.count           = 0;
	cap.last_event_name = NULL;

	g_signal_connect(m, "event-fired",
	                 G_CALLBACK(on_event_fired), &cap);

	process_feed_body(m, "https://example.com/feed.xml", rss_feed);
	process_feed_body(m, "https://example.com/feed.xml", rss_feed);

	g_assert_cmpint(cap.count, ==, 1);

	g_object_unref(m);
	g_free(cap.last_event_name);
}

/* ------------------------------------------------------------------ */
/* Test: process_feed_body — max_items_per_feed caps the number of     */
/*       events emitted                                                */
/* ------------------------------------------------------------------ */

static void
test_rss_module_process_feed_body_max_items(void)
{
	PodRssModule  *m;
	SignalCapture  cap;
	const gchar   *rss_feed =
	    "<?xml version=\"1.0\"?>"
	    "<rss version=\"2.0\">"
	    "<channel>"
	    "<item><title>A</title><link>https://example.com/a</link><guid>guid-a</guid></item>"
	    "<item><title>B</title><link>https://example.com/b</link><guid>guid-b</guid></item>"
	    "<item><title>C</title><link>https://example.com/c</link><guid>guid-c</guid></item>"
	    "</channel>"
	    "</rss>";

	m = pod_rss_module_new();

	/* Limit to 2 items */
	g_object_set(m, "max-items-per-feed", (guint)2, NULL);

	cap.count           = 0;
	cap.last_event_name = NULL;

	g_signal_connect(m, "event-fired",
	                 G_CALLBACK(on_event_fired), &cap);

	process_feed_body(m, "https://example.com/feed.xml", rss_feed);

	g_assert_cmpint(cap.count, ==, 2);

	g_object_unref(m);
	g_free(cap.last_event_name);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */


/* ------------------------------------------------------------------ */
/* Per-pod instances                                                   */
/*                                                                     */
/* rss->new(url, interval) is the documented form, but the module did   */
/* not override create_instance so both arguments were discarded: the   */
/* pod started with no feeds and every rss pod shared the module-level  */
/* configuration.                                                       */
/* ------------------------------------------------------------------ */

static void
test_instance_keeps_ctor_args(void)
{
    PodRssModule *tmpl;
    PodModule    *inst;
    GPtrArray    *args;
    guint         interval = 0;

    tmpl = pod_rss_module_new();

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("https://a.example.com/feed.xml"));
    g_ptr_array_add(args, g_strdup("120"));

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_assert_nonnull(inst);

    g_object_get(inst, "poll-interval-seconds", &interval, NULL);
    g_assert_cmpuint(interval, ==, 120);

    /* The feed named in the constructor is registered on this pod. */
    g_assert_cmpuint(g_list_length(POD_RSS_MODULE(inst)->feed_urls), ==, 1);
    g_assert_cmpstr((const gchar *)POD_RSS_MODULE(inst)->feed_urls->data,
                    ==, "https://a.example.com/feed.xml");

    g_ptr_array_unref(args);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

static void
test_instances_are_independent(void)
{
    PodRssModule *tmpl;
    PodModule    *a;
    PodModule    *b;
    GPtrArray    *args;

    tmpl = pod_rss_module_new();

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("https://a.example.com/feed.xml"));
    a = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("https://b.example.com/feed.xml"));
    b = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    g_assert_cmpstr((const gchar *)POD_RSS_MODULE(a)->feed_urls->data,
                    ==, "https://a.example.com/feed.xml");
    g_assert_cmpstr((const gchar *)POD_RSS_MODULE(b)->feed_urls->data,
                    ==, "https://b.example.com/feed.xml");
    g_assert_true(a != b);

    g_object_unref(a);
    g_object_unref(b);
    g_object_unref(tmpl);
}

/* ------------------------------------------------------------------ */
/* Test: an Atom link is looked for in its own tag                     */
/* ------------------------------------------------------------------ */

static void
test_rss_module_atom_link_in_its_tag(void)
{
	static const struct {
		const gchar *links;
		const gchar *link;
	} entries[] = {
		{ "<link rel=\"a\"/><link href=\"https://e.com/1\"/>",
		  "https://e.com/1" },
		{ "<link>text</link><a href=\"https://e.com/not\">x</a>", "" },
		{ "<link", "" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(entries); i++) {
		g_autofree gchar    *item = NULL;
		g_autofree gchar    *guid = NULL;
		g_autoptr(GVariant)  data = NULL;
		const gchar         *link = NULL;

		item = g_strconcat("<entry><id>1</id>", entries[i].links, NULL);
		data = parse_feed_item(item, "https://e.com/", TRUE, &guid);
		g_assert_nonnull(data);
		g_assert_true(g_variant_lookup(data, "link", "&s", &link));
		g_assert_cmpstr(link, ==, entries[i].link);
	}
}

/*
 * An entry of nothing but links is read once, not once for each of them.
 * 400000 of them took over a minute, with every pod waiting; read once it
 * is some milliseconds, so the bound is far from both.
 */
static void
test_rss_module_many_links(void)
{
	GString             *item = g_string_new("<entry><id>1</id>");
	g_autofree gchar    *guid = NULL;
	g_autoptr(GVariant)  data = NULL;
	gint64               began;
	guint                i;

	for (i = 0; i < 400000; i++)
		g_string_append(item, "<link>");
	g_string_append(item, "</entry>");

	began = g_get_monotonic_time();
	data = parse_feed_item(item->str, "https://e.com/", TRUE, &guid);
	g_assert_nonnull(data);
	g_assert_cmpint(g_get_monotonic_time() - began, <,
	                5 * G_TIME_SPAN_SECOND);
	g_string_free(item, TRUE);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/rss-module/type-registration",
	                test_rss_module_type_registration);
	g_test_add_func("/rss-module/type-macro",
	                test_rss_module_type_macro);
	g_test_add_func("/rss-module/register",
	                test_rss_module_register);
	g_test_add_func("/rss-module/get-name",
	                test_rss_module_get_name);
	g_test_add_func("/rss-module/get-description",
	                test_rss_module_get_description);
	g_test_add_func("/rss-module/supported-events",
	                test_rss_module_supported_events);
	g_test_add_func("/rss-module/supported-events-count",
	                test_rss_module_supported_events_count);
	g_test_add_func("/rss-module/event-kind",
	                test_rss_module_event_kind);
	g_test_add_func("/rss-module/property-poll-interval-default",
	                test_rss_module_property_poll_interval_default);
	g_test_add_func("/rss-module/property-max-items-default",
	                test_rss_module_property_max_items_default);
	g_test_add_func("/rss-module/property-poll-interval-roundtrip",
	                test_rss_module_property_poll_interval_roundtrip);
	g_test_add_func("/rss-module/property-max-items-roundtrip",
	                test_rss_module_property_max_items_roundtrip);
	g_test_add_func("/rss-module/get-help",
	                test_rss_module_get_help);
	g_test_add_func("/rss-module/get-config-example",
	                test_rss_module_get_config_example);
	g_test_add_func("/rss-module/activate",
	                test_rss_module_activate);
	g_test_add_func("/rss-module/unref",
	                test_rss_module_unref);
	g_test_add_func("/rss-module/multiple-instances",
	                test_rss_module_multiple_instances);
	g_test_add_func("/rss-module/parent-type",
	                test_rss_module_parent_type);
	g_test_add_func("/rss-module/type-stable",
	                test_rss_module_type_stable);
	g_test_add_func("/rss-module/supported-handlers",
	                test_rss_module_supported_handlers);
	g_test_add_func("/rss-module/handler-count",
	                test_rss_module_handler_count);
	g_test_add_func("/rss-module/handler-params/add-feed",
	                test_rss_module_handler_params_add_feed);
	g_test_add_func("/rss-module/handler-params/remove-feed",
	                test_rss_module_handler_params_remove_feed);
	g_test_add_func("/rss-module/handler-params/clear-feeds",
	                test_rss_module_handler_params_clear_feeds);
	g_test_add_func("/rss-module/handler-params/poll-now",
	                test_rss_module_handler_params_poll_now);
	g_test_add_func("/rss-module/handler-params/unknown",
	                test_rss_module_handler_params_unknown);
	g_test_add_func("/rss-module/unknown-handler",
	                test_rss_module_unknown_handler);
	g_test_add_func("/rss-module/handle-add-feed",
	                test_rss_module_handle_add_feed);
	g_test_add_func("/rss-module/handle-add-feed/no-url",
	                test_rss_module_handle_add_feed_no_url);
	g_test_add_func("/rss-module/handle-add-feed/dedup",
	                test_rss_module_handle_add_feed_dedup);
	g_test_add_func("/rss-module/handle-remove-feed",
	                test_rss_module_handle_remove_feed);
	g_test_add_func("/rss-module/handle-remove-feed/not-found",
	                test_rss_module_handle_remove_feed_not_found);
	g_test_add_func("/rss-module/handle-remove-feed/no-url",
	                test_rss_module_handle_remove_feed_no_url);
	g_test_add_func("/rss-module/handle-clear-feeds",
	                test_rss_module_handle_clear_feeds);
	g_test_add_func("/rss-module/handle-poll-now",
	                test_rss_module_handle_poll_now);
	g_test_add_func("/rss-module/xml-find-tag/simple",
	                test_rss_module_xml_find_tag_simple);
	g_test_add_func("/rss-module/xml-find-tag/missing",
	                test_rss_module_xml_find_tag_missing);
	g_test_add_func("/rss-module/xml-extract-text",
	                test_rss_module_xml_extract_text);
	g_test_add_func("/rss-module/xml-extract-text/cdata",
	                test_rss_module_xml_extract_text_cdata);
	g_test_add_func("/rss-module/xml-extract-text/missing",
	                test_rss_module_xml_extract_text_missing);
	g_test_add_func("/rss-module/parse-feed-item/rss",
	                test_rss_module_parse_feed_item_rss);
	g_test_add_func("/rss-module/parse-feed-item/atom",
	                test_rss_module_parse_feed_item_atom);
	g_test_add_func("/rss-module/parse-feed-item/no-guid-uses-link",
	                test_rss_module_parse_feed_item_no_guid_uses_link);
	g_test_add_func("/rss-module/parse-feed-item/no-guid-no-link-uses-title",
	                test_rss_module_parse_feed_item_no_guid_no_link_uses_title);
	g_test_add_func("/rss-module/parse-feed-item/all-empty-returns-null",
	                test_rss_module_parse_feed_item_all_empty_returns_null);
	g_test_add_func("/rss-module/parse-feed-item/variant-keys",
	                test_rss_module_parse_feed_item_variant_keys);
	g_test_add_func("/rss-module/parse-feed-item/atom-link-in-its-tag",
	                test_rss_module_atom_link_in_its_tag);
	g_test_add_func("/rss-module/parse-feed-item/many-links",
	                test_rss_module_many_links);
	g_test_add_func("/rss-module/process-feed-body/rss",
	                test_rss_module_process_feed_body_rss);
	g_test_add_func("/rss-module/process-feed-body/atom",
	                test_rss_module_process_feed_body_atom);
	g_test_add_func("/rss-module/process-feed-body/dedup",
	                test_rss_module_process_feed_body_dedup);
	g_test_add_func("/rss-module/process-feed-body/max-items",
	                test_rss_module_process_feed_body_max_items);

	g_test_add_func("/rss/instance/keeps-ctor-args",
	                test_instance_keeps_ctor_args);
	g_test_add_func("/rss/instance/independent",
	                test_instances_are_independent);

	return g_test_run();
}
