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
#include <gio/gunixsocketaddress.h>

/*
 * Where every host leads when this is set: a socket in a directory of the
 * test's own, so that a pod is started by the very code that starts one
 * and still needs no port.
 */
static gchar *server_path = NULL;

static GSocketConnection *
connect_to_server_path(GSocketClient  *client,
                       const gchar    *host,
                       guint16         port,
                       GCancellable   *cancellable,
                       GError        **error)
{
	g_autoptr(GSocketAddress) local = NULL;

	if (server_path == NULL)
		return g_socket_client_connect_to_host(client, host, port,
		                                       cancellable, error);
	local = g_unix_socket_address_new(server_path);
	return g_socket_client_connect(client, G_SOCKET_CONNECTABLE(local),
	                               cancellable, error);
}

#define g_socket_client_connect_to_host connect_to_server_path

/*
 * Include the module sources directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 * Order matters: source first, then handler, then module.
 */
#include "../modules/redis/pod-redis-source.c"
#include "../modules/redis/pod-redis-handler.c"
#include "../modules/redis/pod-redis-module.c"

#include "pod-test-socketpair.h"
#include "pod-test-quiet.h"
#include "pod-test-variant.h"

#include <glib/gstdio.h>

#ifdef HAVE_GNUTLS
#include <gnutls/gnutls.h>
#include <gnutls/x509.h>
#endif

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
/* Test: event count is 4                                              */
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

	g_assert_cmpuint(count, ==, 4);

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

/* ------------------------------------------------------------------ */
/* What a server may send                                              */
/* ------------------------------------------------------------------ */

/* Has the client read @bytes and then the end of the connection. */
static gchar *
wire_reply(const gchar  *bytes,
           gssize        length,
           GError      **error)
{
	GSocketConnection *ours;
	GSocket           *server;
	RedisConn         *conn;
	gchar             *reply;

	pod_test_socketpair(&ours, &server);
	pod_test_socketpair_write(server, bytes, length);
	g_object_unref(server);

	conn = redis_conn_new(G_IO_STREAM(ours));
	g_object_unref(ours);
	reply = redis_parse_reply(conn, error);
	redis_conn_free(conn);
	return reply;
}

