/*
 * test-redis-module.c - Unit tests for PodRedisModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * PodRedisModule implements both PodEventSource (on_message, on_subscribe_ok,
 * on_error) and PodEventHandler (subscribe, psubscribe, publish, set, get,
 * del, expire, lpush, rpush, lrange, hset, hget, hdel, incr, keys).
 */

#include <podomation.h>
#include <string.h>

/*
 * Include the module sources directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 * Order matters: source first, then handler, then module.
 */
#include "../modules/redis/pod-redis-source.c"
#include "../modules/redis/pod-redis-handler.c"
#include "../modules/redis/pod-redis-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_redis_module_type_registration(void)
{
	GType type;

	type = pod_redis_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodRedisModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_IS_REDIS_MODULE type macro works                          */
/* ------------------------------------------------------------------ */

static void
test_redis_module_type_macro(void)
{
	PodRedisModule *m;

	m = pod_redis_module_new();
	g_assert_true(POD_IS_REDIS_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_redis_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_REDIS_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "redis"                                      */
/* ------------------------------------------------------------------ */

static void
test_redis_module_get_name(void)
{
	PodRedisModule *m;
	const gchar *name;

	m = pod_redis_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "redis");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL non-empty string             */
/* ------------------------------------------------------------------ */

static void
test_redis_module_get_description(void)
{
	PodRedisModule *m;
	const gchar *desc;

	m = pod_redis_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events include all expected events                  */
/* ------------------------------------------------------------------ */

static void
test_redis_module_supported_events(void)
{
	PodRedisModule      *m;
	const gchar * const *events;
	gboolean             found_message      = FALSE;
	gboolean             found_subscribe_ok = FALSE;
	gboolean             found_error        = FALSE;
	guint                i;

	m = pod_redis_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_message") == 0)
			found_message = TRUE;
		else if (g_strcmp0(events[i], "on_subscribe_ok") == 0)
			found_subscribe_ok = TRUE;
		else if (g_strcmp0(events[i], "on_error") == 0)
			found_error = TRUE;
	}

	g_assert_true(found_message);
	g_assert_true(found_subscribe_ok);
	g_assert_true(found_error);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event count is 3                                              */
/* ------------------------------------------------------------------ */

static void
test_redis_module_supported_events_count(void)
{
	PodRedisModule      *m;
	const gchar * const *events;
	guint                count = 0;

	m = pod_redis_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	while (events[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 3);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported handlers include all expected handlers              */
/* ------------------------------------------------------------------ */

static void
test_redis_module_supported_handlers(void)
{
	PodRedisModule      *m;
	const gchar * const *handlers;
	gboolean             found_subscribe  = FALSE;
	gboolean             found_psubscribe = FALSE;
	gboolean             found_publish    = FALSE;
	gboolean             found_set        = FALSE;
	gboolean             found_get        = FALSE;
	gboolean             found_del        = FALSE;
	gboolean             found_expire     = FALSE;
	gboolean             found_lpush      = FALSE;
	gboolean             found_rpush      = FALSE;
	gboolean             found_lrange     = FALSE;
	gboolean             found_hset       = FALSE;
	gboolean             found_hget       = FALSE;
	gboolean             found_hdel       = FALSE;
	gboolean             found_incr       = FALSE;
	gboolean             found_keys       = FALSE;
	guint                i;

	m = pod_redis_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "subscribe") == 0)
			found_subscribe = TRUE;
		else if (g_strcmp0(handlers[i], "psubscribe") == 0)
			found_psubscribe = TRUE;
		else if (g_strcmp0(handlers[i], "publish") == 0)
			found_publish = TRUE;
		else if (g_strcmp0(handlers[i], "set") == 0)
			found_set = TRUE;
		else if (g_strcmp0(handlers[i], "get") == 0)
			found_get = TRUE;
		else if (g_strcmp0(handlers[i], "del") == 0)
			found_del = TRUE;
		else if (g_strcmp0(handlers[i], "expire") == 0)
			found_expire = TRUE;
		else if (g_strcmp0(handlers[i], "lpush") == 0)
			found_lpush = TRUE;
		else if (g_strcmp0(handlers[i], "rpush") == 0)
			found_rpush = TRUE;
		else if (g_strcmp0(handlers[i], "lrange") == 0)
			found_lrange = TRUE;
		else if (g_strcmp0(handlers[i], "hset") == 0)
			found_hset = TRUE;
		else if (g_strcmp0(handlers[i], "hget") == 0)
			found_hget = TRUE;
		else if (g_strcmp0(handlers[i], "hdel") == 0)
			found_hdel = TRUE;
		else if (g_strcmp0(handlers[i], "incr") == 0)
			found_incr = TRUE;
		else if (g_strcmp0(handlers[i], "keys") == 0)
			found_keys = TRUE;
	}

	g_assert_true(found_subscribe);
	g_assert_true(found_psubscribe);
	g_assert_true(found_publish);
	g_assert_true(found_set);
	g_assert_true(found_get);
	g_assert_true(found_del);
	g_assert_true(found_expire);
	g_assert_true(found_lpush);
	g_assert_true(found_rpush);
	g_assert_true(found_lrange);
	g_assert_true(found_hset);
	g_assert_true(found_hget);
	g_assert_true(found_hdel);
	g_assert_true(found_incr);
	g_assert_true(found_keys);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count is 15                                           */
/* ------------------------------------------------------------------ */

static void
test_redis_module_handler_count(void)
{
	PodRedisModule      *m;
	const gchar * const *handlers;
	guint                count = 0;

	m = pod_redis_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 15);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event kind is POD_EVENT_KIND_CUSTOM                           */
/* ------------------------------------------------------------------ */

static void
test_redis_module_event_kind(void)
{
	PodRedisModule *m;
	PodEventKind    kind;

	m = pod_redis_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: default host property is "127.0.0.1"                          */
/* ------------------------------------------------------------------ */

static void
test_redis_module_property_host(void)
{
	PodRedisModule *m;
	gchar *val = NULL;

	m = pod_redis_module_new();
	g_object_get(m, "host", &val, NULL);
	g_assert_cmpstr(val, ==, "127.0.0.1");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: default port property is 6379                                 */
/* ------------------------------------------------------------------ */

static void
test_redis_module_property_port(void)
{
	PodRedisModule *m;
	guint val = 0;

	m = pod_redis_module_new();
	g_object_get(m, "port", &val, NULL);
	g_assert_cmpuint(val, ==, 6379);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: default password property is NULL                             */
/* ------------------------------------------------------------------ */

static void
test_redis_module_property_password(void)
{
	PodRedisModule *m;
	gchar *val = NULL;

	m = pod_redis_module_new();
	g_object_get(m, "password", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: default db-index property is 0                                */
/* ------------------------------------------------------------------ */

static void
test_redis_module_property_db_index(void)
{
	PodRedisModule *m;
	guint val = 99;

	m = pod_redis_module_new();
	g_object_get(m, "db-index", &val, NULL);
	g_assert_cmpuint(val, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: default use-tls property is FALSE                             */
/* ------------------------------------------------------------------ */

static void
test_redis_module_property_use_tls(void)
{
	PodRedisModule *m;
	gboolean val = TRUE;

	m = pod_redis_module_new();
	g_object_get(m, "use-tls", &val, NULL);
	g_assert_false(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: default connect-timeout-ms property is 5000                   */
/* ------------------------------------------------------------------ */

static void
test_redis_module_property_connect_timeout(void)
{
	PodRedisModule *m;
	guint val = 0;

	m = pod_redis_module_new();
	g_object_get(m, "connect-timeout-ms", &val, NULL);
	g_assert_cmpuint(val, ==, 5000);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property roundtrip - set/get all properties                   */
/* ------------------------------------------------------------------ */

static void
test_redis_module_property_roundtrip(void)
{
	PodRedisModule *m;
	gchar    *str_val  = NULL;
	guint     uint_val = 0;
	gboolean  bool_val = FALSE;

	m = pod_redis_module_new();

	/* host */
	g_object_set(m, "host", "10.0.0.5", NULL);
	g_object_get(m, "host", &str_val, NULL);
	g_assert_cmpstr(str_val, ==, "10.0.0.5");
	g_free(str_val);
	str_val = NULL;

	/* port */
	g_object_set(m, "port", (guint)6380, NULL);
	g_object_get(m, "port", &uint_val, NULL);
	g_assert_cmpuint(uint_val, ==, 6380);

	/* password */
	g_object_set(m, "password", "s3cret", NULL);
	g_object_get(m, "password", &str_val, NULL);
	g_assert_cmpstr(str_val, ==, "s3cret");
	g_free(str_val);
	str_val = NULL;

	/* db-index */
	g_object_set(m, "db-index", (guint)5, NULL);
	g_object_get(m, "db-index", &uint_val, NULL);
	g_assert_cmpuint(uint_val, ==, 5);

	/* use-tls */
	g_object_set(m, "use-tls", TRUE, NULL);
	g_object_get(m, "use-tls", &bool_val, NULL);
	g_assert_true(bool_val);

	/* connect-timeout-ms */
	g_object_set(m, "connect-timeout-ms", (guint)10000, NULL);
	g_object_get(m, "connect-timeout-ms", &uint_val, NULL);
	g_assert_cmpuint(uint_val, ==, 10000);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL non-empty string                    */
/* ------------------------------------------------------------------ */

static void
test_redis_module_help_text(void)
{
	PodRedisModule *m;
	const gchar *help;

	m = pod_redis_module_new();
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL non-empty string          */
/* ------------------------------------------------------------------ */

static void
test_redis_module_config_example(void)
{
	PodRedisModule *m;
	const gchar *cfg;

	m = pod_redis_module_new();
	cfg = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(cfg);
	g_assert_true(strlen(cfg) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate runs without crash (expect warning)                  */
/* ------------------------------------------------------------------ */

static void
test_redis_module_activate(void)
{
	PodRedisModule *m;

	m = pod_redis_module_new();

	g_assert_true(pod_module_activate(POD_MODULE(m)));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_redis_module_unref(void)
{
	PodRedisModule *m;

	m = pod_redis_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler returns FALSE                                 */
/* ------------------------------------------------------------------ */

static void
test_redis_module_unknown_handler(void)
{
	PodRedisModule *m;
	gboolean ret;

	m = pod_redis_module_new();

	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*");
	ret = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "nonexistent", NULL, NULL, NULL);
	g_test_assert_expected_messages();

	g_assert_false(ret);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_redis_module_multiple_instances(void)
{
	PodRedisModule *m1;
	PodRedisModule *m2;

	m1 = pod_redis_module_new();
	m2 = pod_redis_module_new();
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_REDIS_MODULE(m1));
	g_assert_true(POD_IS_REDIS_MODULE(m2));

	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_redis_module_parent_type(void)
{
	GType type;
	GType parent;

	type   = pod_redis_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for subscribe                                  */
/* ------------------------------------------------------------------ */

static void
test_redis_module_handler_params_subscribe(void)
{
	PodRedisModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;

	m = pod_redis_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "subscribe", &n);

	g_assert_cmpuint(n, >=, 1);
	g_assert_nonnull(params);

	g_assert_cmpstr(params[0].name, ==, "channels");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for publish                                    */
/* ------------------------------------------------------------------ */

static void
test_redis_module_handler_params_publish(void)
{
	PodRedisModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;

	m = pod_redis_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "publish", &n);

	g_assert_cmpuint(n, >=, 1);
	g_assert_nonnull(params);

	g_assert_cmpstr(params[0].name, ==, "channel");
	g_assert_true(params[0].required);

	g_assert_cmpstr(params[1].name, ==, "message");
	g_assert_false(params[1].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for set                                        */
/* ------------------------------------------------------------------ */

static void
test_redis_module_handler_params_set(void)
{
	PodRedisModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;

	m = pod_redis_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "set", &n);

	g_assert_cmpuint(n, >=, 1);
	g_assert_nonnull(params);

	g_assert_cmpstr(params[0].name, ==, "key");
	g_assert_true(params[0].required);

	g_assert_cmpstr(params[1].name, ==, "value");
	g_assert_false(params[1].required);

	g_assert_cmpstr(params[2].name, ==, "expire_seconds");
	g_assert_false(params[2].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for get                                        */
/* ------------------------------------------------------------------ */

static void
test_redis_module_handler_params_get(void)
{
	PodRedisModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;

	m = pod_redis_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "get", &n);

	g_assert_cmpuint(n, >=, 1);
	g_assert_nonnull(params);

	g_assert_cmpstr(params[0].name, ==, "key");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for del                                        */
/* ------------------------------------------------------------------ */

static void
test_redis_module_handler_params_del(void)
{
	PodRedisModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;

	m = pod_redis_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "del", &n);

	g_assert_cmpuint(n, >=, 1);
	g_assert_nonnull(params);

	g_assert_cmpstr(params[0].name, ==, "keys");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for hset                                       */
/* ------------------------------------------------------------------ */

static void
test_redis_module_handler_params_hset(void)
{
	PodRedisModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;

	m = pod_redis_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "hset", &n);

	g_assert_cmpuint(n, >=, 2);
	g_assert_nonnull(params);

	g_assert_cmpstr(params[0].name, ==, "key");
	g_assert_true(params[0].required);

	g_assert_cmpstr(params[1].name, ==, "field");
	g_assert_true(params[1].required);

	g_assert_cmpstr(params[2].name, ==, "value");
	g_assert_false(params[2].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for lrange                                     */
/* ------------------------------------------------------------------ */

static void
test_redis_module_handler_params_lrange(void)
{
	PodRedisModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;

	m = pod_redis_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "lrange", &n);

	g_assert_cmpuint(n, >=, 1);
	g_assert_nonnull(params);

	g_assert_cmpstr(params[0].name, ==, "key");
	g_assert_true(params[0].required);

	g_assert_cmpstr(params[1].name, ==, "start");
	g_assert_false(params[1].required);

	g_assert_cmpstr(params[2].name, ==, "stop");
	g_assert_false(params[2].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for keys                                       */
/* ------------------------------------------------------------------ */

static void
test_redis_module_handler_params_keys(void)
{
	PodRedisModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;

	m = pod_redis_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "keys", &n);

	g_assert_cmpuint(n, >=, 1);
	g_assert_nonnull(params);

	g_assert_cmpstr(params[0].name, ==, "pattern");
	g_assert_false(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for unknown handler                            */
/* ------------------------------------------------------------------ */

static void
test_redis_module_handler_params_unknown(void)
{
	PodRedisModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n = 99;

	m = pod_redis_module_new();
	params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
	                                              "no_such_handler", &n);
	g_assert_null(params);
	g_assert_cmpuint(n, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */


/* ------------------------------------------------------------------ */
/* Per-pod targets                                                     */
/*                                                                     */
/* The module took its target only from the `modules:` YAML block, so   */
/* one engine could talk to exactly one server. Each pod now names its  */
/* own, falling back to the module-level config when it does not.       */
/* ------------------------------------------------------------------ */

static void
test_instance_keeps_ctor_target(void)
{
    PodRedisModule    *tmpl;
    PodModule *inst;
    GPtrArray *args;
    gchar     *val = NULL;

    tmpl = pod_redis_module_new();

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("cache-a"));

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_assert_nonnull(inst);

    g_object_get(inst, "host", &val, NULL);
    g_assert_cmpstr(val, ==, "cache-a");

    g_free(val);
    g_ptr_array_unref(args);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

static void
test_instances_target_different_servers(void)
{
    PodRedisModule    *tmpl;
    PodModule *a;
    PodModule *b;
    GPtrArray *args;
    gchar     *va = NULL;
    gchar     *vb = NULL;

    tmpl = pod_redis_module_new();

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("cache-a"));
    a = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("cache-b"));
    b = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    g_object_get(a, "host", &va, NULL);
    g_object_get(b, "host", &vb, NULL);

    g_assert_cmpstr(va, ==, "cache-a");
    g_assert_cmpstr(vb, ==, "cache-b");
    g_assert_true(a != b);

    g_free(va);
    g_free(vb);
    g_object_unref(a);
    g_object_unref(b);
    g_object_unref(tmpl);
}

/* No constructor argument: the module-level config must still apply. */
static void
test_instance_inherits_module_config(void)
{
    PodRedisModule    *tmpl;
    PodModule *inst;
    gchar     *val = NULL;

    tmpl = pod_redis_module_new();
    g_object_set(tmpl, "host", "cache-a", NULL);

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", NULL);
    g_assert_nonnull(inst);

    g_object_get(inst, "host", &val, NULL);
    g_assert_cmpstr(val, ==, "cache-a");

    g_free(val);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/redis-module/type-registration",
	                test_redis_module_type_registration);
	g_test_add_func("/redis-module/type-macro",
	                test_redis_module_type_macro);
	g_test_add_func("/redis-module/register",
	                test_redis_module_register);
	g_test_add_func("/redis-module/get-name",
	                test_redis_module_get_name);
	g_test_add_func("/redis-module/get-description",
	                test_redis_module_get_description);
	g_test_add_func("/redis-module/supported-events",
	                test_redis_module_supported_events);
	g_test_add_func("/redis-module/supported-events-count",
	                test_redis_module_supported_events_count);
	g_test_add_func("/redis-module/supported-handlers",
	                test_redis_module_supported_handlers);
	g_test_add_func("/redis-module/handler-count",
	                test_redis_module_handler_count);
	g_test_add_func("/redis-module/event-kind",
	                test_redis_module_event_kind);
	g_test_add_func("/redis-module/property-host",
	                test_redis_module_property_host);
	g_test_add_func("/redis-module/property-port",
	                test_redis_module_property_port);
	g_test_add_func("/redis-module/property-password",
	                test_redis_module_property_password);
	g_test_add_func("/redis-module/property-db-index",
	                test_redis_module_property_db_index);
	g_test_add_func("/redis-module/property-use-tls",
	                test_redis_module_property_use_tls);
	g_test_add_func("/redis-module/property-connect-timeout",
	                test_redis_module_property_connect_timeout);
	g_test_add_func("/redis-module/property-roundtrip",
	                test_redis_module_property_roundtrip);
	g_test_add_func("/redis-module/help-text",
	                test_redis_module_help_text);
	g_test_add_func("/redis-module/config-example",
	                test_redis_module_config_example);
	g_test_add_func("/redis-module/activate",
	                test_redis_module_activate);
	g_test_add_func("/redis-module/unref",
	                test_redis_module_unref);
	g_test_add_func("/redis-module/unknown-handler",
	                test_redis_module_unknown_handler);
	g_test_add_func("/redis-module/multiple-instances",
	                test_redis_module_multiple_instances);
	g_test_add_func("/redis-module/parent-type",
	                test_redis_module_parent_type);
	g_test_add_func("/redis-module/handler-params-subscribe",
	                test_redis_module_handler_params_subscribe);
	g_test_add_func("/redis-module/handler-params-publish",
	                test_redis_module_handler_params_publish);
	g_test_add_func("/redis-module/handler-params-set",
	                test_redis_module_handler_params_set);
	g_test_add_func("/redis-module/handler-params-get",
	                test_redis_module_handler_params_get);
	g_test_add_func("/redis-module/handler-params-del",
	                test_redis_module_handler_params_del);
	g_test_add_func("/redis-module/handler-params-hset",
	                test_redis_module_handler_params_hset);
	g_test_add_func("/redis-module/handler-params-lrange",
	                test_redis_module_handler_params_lrange);
	g_test_add_func("/redis-module/handler-params-keys",
	                test_redis_module_handler_params_keys);
	g_test_add_func("/redis-module/handler-params-unknown",
	                test_redis_module_handler_params_unknown);

	g_test_add_func("/redis/instance/keeps-ctor-target",
	                test_instance_keeps_ctor_target);
	g_test_add_func("/redis/instance/different-servers",
	                test_instances_target_different_servers);
	g_test_add_func("/redis/instance/inherits-config",
	                test_instance_inherits_module_config);

	return g_test_run();
}
