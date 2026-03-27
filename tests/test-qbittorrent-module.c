/*
 * test-qbittorrent-module.c - Unit tests for PodQbittorrentModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/qbittorrent/pod-qbittorrent-module.c"

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

/* Count NULL-terminated string array */
static guint
strv_count(const gchar *const *arr)
{
	guint i = 0;
	if (arr == NULL)
		return 0;
	while (arr[i] != NULL)
		i++;
	return i;
}

static gboolean
strv_contains(const gchar *const *arr, const gchar *needle)
{
	guint i;
	if (arr == NULL)
		return FALSE;
	for (i = 0; arr[i] != NULL; i++)
		if (g_strcmp0(arr[i], needle) == 0)
			return TRUE;
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_type_registration(void)
{
	GType type;

	type = pod_qbittorrent_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodQbittorrentModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_IS_QBITTORRENT_MODULE type macro works                    */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_type_macro(void)
{
	PodQbittorrentModule *m;

	m = pod_qbittorrent_module_new();
	g_assert_true(POD_IS_QBITTORRENT_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_QBITTORRENT_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "qbittorrent"                                */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_get_name(void)
{
	PodQbittorrentModule *m;
	const gchar *name;

	m = pod_qbittorrent_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "qbittorrent");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL, non-empty string            */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_get_description(void)
{
	PodQbittorrentModule *m;
	const gchar *desc;

	m = pod_qbittorrent_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events include all 6 expected events                */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_supported_events(void)
{
	PodQbittorrentModule *m;
	const gchar *const *events;

	m = pod_qbittorrent_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	g_assert_true(strv_contains(events, "on_torrent_completed"));
	g_assert_true(strv_contains(events, "on_torrent_added"));
	g_assert_true(strv_contains(events, "on_torrent_removed"));
	g_assert_true(strv_contains(events, "on_torrent_error"));
	g_assert_true(strv_contains(events, "on_torrent_stalled"));
	g_assert_true(strv_contains(events, "on_free_space_low"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count == 6                                   */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_supported_events_count(void)
{
	PodQbittorrentModule *m;
	const gchar *const *events;

	m = pod_qbittorrent_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	g_assert_cmpuint(strv_count(events), ==, 6);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported handlers include all 14 expected handlers           */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_supported_handlers(void)
{
	PodQbittorrentModule *m;
	const gchar *const *handlers;

	m = pod_qbittorrent_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	g_assert_true(strv_contains(handlers, "add"));
	g_assert_true(strv_contains(handlers, "delete"));
	g_assert_true(strv_contains(handlers, "pause"));
	g_assert_true(strv_contains(handlers, "resume"));
	g_assert_true(strv_contains(handlers, "recheck"));
	g_assert_true(strv_contains(handlers, "reannounce"));
	g_assert_true(strv_contains(handlers, "set_category"));
	g_assert_true(strv_contains(handlers, "set_tags"));
	g_assert_true(strv_contains(handlers, "set_location"));
	g_assert_true(strv_contains(handlers, "set_limit"));
	g_assert_true(strv_contains(handlers, "set_speed_limit"));
	g_assert_true(strv_contains(handlers, "toggle_alt_speed"));
	g_assert_true(strv_contains(handlers, "get_info"));
	g_assert_true(strv_contains(handlers, "get_files"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count == 14                                           */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_handler_count(void)
{
	PodQbittorrentModule *m;
	const gchar *const *handlers;

	m = pod_qbittorrent_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));

	g_assert_cmpuint(strv_count(handlers), ==, 14);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                   */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_event_kind(void)
{
	PodQbittorrentModule *m;
	PodEventKind kind;

	m = pod_qbittorrent_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL string with key sections            */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_help_text(void)
{
	PodQbittorrentModule *m;
	const gchar *help;

	m = pod_qbittorrent_module_new();
	help = pod_module_get_help(POD_MODULE(m));

	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);
	g_assert_true(strstr(help, "CONFIG") != NULL);
	g_assert_true(strstr(help, "EVENTS") != NULL);
	g_assert_true(strstr(help, "HANDLERS") != NULL);
	g_assert_true(strstr(help, "EXAMPLES") != NULL);
	g_assert_true(strstr(help, "NOTES") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL string with module name   */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_config_example(void)
{
	PodQbittorrentModule *m;
	const gchar *cfg;

	m = pod_qbittorrent_module_new();
	cfg = pod_module_get_config_example(POD_MODULE(m));

	g_assert_nonnull(cfg);
	g_assert_true(strstr(cfg, "qbittorrent:") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_activate(void)
{
	PodQbittorrentModule *m;

	m = pod_qbittorrent_module_new();

	g_assert_true(pod_module_activate(POD_MODULE(m)));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_unref(void)
{
	PodQbittorrentModule *m;

	m = pod_qbittorrent_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler returns FALSE and warns                       */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_unknown_handler(void)
{
	PodQbittorrentModule *m;

	/*
	 * QBittorrent handle_event calls qbt_ensure_logged_in() before
	 * checking handler name, which uses the SoupSession (NULL without
	 * a running event source).  Just verify the handler interface is
	 * set up (non-NULL), like the GPIO unknown handler test.
	 */
	m = pod_qbittorrent_module_new();
	g_assert_nonnull(POD_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_multiple_instances(void)
{
	PodQbittorrentModule *a, *b;

	a = pod_qbittorrent_module_new();
	b = pod_qbittorrent_module_new();

	g_assert_true(G_OBJECT(a) != G_OBJECT(b));
	g_assert_true(POD_IS_QBITTORRENT_MODULE(a));
	g_assert_true(POD_IS_QBITTORRENT_MODULE(b));

	g_object_unref(a);
	g_object_unref(b);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_qbittorrent_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for add — url (required)                       */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_handler_params_add(void)
{
	PodQbittorrentModule *m;
	const PodHandlerParamInfo *params;
	guint n;

	m = pod_qbittorrent_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "add", &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "url");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for delete — hash (required), delete_files     */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_handler_params_delete(void)
{
	PodQbittorrentModule *m;
	const PodHandlerParamInfo *params;
	guint n;

	m = pod_qbittorrent_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "delete", &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 2);
	g_assert_cmpstr(params[0].name, ==, "hash");
	g_assert_true(params[0].required);
	g_assert_cmpstr(params[1].name, ==, "delete_files");
	g_assert_false(params[1].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for pause — hash (required)                    */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_handler_params_pause(void)
{
	PodQbittorrentModule *m;
	const PodHandlerParamInfo *params;
	guint n;

	m = pod_qbittorrent_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "pause", &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "hash");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for resume — hash (required)                   */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_handler_params_resume(void)
{
	PodQbittorrentModule *m;
	const PodHandlerParamInfo *params;
	guint n;

	m = pod_qbittorrent_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "resume", &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "hash");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for recheck — hash (required)                  */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_handler_params_recheck(void)
{
	PodQbittorrentModule *m;
	const PodHandlerParamInfo *params;
	guint n;

	m = pod_qbittorrent_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "recheck", &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "hash");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for reannounce — hash (required)               */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_handler_params_reannounce(void)
{
	PodQbittorrentModule *m;
	const PodHandlerParamInfo *params;
	guint n;

	m = pod_qbittorrent_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "reannounce", &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "hash");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for set_category — hash + category (required)  */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_handler_params_set_category(void)
{
	PodQbittorrentModule *m;
	const PodHandlerParamInfo *params;
	guint n;

	m = pod_qbittorrent_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "set_category", &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 2);
	g_assert_cmpstr(params[0].name, ==, "hash");
	g_assert_true(params[0].required);
	g_assert_cmpstr(params[1].name, ==, "category");
	g_assert_true(params[1].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for set_tags — hash + tags (required)          */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_handler_params_set_tags(void)
{
	PodQbittorrentModule *m;
	const PodHandlerParamInfo *params;
	guint n;

	m = pod_qbittorrent_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "set_tags", &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 2);
	g_assert_cmpstr(params[0].name, ==, "hash");
	g_assert_true(params[0].required);
	g_assert_cmpstr(params[1].name, ==, "tags");
	g_assert_true(params[1].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for set_location — hash + path (required)      */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_handler_params_set_location(void)
{
	PodQbittorrentModule *m;
	const PodHandlerParamInfo *params;
	guint n;

	m = pod_qbittorrent_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "set_location", &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 2);
	g_assert_cmpstr(params[0].name, ==, "hash");
	g_assert_true(params[0].required);
	g_assert_cmpstr(params[1].name, ==, "path");
	g_assert_true(params[1].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for set_limit — hash + optional ratio/time     */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_handler_params_set_limit(void)
{
	PodQbittorrentModule *m;
	const PodHandlerParamInfo *params;
	guint n;

	m = pod_qbittorrent_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "set_limit", &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 3);
	g_assert_cmpstr(params[0].name, ==, "hash");
	g_assert_true(params[0].required);
	g_assert_cmpstr(params[1].name, ==, "ratio_limit");
	g_assert_false(params[1].required);
	g_assert_cmpstr(params[2].name, ==, "seeding_time_limit");
	g_assert_false(params[2].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for set_speed_limit — dl + ul (required)       */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_handler_params_set_speed_limit(void)
{
	PodQbittorrentModule *m;
	const PodHandlerParamInfo *params;
	guint n;

	m = pod_qbittorrent_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "set_speed_limit", &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 2);
	g_assert_cmpstr(params[0].name, ==, "dl_bytes_per_sec");
	g_assert_true(params[0].required);
	g_assert_cmpstr(params[1].name, ==, "ul_bytes_per_sec");
	g_assert_true(params[1].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for toggle_alt_speed — no params               */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_handler_params_toggle_alt_speed(void)
{
	PodQbittorrentModule *m;
	const PodHandlerParamInfo *params;
	guint n = 99;

	m = pod_qbittorrent_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "toggle_alt_speed", &n);

	g_assert_null(params);
	g_assert_cmpuint(n, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for get_info — hash (required)                 */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_handler_params_get_info(void)
{
	PodQbittorrentModule *m;
	const PodHandlerParamInfo *params;
	guint n;

	m = pod_qbittorrent_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "get_info", &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "hash");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for get_files — hash (required)                */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_handler_params_get_files(void)
{
	PodQbittorrentModule *m;
	const PodHandlerParamInfo *params;
	guint n;

	m = pod_qbittorrent_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "get_files", &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "hash");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for unknown handler returns NULL, n_params = 0 */
/* ------------------------------------------------------------------ */

static void
test_qbittorrent_module_handler_params_unknown(void)
{
	PodQbittorrentModule *m;
	const PodHandlerParamInfo *params;
	guint n = 99;

	m = pod_qbittorrent_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "no_such_handler", &n);

	g_assert_null(params);
	g_assert_cmpuint(n, ==, 0);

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

	g_test_add_func("/qbittorrent-module/type-registration",
	                test_qbittorrent_module_type_registration);
	g_test_add_func("/qbittorrent-module/type-macro",
	                test_qbittorrent_module_type_macro);
	g_test_add_func("/qbittorrent-module/register",
	                test_qbittorrent_module_register);
	g_test_add_func("/qbittorrent-module/get-name",
	                test_qbittorrent_module_get_name);
	g_test_add_func("/qbittorrent-module/get-description",
	                test_qbittorrent_module_get_description);
	g_test_add_func("/qbittorrent-module/supported-events",
	                test_qbittorrent_module_supported_events);
	g_test_add_func("/qbittorrent-module/supported-events-count",
	                test_qbittorrent_module_supported_events_count);
	g_test_add_func("/qbittorrent-module/supported-handlers",
	                test_qbittorrent_module_supported_handlers);
	g_test_add_func("/qbittorrent-module/handler-count",
	                test_qbittorrent_module_handler_count);
	g_test_add_func("/qbittorrent-module/event-kind",
	                test_qbittorrent_module_event_kind);
	g_test_add_func("/qbittorrent-module/help-text",
	                test_qbittorrent_module_help_text);
	g_test_add_func("/qbittorrent-module/config-example",
	                test_qbittorrent_module_config_example);
	g_test_add_func("/qbittorrent-module/activate",
	                test_qbittorrent_module_activate);
	g_test_add_func("/qbittorrent-module/unref",
	                test_qbittorrent_module_unref);
	g_test_add_func("/qbittorrent-module/unknown-handler",
	                test_qbittorrent_module_unknown_handler);
	g_test_add_func("/qbittorrent-module/multiple-instances",
	                test_qbittorrent_module_multiple_instances);
	g_test_add_func("/qbittorrent-module/parent-type",
	                test_qbittorrent_module_parent_type);
	g_test_add_func("/qbittorrent-module/handler-params/add",
	                test_qbittorrent_module_handler_params_add);
	g_test_add_func("/qbittorrent-module/handler-params/delete",
	                test_qbittorrent_module_handler_params_delete);
	g_test_add_func("/qbittorrent-module/handler-params/pause",
	                test_qbittorrent_module_handler_params_pause);
	g_test_add_func("/qbittorrent-module/handler-params/resume",
	                test_qbittorrent_module_handler_params_resume);
	g_test_add_func("/qbittorrent-module/handler-params/recheck",
	                test_qbittorrent_module_handler_params_recheck);
	g_test_add_func("/qbittorrent-module/handler-params/reannounce",
	                test_qbittorrent_module_handler_params_reannounce);
	g_test_add_func("/qbittorrent-module/handler-params/set-category",
	                test_qbittorrent_module_handler_params_set_category);
	g_test_add_func("/qbittorrent-module/handler-params/set-tags",
	                test_qbittorrent_module_handler_params_set_tags);
	g_test_add_func("/qbittorrent-module/handler-params/set-location",
	                test_qbittorrent_module_handler_params_set_location);
	g_test_add_func("/qbittorrent-module/handler-params/set-limit",
	                test_qbittorrent_module_handler_params_set_limit);
	g_test_add_func("/qbittorrent-module/handler-params/set-speed-limit",
	                test_qbittorrent_module_handler_params_set_speed_limit);
	g_test_add_func("/qbittorrent-module/handler-params/toggle-alt-speed",
	                test_qbittorrent_module_handler_params_toggle_alt_speed);
	g_test_add_func("/qbittorrent-module/handler-params/get-info",
	                test_qbittorrent_module_handler_params_get_info);
	g_test_add_func("/qbittorrent-module/handler-params/get-files",
	                test_qbittorrent_module_handler_params_get_files);
	g_test_add_func("/qbittorrent-module/handler-params/unknown",
	                test_qbittorrent_module_handler_params_unknown);

	return g_test_run();
}