static void
test_redis_wire_replies(void)
{
	static const struct {
		const gchar *bytes;
		const gchar *reply;
	} good[] = {
		{ "+OK\r\n", "OK" },
		{ ":-42\r\n", "-42" },
		{ "$6\r\nfoobar\r\n", "foobar" },
		{ "$4\r\na\r\nb\r\n", "a\r\nb" },
		{ "$0\r\n\r\n", "" },
		{ "$-1\r\n", "" },
		{ "*0\r\n", "" },
		{ "*-1\r\n", "" },
		{ "*3\r\n+a\r\n*2\r\n:1\r\n:2\r\n$1\r\nb\r\n", "a\n1\n2\nb" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(good); i++) {
		g_autoptr(GError) error = NULL;
		g_autofree gchar *reply = wire_reply(good[i].bytes, -1, &error);

		g_assert_no_error(error);
		g_assert_cmpstr(reply, ==, good[i].reply);
	}
}

static void
test_redis_wire_bad_replies(void)
{
	static const gchar *const bad[] = {
		"\r\n",
		"?\r\n",
		"$\r\n",
		"$x\r\n",
		"$-2\r\n",
		"$3x\r\nabc\r\n",
		"$ 3\r\nabc\r\n",
		"$2\r\nabc\r\n",
		"$3\r\nab",
		"$99999999999999999999\r\n",
		"$9223372036854775807\r\n",
		"*-2\r\n",
		"*4294967297\r\n",
		"*2\r\n+a\r\n",
		"*1\r\n-ERR no\r\n"
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(bad); i++) {
		g_autoptr(GError) error = NULL;
		g_autofree gchar *reply = wire_reply(bad[i], -1, &error);

		if (reply != NULL)
			g_error("\"%s\" was read as \"%s\"", bad[i], reply);
		g_assert_nonnull(error);
	}
}

/* Arrays in arrays, as deep as is allowed and then one more. */
static void
test_redis_wire_depth(void)
{
	guint depth;

	for (depth = REDIS_MAX_DEPTH; depth <= REDIS_MAX_DEPTH + 1; depth++) {
		g_autoptr(GString) bytes = g_string_new(NULL);
		g_autoptr(GError)  error = NULL;
		g_autofree gchar  *reply = NULL;
		guint              i;

		for (i = 0; i < depth; i++)
			g_string_append(bytes, "*1\r\n");
		g_string_append(bytes, "+x\r\n");

		reply = wire_reply(bytes->str, -1, &error);
		if (depth <= REDIS_MAX_DEPTH)
			g_assert_cmpstr(reply, ==, "x");
		else
			g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
	}
}

/* What is announced is not set aside until it comes, and what comes is
 * counted over the whole reply. */
static void
test_redis_wire_sizes(void)
{
	g_autoptr(GString) line = g_string_new("+");
	g_autoptr(GError)  error = NULL;
	g_autofree gchar  *reply = NULL;
	gsize              left = 10;
	guint              i;

	g_assert_null(wire_reply("$67108865\r\n", -1, &error));
	g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
	g_clear_error(&error);

	g_assert_null(wire_reply("$67108864\r\nx", -1, &error));
	g_assert_error(error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE);
	g_clear_error(&error);

	g_assert_null(wire_reply("$60000000\r\nx", -1, &error));
	g_assert_error(error, G_IO_ERROR, G_IO_ERROR_CONNECTION_CLOSED);
	g_clear_error(&error);

	/* A line without an end. */
	for (i = 0; i < REDIS_MAX_LINE_BYTES + 10; i++)
		g_string_append_c(line, 'x');
	g_assert_null(wire_reply(line->str, (gssize)line->len, &error));
	g_assert_error(error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE);
	g_clear_error(&error);

	/* Small parts, together too many. */
	g_assert_true(redis_take(&left, 6, &error));
	g_assert_false(redis_take(&left, 6, &error));
	g_assert_error(error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE);
	g_clear_error(&error);

	/* A long one that is allowed comes whole. */
	{
		g_autofree gchar *text = g_strnfill(100000, 'y');
		g_autofree gchar *bytes = g_strdup_printf("$100000\r\n%s\r\n",
		                                          text);

		reply = wire_reply(bytes, -1, &error);
		g_assert_no_error(error);
		g_assert_cmpstr(reply, ==, text);
	}
}

/* ------------------------------------------------------------------ */
/* Published messages                                                  */
/* ------------------------------------------------------------------ */

typedef struct {
	GString *messages;
	guint    errors;
	guint    lost;
} WireEvents;

static void
on_wire_event(PodModule   *module,
              const gchar *event_name,
              GVariant    *event_data,
              gpointer     user_data)
{
	WireEvents  *events = user_data;
	const gchar *channel = NULL;
	const gchar *message = NULL;

	(void)module;

	if (g_strcmp0(event_name, "on_error") == 0)
		events->errors++;
	else if (g_strcmp0(event_name, "on_disconnected") == 0) {
		g_assert_true(g_variant_lookup(event_data, "error", "&s",
		                               &message));
		g_assert_cmpstr(message, !=, "");
		events->lost++;
	} else if (g_strcmp0(event_name, "on_message") == 0) {
		g_variant_lookup(event_data, "channel", "&s", &channel);
		g_variant_lookup(event_data, "message", "&s", &message);
		g_string_append_printf(events->messages, "%s=%s;", channel,
		                       message);
	}
}

/* Messages are read until one cannot be, and that is said once: the
 * reader went round for ever, saying it each time. */
static void
test_redis_wire_published(void)
{
	static const struct {
		const gchar *bytes;
		const gchar *messages;
	} streams[] = {
		{ "*3\r\n$7\r\nmessage\r\n$1\r\nc\r\n$2\r\nhi\r\n"
		  "*4\r\n$8\r\npmessage\r\n$1\r\n*\r\n$1\r\nd\r\n$1\r\nx\r\n",
		  "c=hi;d=x;" },
		{ "*3\r\n$7\r\nmessage\r\n$1\r\nc\r\n$2\r\nhi\r\n"
		  "*5\r\n+message\r\n+c\r\n+1\r\n+2\r\n+3\r\n"
		  "*3\r\n$7\r\nmessage\r\n$1\r\nc\r\n$2\r\nno\r\n",
		  "c=hi;" },
		{ "*2\r\n+message\r\n+c\r\n", "" },
		/* Not something a message starts with: what follows it may be
		 * the middle of anything. */
		{ "?what\r\n"
		  "*3\r\n$7\r\nmessage\r\n$1\r\nc\r\n$2\r\nno\r\n", "" },
		{ "\r\n*3\r\n$7\r\nmessage\r\n$1\r\nc\r\n$2\r\nno\r\n", "" },
		{ "", "" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(streams); i++) {
		g_autoptr(GMainContext)  context = g_main_context_new();
		PodRedisModule          *self = pod_redis_module_new();
		GSocketConnection       *ours;
		GSocket                 *server;
		WireEvents               events = { NULL, 0, 0 };

		events.messages = g_string_new(NULL);
		g_signal_connect(self, "event-fired", G_CALLBACK(on_wire_event),
		                 &events);

		pod_test_socketpair(&ours, &server);
		pod_test_socketpair_write(server, streams[i].bytes, -1);
		g_object_unref(server);

		self->main_context = g_main_context_ref(context);
		self->sub_conn = redis_conn_new(G_IO_STREAM(ours));
		self->sub_cancel = g_cancellable_new();
		redis_conn_subscriber(self->sub_conn, self->sub_cancel);
		self->running = TRUE;
		self->sub_thread = g_thread_new("redis-sub",
		                                redis_sub_thread_func, self);

		/* It ends by itself. */
		g_thread_join(g_steal_pointer(&self->sub_thread));
		pod_test_drain(context, 1000);

		g_assert_cmpstr(events.messages->str, ==, streams[i].messages);
		g_assert_cmpuint(events.errors, ==, 1);
		g_assert_cmpuint(events.lost, ==, 1);

		/* Asking for more on it is refused, not lost. */
		{
			PodTestQuiet      quiet;
			g_autofree gchar *said = NULL;

			pod_test_quiet_begin(&quiet);
			g_assert_false(pod_event_handler_handle_event(
			    POD_EVENT_HANDLER(self), "subscribe", NULL,
			    pod_test_variant_owned(g_variant_new("(s)", "news")),
			    NULL));
			said = pod_test_quiet_end(&quiet);
			g_assert_nonnull(strstr(said, "is lost"));
		}

		pod_event_source_stop(POD_EVENT_SOURCE(self));
		g_string_free(events.messages, TRUE);
		g_object_unref(ours);
		g_object_unref(self);
	}
}

/* Lets @context run until @events holds @messages, for ten seconds. */
static void
wait_for_messages(GMainContext *context,
                  WireEvents   *events,
                  const gchar  *messages)
{
	gint64 end = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;

	while (g_strcmp0(events->messages->str, messages) != 0 &&
	       g_get_monotonic_time() < end) {
		if (!g_main_context_iteration(context, FALSE))
			g_usleep(1000);
	}
	g_assert_cmpstr(events->messages->str, ==, messages);
}

/* Opens server_path, for a server to accept on. */
static GSocketListener *
listen_on_server_path(void)
{
	g_autofree gchar         *directory = NULL;
	g_autoptr(GSocketAddress) address = NULL;
	GSocketListener          *listener = g_socket_listener_new();
	GError                   *error = NULL;

	directory = g_dir_make_tmp("pod-redis-XXXXXX", &error);
	g_assert_no_error(error);
	server_path = g_build_filename(directory, "s", NULL);
	address = g_unix_socket_address_new(server_path);
	g_socket_listener_add_address(listener, address, G_SOCKET_TYPE_STREAM,
	                              G_SOCKET_PROTOCOL_DEFAULT, NULL, NULL,
	                              &error);
	g_assert_no_error(error);
	return listener;
}

static void
close_server_path(GSocketListener *listener)
{
	g_autofree gchar *directory = g_path_get_dirname(server_path);

	g_socket_listener_close(listener);
	g_object_unref(listener);
	g_unlink(server_path);
	g_rmdir(directory);
	g_clear_pointer(&server_path, g_free);
}

/* Announces a message and then sends it a byte at a time, until nobody is
 * there or for fifteen seconds. */
static gpointer
dripping_server_thread(gpointer user_data)
{
	static const gchar            start[] = "*3\r\n$7\r\nmessage\r\n$1\r\nc\r\n"
	                                        "$1000\r\n";
	g_autoptr(GSocketConnection) conn = NULL;
	GSocket                     *socket;
	gint64                       end;

	conn = g_socket_listener_accept(user_data, NULL, NULL, NULL);
	g_assert_nonnull(conn);
	socket = g_socket_connection_get_socket(conn);
	end = g_get_monotonic_time() + 15 * G_TIME_SPAN_SECOND;

	g_socket_send(socket, start, sizeof(start) - 1, NULL, NULL);
	while (g_get_monotonic_time() < end &&
	       g_socket_send(socket, "x", 1, NULL, NULL) == 1)
		g_usleep(20000);
	return NULL;
}

/* A message that never ends does not hold up a stop. */
static void
test_redis_stop_mid_message(void)
{
	g_autoptr(GMainContext) context = g_main_context_new();
	GSocketListener        *listener = listen_on_server_path();
	PodRedisModule         *self = pod_redis_module_new();
	GError                 *error = NULL;
	WireEvents              events = { NULL, 0, 0 };
	GThread                *thread;
	gint64                  started;

	events.messages = g_string_new(NULL);
	g_signal_connect(self, "event-fired", G_CALLBACK(on_wire_event),
	                 &events);
	thread = g_thread_new("dripping", dripping_server_thread, listener);
	g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(self), context,
	                                     &error));
	g_assert_no_error(error);
	g_usleep(200000);

	started = g_get_monotonic_time();
	pod_event_source_stop(POD_EVENT_SOURCE(self));
	g_assert_cmpint(g_get_monotonic_time() - started, <,
	                5 * G_TIME_SPAN_SECOND);

	/* Stopping it is not losing it. */
	pod_test_drain(context, 100);
	g_assert_cmpuint(events.errors + events.lost, ==, 0);

	g_thread_join(thread);
	close_server_path(listener);
	g_string_free(events.messages, TRUE);
	g_object_unref(self);
}

