/*
 * test-db-module.c - Unit tests for PodSqliteModule (PodDbModule hierarchy)
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * PodDbModule is the abstract base; PodSqliteModule is a concrete subclass
 * that implements both PodEventSource (on_change) and PodEventHandler
 * (query, execute, execute_script, begin, commit, rollback, subscribe,
 * unsubscribe, pragma, table_info, attach, detach, backup).
 *
 * Include the module sources directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */

#include <podomation.h>
#include <string.h>

#include "../modules/db/base/pod-db-module.c"
#include "../modules/db/sqlite/pod-sqlite-module.c"

/* ------------------------------------------------------------------ */
/* Test 1: GType registration returns a valid, non-zero type           */
/* ------------------------------------------------------------------ */

static void
test_db_module_type_registration(void)
{
	GType type;

	type = pod_sqlite_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodSqliteModule");
}

/* ------------------------------------------------------------------ */
/* Test 2: type macros work correctly                                  */
/* ------------------------------------------------------------------ */

static void
test_db_module_type_macro(void)
{
	PodSqliteModule *m;

	m = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);
	g_assert_true(POD_IS_SQLITE_MODULE(m));
	g_assert_true(POD_IS_DB_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 3: pod_module_register returns correct type                    */
/* ------------------------------------------------------------------ */

static void
test_db_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_SQLITE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test 4: module name is "db_sqlite"                                  */
/* ------------------------------------------------------------------ */

static void
test_db_module_get_name(void)
{
	PodSqliteModule *m;
	const gchar *name;

	m = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "db_sqlite");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 5: module description is non-empty                             */
/* ------------------------------------------------------------------ */

static void
test_db_module_get_description(void)
{
	PodSqliteModule *m;
	const gchar *desc;

	m = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 6: supported events includes on_change                         */
/* ------------------------------------------------------------------ */

static void
test_db_module_supported_events(void)
{
	PodSqliteModule     *m;
	const gchar * const *events;
	gboolean             found_on_change = FALSE;
	guint                i;

	m = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_change") == 0)
			found_on_change = TRUE;
	}

	g_assert_true(found_on_change);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 7: supported events count is 1                                 */
/* ------------------------------------------------------------------ */

static void
test_db_module_supported_events_count(void)
{
	PodSqliteModule     *m;
	const gchar * const *events;
	guint                count = 0;

	m = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	while (events[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 1);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 8: supported handlers includes all 13                          */
/* ------------------------------------------------------------------ */

static void
test_db_module_supported_handlers(void)
{
	PodSqliteModule    *m;
	const gchar *const *handlers;
	gboolean found_query          = FALSE;
	gboolean found_execute        = FALSE;
	gboolean found_execute_script = FALSE;
	gboolean found_begin          = FALSE;
	gboolean found_commit         = FALSE;
	gboolean found_rollback       = FALSE;
	gboolean found_subscribe      = FALSE;
	gboolean found_unsubscribe    = FALSE;
	gboolean found_pragma         = FALSE;
	gboolean found_table_info     = FALSE;
	gboolean found_attach         = FALSE;
	gboolean found_detach         = FALSE;
	gboolean found_backup         = FALSE;
	guint i;

	m = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "query") == 0)
			found_query = TRUE;
		else if (g_strcmp0(handlers[i], "execute") == 0)
			found_execute = TRUE;
		else if (g_strcmp0(handlers[i], "execute_script") == 0)
			found_execute_script = TRUE;
		else if (g_strcmp0(handlers[i], "begin") == 0)
			found_begin = TRUE;
		else if (g_strcmp0(handlers[i], "commit") == 0)
			found_commit = TRUE;
		else if (g_strcmp0(handlers[i], "rollback") == 0)
			found_rollback = TRUE;
		else if (g_strcmp0(handlers[i], "subscribe") == 0)
			found_subscribe = TRUE;
		else if (g_strcmp0(handlers[i], "unsubscribe") == 0)
			found_unsubscribe = TRUE;
		else if (g_strcmp0(handlers[i], "pragma") == 0)
			found_pragma = TRUE;
		else if (g_strcmp0(handlers[i], "table_info") == 0)
			found_table_info = TRUE;
		else if (g_strcmp0(handlers[i], "attach") == 0)
			found_attach = TRUE;
		else if (g_strcmp0(handlers[i], "detach") == 0)
			found_detach = TRUE;
		else if (g_strcmp0(handlers[i], "backup") == 0)
			found_backup = TRUE;
	}

	g_assert_true(found_query);
	g_assert_true(found_execute);
	g_assert_true(found_execute_script);
	g_assert_true(found_begin);
	g_assert_true(found_commit);
	g_assert_true(found_rollback);
	g_assert_true(found_subscribe);
	g_assert_true(found_unsubscribe);
	g_assert_true(found_pragma);
	g_assert_true(found_table_info);
	g_assert_true(found_attach);
	g_assert_true(found_detach);
	g_assert_true(found_backup);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 9: handler count is 13                                         */
/* ------------------------------------------------------------------ */

static void
test_db_module_handler_count(void)
{
	PodSqliteModule    *m;
	const gchar *const *handlers;
	guint               count = 0;

	m = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 13);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 10: event kind is POD_EVENT_KIND_DATABASE                      */
/* ------------------------------------------------------------------ */

static void
test_db_module_event_kind(void)
{
	PodSqliteModule *m;
	PodEventKind     kind;

	m = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_DATABASE);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 11: property defaults (struct fields)                          */
/* ------------------------------------------------------------------ */

static void
test_db_module_property_defaults(void)
{
	PodSqliteModule *m;

	m = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);

	g_assert_true(m->wal_mode);
	g_assert_cmpuint(m->busy_timeout_ms, ==, 5000);
	g_assert_true(m->foreign_keys);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 12: property roundtrip - modify and verify struct fields       */
/* ------------------------------------------------------------------ */

static void
test_db_module_property_roundtrip(void)
{
	PodSqliteModule *m;

	m = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);

	/* wal_mode: TRUE -> FALSE -> TRUE */
	g_assert_true(m->wal_mode);
	m->wal_mode = FALSE;
	g_assert_false(m->wal_mode);
	m->wal_mode = TRUE;
	g_assert_true(m->wal_mode);

	/* busy_timeout_ms: 5000 -> 10000 */
	g_assert_cmpuint(m->busy_timeout_ms, ==, 5000);
	m->busy_timeout_ms = 10000;
	g_assert_cmpuint(m->busy_timeout_ms, ==, 10000);

	/* foreign_keys: TRUE -> FALSE */
	g_assert_true(m->foreign_keys);
	m->foreign_keys = FALSE;
	g_assert_false(m->foreign_keys);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 13: help text is non-empty and contains key sections           */
/* ------------------------------------------------------------------ */

static void
test_db_module_help_text(void)
{
	PodSqliteModule *m;
	const gchar *help;

	m = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);
	g_assert_nonnull(strstr(help, "CONFIG"));
	g_assert_nonnull(strstr(help, "HANDLERS"));
	g_assert_nonnull(strstr(help, "EXAMPLES"));
	g_assert_nonnull(strstr(help, "NOTES"));
	g_assert_nonnull(strstr(help, "pragma"));
	g_assert_nonnull(strstr(help, "backup"));
	g_assert_nonnull(strstr(help, "attach"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 14: config example is non-empty                                */
/* ------------------------------------------------------------------ */

static void
test_db_module_config_example(void)
{
	PodSqliteModule *m;
	const gchar *cfg;

	m = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);
	cfg = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(cfg);
	g_assert_true(strlen(cfg) > 0);
	g_assert_nonnull(strstr(cfg, "db_sqlite"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 15: activate with no db_path returns FALSE                     */
/* ------------------------------------------------------------------ */

static void
test_db_module_activate(void)
{
	PodSqliteModule *m;
	gboolean ret;

	m = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);

	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
	                      "*db_path is NULL*");
	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
	                      "*db_open failed*");
	ret = pod_module_activate(POD_MODULE(m));
	g_assert_false(ret);
	g_test_assert_expected_messages();

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 16: unref does not crash                                       */
/* ------------------------------------------------------------------ */

static void
test_db_module_unref(void)
{
	PodSqliteModule *m;

	m = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 17: unknown handler returns FALSE                              */
/* ------------------------------------------------------------------ */

static void
test_db_module_unknown_handler(void)
{
	PodSqliteModule *m;
	gboolean ret;

	m = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);

	ret = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "nonexistent", NULL, NULL, NULL);

	g_assert_false(ret);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 18: multiple instances are independent                         */
/* ------------------------------------------------------------------ */

static void
test_db_module_multiple_instances(void)
{
	PodSqliteModule *m1;
	PodSqliteModule *m2;

	m1 = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);
	m2 = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_SQLITE_MODULE(m1));
	g_assert_true(POD_IS_SQLITE_MODULE(m2));

	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test 19: parent type is POD_TYPE_DB_MODULE                          */
/* ------------------------------------------------------------------ */

static void
test_db_module_parent_type(void)
{
	GType type;
	GType parent;

	type   = pod_sqlite_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_DB_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test 20: handler params for query — sql (required)                  */
/* ------------------------------------------------------------------ */

static void
test_db_module_handler_params_query(void)
{
	PodSqliteModule           *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;

	m = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "query", &n);

	g_assert_cmpuint(n, >=, 1);
	g_assert_nonnull(params);

	g_assert_cmpstr(params[0].name, ==, "sql");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 21: handler params for execute — sql (required)                */
/* ------------------------------------------------------------------ */

static void
test_db_module_handler_params_execute(void)
{
	PodSqliteModule           *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;

	m = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "execute", &n);

	g_assert_cmpuint(n, >=, 1);
	g_assert_nonnull(params);

	g_assert_cmpstr(params[0].name, ==, "sql");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 22: handler params for pragma — name (required), value (opt)   */
/* ------------------------------------------------------------------ */

static void
test_db_module_handler_params_pragma(void)
{
	PodSqliteModule           *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;

	m = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "pragma", &n);

	g_assert_cmpuint(n, ==, 2);
	g_assert_nonnull(params);

	g_assert_cmpstr(params[0].name, ==, "name");
	g_assert_true(params[0].required);

	g_assert_cmpstr(params[1].name, ==, "value");
	g_assert_false(params[1].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 23: handler params for backup — path (required)                */
/* ------------------------------------------------------------------ */

static void
test_db_module_handler_params_backup(void)
{
	PodSqliteModule           *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;

	m = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "backup", &n);

	g_assert_cmpuint(n, ==, 1);
	g_assert_nonnull(params);

	g_assert_cmpstr(params[0].name, ==, "path");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test 24: handler params for unknown handler returns NULL            */
/* ------------------------------------------------------------------ */

static void
test_db_module_handler_params_unknown(void)
{
	PodSqliteModule           *m;
	const PodHandlerParamInfo *params;
	guint                      n = 99;

	m = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);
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
main(int argc, char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/db-module/type-registration",
	                test_db_module_type_registration);
	g_test_add_func("/db-module/type-macro",
	                test_db_module_type_macro);
	g_test_add_func("/db-module/register",
	                test_db_module_register);
	g_test_add_func("/db-module/get-name",
	                test_db_module_get_name);
	g_test_add_func("/db-module/get-description",
	                test_db_module_get_description);
	g_test_add_func("/db-module/supported-events",
	                test_db_module_supported_events);
	g_test_add_func("/db-module/supported-events-count",
	                test_db_module_supported_events_count);
	g_test_add_func("/db-module/supported-handlers",
	                test_db_module_supported_handlers);
	g_test_add_func("/db-module/handler-count",
	                test_db_module_handler_count);
	g_test_add_func("/db-module/event-kind",
	                test_db_module_event_kind);
	g_test_add_func("/db-module/property-defaults",
	                test_db_module_property_defaults);
	g_test_add_func("/db-module/property-roundtrip",
	                test_db_module_property_roundtrip);
	g_test_add_func("/db-module/help-text",
	                test_db_module_help_text);
	g_test_add_func("/db-module/config-example",
	                test_db_module_config_example);
	g_test_add_func("/db-module/activate",
	                test_db_module_activate);
	g_test_add_func("/db-module/unref",
	                test_db_module_unref);
	g_test_add_func("/db-module/unknown-handler",
	                test_db_module_unknown_handler);
	g_test_add_func("/db-module/multiple-instances",
	                test_db_module_multiple_instances);
	g_test_add_func("/db-module/parent-type",
	                test_db_module_parent_type);
	g_test_add_func("/db-module/handler-params-query",
	                test_db_module_handler_params_query);
	g_test_add_func("/db-module/handler-params-execute",
	                test_db_module_handler_params_execute);
	g_test_add_func("/db-module/handler-params-pragma",
	                test_db_module_handler_params_pragma);
	g_test_add_func("/db-module/handler-params-backup",
	                test_db_module_handler_params_backup);
	g_test_add_func("/db-module/handler-params-unknown",
	                test_db_module_handler_params_unknown);

	return g_test_run();
}