/* A server that takes nothing: what is sent to it is given up in time. */
static void
test_redis_send_gives_up(void)
{
	g_autofree gchar  *text = g_strnfill(8 * 1024 * 1024, 'x');
	g_autoptr(GError)  error = NULL;
	const gchar       *args[2];
	GSocketConnection *ours;
	GSocket           *server;
	RedisConn         *conn;

	args[0] = "ECHO";
	args[1] = text;
	pod_test_socketpair(&ours, &server);
	conn = redis_conn_new(G_IO_STREAM(ours));
	conn->socket = g_object_ref(g_socket_connection_get_socket(ours));
	conn->send_timeout_ms = 200;
	g_assert_false(redis_send(conn, args, 2, &error));
	g_assert_error(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT);
	/* Half a command has gone, so there is no going on. */
	g_clear_error(&error);
	args[1] = "x";
	g_assert_false(redis_send(conn, args, 2, &error));
	g_assert_nonnull(error);

	redis_conn_free(conn);
	g_object_unref(ours);
	g_object_unref(server);
}

/* ------------------------------------------------------------------ */
/* TLS                                                                 */
/* ------------------------------------------------------------------ */

#ifdef HAVE_GNUTLS

/* A self-signed certificate for localhost and 127.0.0.1, with its key. */
static gchar *
make_certificate(void)
{
	gnutls_x509_privkey_t key;
	gnutls_x509_crt_t     crt;
	gnutls_datum_t        pem;
	GString              *text = g_string_new(NULL);
	guint8                ip[4] = { 127, 0, 0, 1 };
	time_t                now = time(NULL);

	g_assert_cmpint(gnutls_x509_privkey_init(&key), ==, 0);
	g_assert_cmpint(gnutls_x509_privkey_generate(key, GNUTLS_PK_ECDSA,
	    GNUTLS_CURVE_TO_BITS(GNUTLS_ECC_CURVE_SECP256R1), 0), ==, 0);

	g_assert_cmpint(gnutls_x509_crt_init(&crt), ==, 0);
	gnutls_x509_crt_set_version(crt, 3);
	gnutls_x509_crt_set_serial(crt, "\1", 1);
	gnutls_x509_crt_set_activation_time(crt, now - 3600);
	gnutls_x509_crt_set_expiration_time(crt, now + 3600);
	gnutls_x509_crt_set_dn_by_oid(crt, GNUTLS_OID_X520_COMMON_NAME, 0,
	                              "localhost", 9);
	gnutls_x509_crt_set_subject_alt_name(crt, GNUTLS_SAN_DNSNAME,
	                                     "localhost", 9,
	                                     GNUTLS_FSAN_APPEND);
	gnutls_x509_crt_set_subject_alt_name(crt, GNUTLS_SAN_IPADDRESS, ip, 4,
	                                     GNUTLS_FSAN_APPEND);
	gnutls_x509_crt_set_basic_constraints(crt, 1, -1);
	gnutls_x509_crt_set_key(crt, key);
	g_assert_cmpint(gnutls_x509_crt_sign2(crt, crt, key,
	                                      GNUTLS_DIG_SHA256, 0), ==, 0);

	g_assert_cmpint(gnutls_x509_crt_export2(crt, GNUTLS_X509_FMT_PEM,
	                                        &pem), ==, 0);
	g_string_append_len(text, (const gchar *)pem.data, pem.size);
	gnutls_free(pem.data);
	g_assert_cmpint(gnutls_x509_privkey_export2_pkcs8(key,
	    GNUTLS_X509_FMT_PEM, NULL, 0, &pem), ==, 0);
	g_string_append_len(text, (const gchar *)pem.data, pem.size);
	gnutls_free(pem.data);

	gnutls_x509_crt_deinit(crt);
	gnutls_x509_privkey_deinit(key);
	return g_string_free(text, FALSE);
}

/* Has the process trust @pem and nothing else, until trust(NULL). The
 * database reads its file again for each connection, so it stays. */
static void
trust(const gchar *pem)
{
	static gchar           *path = NULL;
	g_autoptr(GTlsDatabase) database = NULL;
	GError                 *error = NULL;
	gint                    fd;

	if (path != NULL)
		g_assert_cmpint(g_unlink(path), ==, 0);
	g_clear_pointer(&path, g_free);

	if (pem != NULL) {
		fd = g_file_open_tmp("pod-redis-XXXXXX.pem", &path, &error);
		g_assert_no_error(error);
		g_close(fd, NULL);
		g_file_set_contents(path, pem, -1, &error);
		g_assert_no_error(error);
		database = g_tls_file_database_new(path, &error);
		g_assert_no_error(error);
	}
	g_tls_backend_set_default_database(g_tls_backend_get_default(),
	                                   database);
}

/* A server for one client. What it gets over TLS is in @got; without a
 * certificate it speaks no TLS, and @got is what came over the wire. */
typedef struct {
	GIOStream       *stream;       /* owned; or */
	GSocketListener *listener;     /* one to accept from */
	gchar           *pem;          /* its certificate, or NULL */
	guint            clients;
	GString         *got;
	gboolean         secure;       /* a handshake was finished */
	gulong           late;         /* microseconds until one more message */
} TlsServer;

/* Answers what is complete in @line, a RESP command a line at a time. */
static void
tls_server_talk(TlsServer *server,
                GIOStream *stream)
{
	GInputStream  *in = g_io_stream_get_input_stream(stream);
	GOutputStream *out = g_io_stream_get_output_stream(stream);
	gchar          buffer[4096];
	gssize         n;

	while ((n = g_input_stream_read(in, buffer, sizeof(buffer) - 1, NULL,
	                                NULL)) > 0) {
		const gchar *answer = "+OK\r\n";

		buffer[n] = '\0';
		g_string_append_len(server->got, buffer, n);
		if (strstr(buffer, "SUBSCRIBE") != NULL)
			/* In one write: more than one message in a record. */
			answer = "*3\r\n$9\r\nsubscribe\r\n$4\r\nnews\r\n:1\r\n"
			         "*3\r\n$7\r\nmessage\r\n$4\r\nnews\r\n$2\r\nhi\r\n"
			         "*3\r\n$7\r\nmessage\r\n$4\r\nnews\r\n$3\r\ntwo\r\n";
		else if (strstr(buffer, "GET") != NULL)
			answer = "$5\r\nvalue\r\n";
		if (!g_output_stream_write_all(out, answer, strlen(answer),
		                               NULL, NULL, NULL))
			break;
		if (server->late > 0 && strstr(buffer, "SUBSCRIBE") != NULL) {
			answer = "*3\r\n$7\r\nmessage\r\n$4\r\nnews\r\n"
			         "$4\r\nlate\r\n";
			g_usleep(server->late);
			g_output_stream_write_all(out, answer, strlen(answer),
			                          NULL, NULL, NULL);
		}
	}
}

static gpointer
tls_server_thread(gpointer user_data)
{
	TlsServer *server = user_data;
	guint      i;

	for (i = 0; i < server->clients; i++) {
		g_autoptr(GIOStream) stream = NULL;
		g_autoptr(GIOStream) tls = NULL;

		if (server->listener != NULL) {
			stream = G_IO_STREAM(g_socket_listener_accept(
			    server->listener, NULL, NULL, NULL));
			g_assert_nonnull(stream);
		} else
			stream = g_object_ref(server->stream);

		if (server->pem == NULL)
			tls_server_talk(server, stream);
		else {
			g_autoptr(GTlsCertificate) certificate = NULL;
			GError                    *error = NULL;

			certificate = g_tls_certificate_new_from_pem(server->pem, -1,
			                                             &error);
			g_assert_no_error(error);
			tls = g_tls_server_connection_new(stream, certificate,
			                                  &error);
			g_assert_no_error(error);
			if (g_tls_connection_handshake(G_TLS_CONNECTION(tls), NULL,
			                               NULL)) {
				server->secure = TRUE;
				tls_server_talk(server, tls);
			}
			g_io_stream_close(tls, NULL, NULL);
		}
		g_io_stream_close(stream, NULL, NULL);
	}

	return NULL;
}

static PodRedisModule *
tls_client(void)
{
	return g_object_new(POD_TYPE_REDIS_MODULE, "host", "localhost",
	                    "password", "hunter2", "db-index", (guint)3,
	                    "use-tls", TRUE, NULL);
}

/* Opens a connection of @self to @server over a socketpair, whose thread
 * is @thread: joined by the caller once the connection is gone. */
static RedisConn *
tls_open(PodRedisModule  *self,
         TlsServer       *server,
         GThread        **thread,
         GError         **error)
{
	GSocketConnection *ours;
	GSocket           *theirs;
	RedisConn         *conn;

	pod_test_socketpair(&ours, &theirs);
	/* A test that goes wrong ends instead of hanging. */
	g_socket_set_timeout(g_socket_connection_get_socket(ours), 10);
	g_socket_set_timeout(theirs, 10);

	server->stream = g_object_new(G_TYPE_SOCKET_CONNECTION, "socket",
	                              theirs, NULL);
	g_object_unref(theirs);
	server->clients = 1;
	server->got = g_string_new(NULL);
	*thread = g_thread_new("tls-server", tls_server_thread, server);

	conn = redis_open(self, ours, error);
	if (conn == NULL)
		g_io_stream_close(G_IO_STREAM(ours), NULL, NULL);
	g_object_unref(ours);
	return conn;
}

/* A trusted certificate: everything goes over TLS, both ways. */
static void
test_redis_tls_trusted(void)
{
	g_autofree gchar     *pem = make_certificate();
	g_autoptr(GError)     error = NULL;
	g_autofree gchar     *value = NULL;
	static const gchar   *args[] = { "GET", "k" };
	PodRedisModule       *self = tls_client();
	TlsServer             server = { NULL };
	GThread              *thread;
	RedisConn            *conn;

	trust(pem);
	server.pem = pem;
	conn = tls_open(self, &server, &thread, &error);
	g_assert_no_error(error);
	g_assert_true(G_IS_TLS_CONNECTION(conn->stream));
	value = redis_command(conn, args, 2, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(value, ==, "value");
	redis_conn_free(conn);
	g_thread_join(thread);

	g_assert_true(server.secure);
	g_assert_cmpstr(server.got->str, ==,
	                "*2\r\n$4\r\nAUTH\r\n$7\r\nhunter2\r\n"
	                "*2\r\n$6\r\nSELECT\r\n$1\r\n3\r\n"
	                "*2\r\n$3\r\nGET\r\n$1\r\nk\r\n");
	g_string_free(server.got, TRUE);
	g_object_unref(server.stream);
	g_object_unref(self);
	trust(NULL);
}

/* No connection, and no password sent: a certificate nobody vouches for,
 * one for another host, and a server that speaks no TLS. */
static void
test_redis_tls_refused(void)
{
	g_autofree gchar *pem = make_certificate();
	g_autofree gchar *other = make_certificate();
	guint             i;

	for (i = 0; i < 3; i++) {
		g_autoptr(GError) error = NULL;
		PodRedisModule   *self = tls_client();
		TlsServer         server = { NULL };
		GThread          *thread;

		trust(i == 0 ? other : pem);
		if (i == 1)
			g_object_set(self, "host", "redis.example.com", NULL);
		server.pem = i == 2 ? NULL : pem;

		g_assert_null(tls_open(self, &server, &thread, &error));
		g_assert_nonnull(error);
		if (i < 2)
			g_assert_error(error, G_TLS_ERROR,
			               G_TLS_ERROR_BAD_CERTIFICATE);
		g_thread_join(thread);

		if (i < 2)
			g_assert_cmpuint(server.got->len, ==, 0);
		else {
			/* A TLS handshake record, and nothing of ours in it. */
			g_assert_cmpuint(server.got->len, >, 0);
			g_assert_cmpint(server.got->str[0], ==, 0x16);
			g_assert_null(g_strstr_len(server.got->str,
			                           (gssize)server.got->len, "AUTH"));
			g_assert_null(g_strstr_len(server.got->str,
			                           (gssize)server.got->len,
			                           "hunter2"));
		}

		g_string_free(server.got, TRUE);
		g_object_unref(server.stream);
		g_object_unref(self);
	}
	trust(NULL);
}

/* The subscriber reads on its thread what the handler asked for on this
 * one, two messages in one record included, and stops at once. */
static void
test_redis_tls_subscriber(void)
{
	g_autofree gchar        *pem = make_certificate();
	g_autoptr(GMainContext)  context = g_main_context_new();
	g_autoptr(GError)        error = NULL;
	PodRedisModule          *self = tls_client();
	TlsServer                server = { NULL };
	WireEvents               events = { NULL, 0, 0 };
	GThread                 *thread;

	trust(pem);
	server.pem = pem;
	events.messages = g_string_new(NULL);
	g_signal_connect(self, "event-fired", G_CALLBACK(on_wire_event),
	                 &events);

	self->sub_conn = tls_open(self, &server, &thread, &error);
	g_assert_no_error(error);
	self->main_context = g_main_context_ref(context);
	self->sub_cancel = g_cancellable_new();
	redis_conn_subscriber(self->sub_conn, self->sub_cancel);
	self->running = TRUE;
	self->sub_thread = g_thread_new("redis-sub", redis_sub_thread_func,
	                                self);

	g_assert_true(pod_event_handler_handle_event(
	    POD_EVENT_HANDLER(self), "subscribe", NULL,
	    pod_test_variant_owned(g_variant_new("(s)", "news")), NULL));
	wait_for_messages(context, &events, "news=hi;news=two;");

	pod_event_source_stop(POD_EVENT_SOURCE(self));
	g_thread_join(thread);
	g_assert_cmpuint(events.errors, ==, 0);
	g_assert_true(server.secure);

	g_string_free(events.messages, TRUE);
	g_string_free(server.got, TRUE);
	g_object_unref(server.stream);
	g_object_unref(self);
	trust(NULL);
}

/* A pod whose channel has nothing to say for longer than connecting may
 * take is still subscribed. */
static void
check_quiet_subscription(gboolean use_tls)
{
	g_autofree gchar       *pem = make_certificate();
	g_autoptr(GMainContext) context = g_main_context_new();
	PodRedisModule         *self = tls_client();
	TlsServer               server = { NULL };
	WireEvents              events = { NULL, 0, 0 };
	GError                 *error = NULL;
	GThread                *thread;

	trust(pem);
	server.pem = use_tls ? pem : NULL;
	server.listener = listen_on_server_path();
	server.clients = 1;
	server.got = g_string_new(NULL);
	server.late = 2500000;
	thread = g_thread_new("server", tls_server_thread, &server);

	events.messages = g_string_new(NULL);
	g_signal_connect(self, "event-fired", G_CALLBACK(on_wire_event),
	                 &events);
	g_object_set(self, "use-tls", use_tls, "connect-timeout-ms",
	             (guint)1000, NULL);
	self->subscribed_channels = g_list_append(NULL, g_strdup("news"));
	g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(self), context,
	                                     &error));
	g_assert_no_error(error);

	wait_for_messages(context, &events, "news=hi;news=two;news=late;");
	g_assert_cmpuint(events.errors + events.lost, ==, 0);

	pod_event_source_stop(POD_EVENT_SOURCE(self));
	g_thread_join(thread);
	close_server_path(server.listener);
	g_string_free(events.messages, TRUE);
	g_string_free(server.got, TRUE);
	g_object_unref(self);
	trust(NULL);
}

static void
test_redis_quiet_plain(void)
{
	check_quiet_subscription(FALSE);
}

static void
test_redis_quiet_tls(void)
{
	check_quiet_subscription(TRUE);
}

/* The same by address: an action and the event source, each on its own
 * connection to a listener on loopback. */
static void
test_redis_tls_loopback(void)
{
	g_autofree gchar          *pem = make_certificate();
	g_autoptr(GMainContext)    context = g_main_context_new();
	g_autoptr(GSocketListener) listener = g_socket_listener_new();
	g_autoptr(GSocketAddress)  address = NULL;
	g_autoptr(GSocketAddress)  bound = NULL;
	g_autoptr(GVariant)        result = NULL;
	GError                    *error = NULL;
	PodRedisModule            *self = tls_client();
	TlsServer                  server = { NULL };
	WireEvents                 events = { NULL, 0, 0 };
	GThread                   *thread;
	const gchar               *value = NULL;

	if (g_getenv("POD_TEST_INTEGRATION") == NULL) {
		g_test_skip("opens a port on loopback: POD_TEST_INTEGRATION=1");
		g_object_unref(self);
		return;
	}

	address = g_inet_socket_address_new_from_string("127.0.0.1", 0);
	g_socket_listener_add_address(listener, address, G_SOCKET_TYPE_STREAM,
	                              G_SOCKET_PROTOCOL_TCP, NULL, &bound,
	                              &error);
	g_assert_no_error(error);

	trust(pem);
	server.pem = pem;
	server.listener = listener;
	server.clients = 2;
	server.got = g_string_new(NULL);
	thread = g_thread_new("tls-server", tls_server_thread, &server);

	g_object_set(self, "host", "127.0.0.1", "port",
	             (guint)g_inet_socket_address_get_port(
	                 G_INET_SOCKET_ADDRESS(bound)), NULL);
	events.messages = g_string_new(NULL);
	g_signal_connect(self, "event-fired", G_CALLBACK(on_wire_event),
	                 &events);

	g_assert_true(pod_event_handler_handle_event(
	    POD_EVENT_HANDLER(self), "get", NULL,
	    pod_test_variant_owned(g_variant_new("(s)", "k")), &result));
	if (g_variant_is_floating(result))
		g_variant_ref_sink(result);
	g_assert_true(g_variant_lookup(result, "value", "&s", &value));
	g_assert_cmpstr(value, ==, "value");

	/* Asked for before there is a connection. */
	self->subscribed_channels = g_list_append(NULL, g_strdup("news"));
	g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(self), context,
	                                     &error));
	g_assert_no_error(error);
	wait_for_messages(context, &events, "news=hi;news=two;");
	pod_event_source_stop(POD_EVENT_SOURCE(self));
	g_thread_join(thread);

	/* Untrusted, neither opens. */
	{
		g_autofree gchar *other = make_certificate();

		g_string_truncate(server.got, 0);
		trust(other);
		server.clients = 1;
		thread = g_thread_new("tls-server", tls_server_thread, &server);
		g_assert_false(pod_event_source_start(POD_EVENT_SOURCE(self),
		                                      context, &error));
		g_assert_error(error, G_TLS_ERROR, G_TLS_ERROR_BAD_CERTIFICATE);
		g_clear_error(&error);
		g_thread_join(thread);
		g_assert_cmpuint(server.got->len, ==, 0);
	}

	g_string_free(events.messages, TRUE);
	g_string_free(server.got, TRUE);
	g_object_unref(self);
	trust(NULL);
}

#endif /* HAVE_GNUTLS */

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

#ifdef HAVE_GNUTLS
	g_test_add_func("/redis/tls/trusted", test_redis_tls_trusted);
	g_test_add_func("/redis/tls/refused", test_redis_tls_refused);
	g_test_add_func("/redis/tls/subscriber", test_redis_tls_subscriber);
	g_test_add_func("/redis/tls/loopback", test_redis_tls_loopback);
	g_test_add_func("/redis/quiet/plain", test_redis_quiet_plain);
	g_test_add_func("/redis/quiet/tls", test_redis_quiet_tls);
#endif
	g_test_add_func("/redis/wire/stop-mid-message",
	                test_redis_stop_mid_message);
	g_test_add_func("/redis/wire/send-gives-up", test_redis_send_gives_up);
	g_test_add_func("/redis/wire/replies", test_redis_wire_replies);
	g_test_add_func("/redis/wire/bad-replies", test_redis_wire_bad_replies);
	g_test_add_func("/redis/wire/depth", test_redis_wire_depth);
	g_test_add_func("/redis/wire/sizes", test_redis_wire_sizes);
	g_test_add_func("/redis/wire/published", test_redis_wire_published);
	g_test_add_func("/redis/instance/keeps-ctor-target",
	                test_instance_keeps_ctor_target);
	g_test_add_func("/redis/instance/different-servers",
	                test_instances_target_different_servers);
	g_test_add_func("/redis/instance/inherits-config",
	                test_instance_inherits_module_config);

	return g_test_run();
}
