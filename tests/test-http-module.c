/*
 * test-http-module.c - Unit tests for PodHttpModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <glib/gstdio.h>
#include <string.h>

/*
 * Include the module sources directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "pod-test-quiet.h"
#include "pod-test-loopback.h"

#include "../modules/http/pod-http-source.c"
#include "../modules/http/pod-http-handler.c"
#include "../modules/http/pod-http-module.c"

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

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
test_http_module_type_registration(void)
{
	GType type;

	type = pod_http_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodHttpModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_TYPE_HTTP_MODULE macro matches get_type()                  */
/* ------------------------------------------------------------------ */

static void
test_http_module_type_macro(void)
{
	g_assert_true(POD_TYPE_HTTP_MODULE == pod_http_module_get_type());
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_http_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_HTTP_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "http"                                       */
/* ------------------------------------------------------------------ */

static void
test_http_module_get_name(void)
{
	PodHttpModule *m;
	const gchar *name;

	m = pod_http_module_new(8080);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "http");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL non-empty string             */
/* ------------------------------------------------------------------ */

static void
test_http_module_get_description(void)
{
	PodHttpModule *m;
	const gchar *desc;

	m = pod_http_module_new(8080);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events include all 7 HTTP method events             */
/* ------------------------------------------------------------------ */

static void
test_http_module_supported_events(void)
{
	PodHttpModule *m;
	const gchar *const *events;

	m = pod_http_module_new(8080);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	g_assert_nonnull(events);
	g_assert_true(strv_contains(events, "on_get"));
	g_assert_true(strv_contains(events, "on_post"));
	g_assert_true(strv_contains(events, "on_put"));
	g_assert_true(strv_contains(events, "on_delete"));
	g_assert_true(strv_contains(events, "on_patch"));
	g_assert_true(strv_contains(events, "on_head"));
	g_assert_true(strv_contains(events, "on_options"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count is exactly 7                           */
/* ------------------------------------------------------------------ */

static void
test_http_module_supported_events_count(void)
{
	PodHttpModule *m;
	const gchar *const *events;

	m = pod_http_module_new(8080);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	g_assert_cmpuint(strv_count(events), ==, 7);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported handlers include serve_text, serve_file,            */
/*       serve_directory                                               */
/* ------------------------------------------------------------------ */

static void
test_http_module_supported_handlers(void)
{
	PodHttpModule *m;
	const gchar *const *handlers;

	m = pod_http_module_new(8080);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));

	g_assert_nonnull(handlers);
	g_assert_true(strv_contains(handlers, "serve_text"));
	g_assert_true(strv_contains(handlers, "serve_file"));
	g_assert_true(strv_contains(handlers, "serve_directory"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count is exactly 3                                    */
/* ------------------------------------------------------------------ */

static void
test_http_module_handler_count(void)
{
	PodHttpModule *m;
	const gchar *const *handlers;

	m = pod_http_module_new(8080);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));

	g_assert_cmpuint(strv_count(handlers), ==, 3);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_HTTP_REQUEST             */
/* ------------------------------------------------------------------ */

static void
test_http_module_event_kind(void)
{
	PodHttpModule *m;
	PodEventKind kind;

	m = pod_http_module_new(8080);
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_HTTP_REQUEST);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: port property matches constructor argument                    */
/* ------------------------------------------------------------------ */

static void
test_http_module_property_port(void)
{
	PodHttpModule *m;
	guint val = 0;

	m = pod_http_module_new(9090);

	g_object_get(m, "port", &val, NULL);
	g_assert_cmpuint(val, ==, 9090);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: bind-address property defaults to "0.0.0.0"                   */
/* ------------------------------------------------------------------ */

static void
test_http_module_property_bind_address(void)
{
	PodHttpModule *m;
	gchar *val = NULL;

	m = pod_http_module_new(8080);

	g_object_get(m, "bind-address", &val, NULL);
	g_assert_cmpstr(val, ==, "0.0.0.0");

	g_free(val);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL string with key sections            */
/* ------------------------------------------------------------------ */

static void
test_http_module_help_text(void)
{
	PodHttpModule *m;
	const gchar *help;

	m = pod_http_module_new(8080);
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
test_http_module_config_example(void)
{
	PodHttpModule *m;
	const gchar *cfg;

	m = pod_http_module_new(8080);
	cfg = pod_module_get_config_example(POD_MODULE(m));

	g_assert_nonnull(cfg);
	g_assert_true(strstr(cfg, "http:") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_http_module_activate(void)
{
	PodHttpModule *m;
	gboolean result;

	m = pod_http_module_new(8080);
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                          */
/* ------------------------------------------------------------------ */

static void
test_http_module_unref(void)
{
	PodHttpModule *m;

	m = pod_http_module_new(8080);
	g_assert_nonnull(m);

	/* Immediately unref -- should not crash */
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler returns FALSE                                 */
/* ------------------------------------------------------------------ */

static void
test_http_module_unknown_handler(void)
{
	PodHttpModule *m;
	gboolean ret;

	m = pod_http_module_new(8080);

	ret = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "nonexistent", NULL, NULL, NULL);

	g_assert_false(ret);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_http_module_multiple_instances(void)
{
	PodHttpModule *a;
	PodHttpModule *b;

	a = pod_http_module_new(8080);
	b = pod_http_module_new(8081);

	g_assert_nonnull(a);
	g_assert_nonnull(b);
	g_assert_true((gpointer)a != (gpointer)b);
	g_assert_true(G_OBJECT_TYPE(a) == G_OBJECT_TYPE(b));

	g_object_unref(a);
	g_object_unref(b);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_http_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_http_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for serve_text — 2 optional params             */
/* ------------------------------------------------------------------ */

static void
test_http_module_handler_params_serve_text(void)
{
	PodHttpModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = pod_http_module_new(8080);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "serve_text", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 2);
	g_assert_cmpstr(params[0].name, ==, "text");
	g_assert_false(params[0].required);
	g_assert_cmpstr(params[1].name, ==, "content_type");
	g_assert_false(params[1].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for serve_file — 1 required param              */
/* ------------------------------------------------------------------ */

static void
test_http_module_handler_params_serve_file(void)
{
	PodHttpModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = pod_http_module_new(8080);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "serve_file", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "path");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for serve_directory — 1 required param         */
/* ------------------------------------------------------------------ */

static void
test_http_module_handler_params_serve_directory(void)
{
	PodHttpModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = pod_http_module_new(8080);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "serve_directory", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "path");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for unknown handler yields NULL / count=0      */
/* ------------------------------------------------------------------ */

static void
test_http_module_handler_params_unknown(void)
{
	PodHttpModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = pod_http_module_new(8080);
	n_params = 999;
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "nonexistent_handler", &n_params);

	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */


/* ------------------------------------------------------------------ */
/* Per-pod instances                                                   */
/*                                                                     */
/* Each pod must carry its own configuration. The module did not        */
/* override create_instance, so the base class default discarded the    */
/* constructor argument -- every pod shared one value for the whole     */
/* runtime, and two pods could not use different ones.                  */
/* ------------------------------------------------------------------ */

static void
test_instance_keeps_ctor_arg(void)
{
    PodHttpModule    *tmpl;
    PodModule *inst;
    GPtrArray *args;
    guint      val = 0;

    tmpl = pod_http_module_new(8080);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("8081"));

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_assert_nonnull(inst);

    g_object_get(inst, "port", &val, NULL);
    g_assert_cmpuint(val, ==, 8081);

    g_ptr_array_unref(args);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

static void
test_instances_are_independent(void)
{
    PodHttpModule    *tmpl;
    PodModule *a;
    PodModule *b;
    GPtrArray *args;
    guint      va = 0;
    guint      vb = 0;

    tmpl = pod_http_module_new(8080);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("8081"));
    a = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("8082"));
    b = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    g_object_get(a, "port", &va, NULL);
    g_object_get(b, "port", &vb, NULL);

    g_assert_cmpuint(va, ==, 8081);
    g_assert_cmpuint(vb, ==, 8082);
    g_assert_true(a != b);

    g_object_unref(a);
    g_object_unref(b);
    g_object_unref(tmpl);
}

/* ------------------------------------------------------------------ */
/* Both marshallings reach the handler                                 */
/*                                                                     */
/* The DSL sends a positional tuple for both call forms; a C caller     */
/* sends an a{sv}. This handler read only the a{sv} -- with             */
/* g_variant_lookup_value(), which asserts its argument is a            */
/* dictionary, so a DSL call also took a GLib CRITICAL on the way to    */
/* serving an empty body.                                               */
/* ------------------------------------------------------------------ */

/*
 * Runs @handler_name and returns the response body, or NULL. The
 * bracket is there because a refusal is supposed to log.
 */
static gchar *
http_serve_and_dup_body(const gchar *handler_name,
                        GVariant    *params,
                        gchar      **out_content_type)
{
    PodHttpModule *m;
    GVariant      *result = NULL;
    PodTestQuiet   quiet;
    gchar         *log;
    gchar         *body = NULL;

    m = g_object_new(POD_TYPE_HTTP_MODULE, NULL);

    pod_test_quiet_begin(&quiet);
    pod_event_handler_handle_event(POD_EVENT_HANDLER(m), handler_name,
                                   NULL, params, &result);
    log = pod_test_quiet_end(&quiet);
    g_free(log);

    if (result != NULL)
    {
        const gchar *v = NULL;

        if (g_variant_lookup(result, "body", "&s", &v))
            body = g_strdup(v);

        if (out_content_type != NULL)
        {
            const gchar *ct = NULL;

            if (g_variant_lookup(result, "content-type", "&s", &ct))
                *out_content_type = g_strdup(ct);
        }

        g_variant_unref(result);
    }

    g_variant_unref(params);
    g_object_unref(m);

    return body;
}

static void
test_http_module_positional_serve_text(void)
{
    gchar *body;
    gchar *ct = NULL;

    /* The tuple the DSL builds, in declared order. */
    body = http_serve_and_dup_body(
        "serve_text",
        g_variant_ref_sink(g_variant_new("(ss)", "hello", "text/html")),
        &ct);

    g_assert_cmpstr(body, ==, "hello");
    g_assert_cmpstr(ct, ==, "text/html");

    g_free(body);
    g_free(ct);
}

static void
test_http_module_kwargs_serve_text(void)
{
    GVariantBuilder b;
    gchar          *body;
    gchar          *ct = NULL;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "text",
                          g_variant_new_string("hello"));
    /*
     * Spelled the way the handler declares it. The old reader looked up
     * "content-type", so this arrived as text/plain.
     */
    g_variant_builder_add(&b, "{sv}", "content_type",
                          g_variant_new_string("text/html"));

    body = http_serve_and_dup_body(
        "serve_text",
        g_variant_ref_sink(g_variant_builder_end(&b)),
        &ct);

    g_assert_cmpstr(body, ==, "hello");
    g_assert_cmpstr(ct, ==, "text/html");

    g_free(body);
    g_free(ct);
}

/*
 * An omitted optional must still fall back, and the DSL spells "omitted"
 * as an empty string.
 */
static void
test_http_module_padding_keeps_default_content_type(void)
{
    gchar *body;
    gchar *ct = NULL;

    body = http_serve_and_dup_body(
        "serve_text",
        g_variant_ref_sink(g_variant_new("(ss)", "hello", "")),
        &ct);

    g_assert_cmpstr(body, ==, "hello");
    g_assert_cmpstr(ct, ==, "text/plain");

    g_free(body);
    g_free(ct);
}

static void
test_http_module_positional_serve_file(void)
{
    gchar *body;
    gchar *path;
    GError *error = NULL;

    path = g_build_filename(g_get_tmp_dir(), "pod-http-serve-file.txt", NULL);
    g_assert_true(g_file_set_contents(path, "from disk", -1, &error));
    g_assert_no_error(error);

    body = http_serve_and_dup_body(
        "serve_file",
        g_variant_ref_sink(g_variant_new("(s)", path)),
        NULL);

    g_assert_cmpstr(body, ==, "from disk");

    g_unlink(path);
    g_free(path);
    g_free(body);
}

/* ------------------------------------------------------------------ */
/* bind_address and the start context (VENTURE #891, #896)             */
/* ------------------------------------------------------------------ */

/*
 * A bind_address that is not an IP address is refused at start, before
 * anything is bound. It used to be ignored along with every other
 * bind_address: the listener answered on every interface.
 */
static void
test_http_bind_address_not_an_ip(void)
{
	PodHttpModule *m;
	GError        *error = NULL;

	/* Port 1: an old build that ignored the address could not bind it
	 * unprivileged either, so this test never leaves a listener. */
	m = pod_http_module_new(1);
	g_object_set(m, "bind-address", "not-an-ip", NULL);

	/* No auth_user: it says so. */
	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
	                      "*no auth_user configured*");
	g_assert_false(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
	g_test_assert_expected_messages();
	g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_clear_error(&error);

	pod_event_source_stop(POD_EVENT_SOURCE(m));
	g_object_unref(m);
}

static void
on_http_fired(PodEventSource *source,
              const gchar    *event_name,
              GVariant       *event_data,
              gpointer        user_data)
{
	gboolean *fired = user_data;

	(void)source;
	(void)event_name;
	(void)event_data;
	*fired = TRUE;
}

/*
 * Started with bind_address 127.0.0.1 on a context that is named and not
 * pushed: every listening socket is on 127.0.0.1 (not the wildcard), and
 * a request is accepted and answered while only that context runs.
 */
static void
test_http_listens_where_and_how_it_is_told(void)
{
	PodHttpModule         *m;
	GMainContext          *ctx;
	GSList                *listeners;
	GSList                *l;
	PodTestLoopbackClient  client;
	GThread               *thread;
	GError                *error = NULL;
	gboolean               fired = FALSE;
	guint16                port;
	const gchar            request[] = "GET /hook HTTP/1.0\r\n\r\n";

	if (g_getenv("POD_TEST_INTEGRATION") == NULL)
	{
		g_test_skip("loopback listener: set POD_TEST_INTEGRATION=1");
		return;
	}

	port = pod_test_loopback_free_port();
	m = pod_http_module_new(port);
	g_object_set(m, "bind-address", "127.0.0.1", NULL);
	g_signal_connect(m, "event-fired", G_CALLBACK(on_http_fired), &fired);

	ctx = g_main_context_new();
	g_assert_true(g_main_context_get_thread_default() == NULL);
	/* No auth_user: it says so. */
	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
	                      "*no auth_user configured*");
	g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), ctx, &error));
	g_test_assert_expected_messages();
	g_assert_no_error(error);

	listeners = soup_server_get_listeners(m->server);
	g_assert_nonnull(listeners);
	for (l = listeners; l != NULL; l = l->next)
	{
		GSocketAddress *local;
		gchar          *host;

		local = g_socket_get_local_address(G_SOCKET(l->data), &error);
		g_assert_no_error(error);
		host = g_inet_address_to_string(
			g_inet_socket_address_get_address(G_INET_SOCKET_ADDRESS(local)));
		g_assert_cmpstr(host, ==, "127.0.0.1");
		g_free(host);
		g_object_unref(local);
	}
	g_slist_free(listeners);

	thread = pod_test_loopback_client_start(&client, port, request,
	                                        strlen(request));
	g_assert_true(pod_test_loopback_iterate_until(ctx, &fired, 5000));
	g_thread_join(thread);
	g_assert_true(client.connected);
	g_assert_true(g_str_has_prefix(client.reply->str, "HTTP/1.0 200"));
	pod_test_loopback_client_clear(&client);

	pod_event_source_stop(POD_EVENT_SOURCE(m));
	g_object_unref(m);
	while (g_main_context_iteration(ctx, FALSE))
		;
	g_main_context_unref(ctx);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/http-module/type-registration",
	                test_http_module_type_registration);
	g_test_add_func("/http-module/type-macro",
	                test_http_module_type_macro);
	g_test_add_func("/http-module/register",
	                test_http_module_register);
	g_test_add_func("/http-module/get-name",
	                test_http_module_get_name);
	g_test_add_func("/http-module/get-description",
	                test_http_module_get_description);
	g_test_add_func("/http-module/supported-events",
	                test_http_module_supported_events);
	g_test_add_func("/http-module/supported-events-count",
	                test_http_module_supported_events_count);
	g_test_add_func("/http-module/supported-handlers",
	                test_http_module_supported_handlers);
	g_test_add_func("/http-module/handler-count",
	                test_http_module_handler_count);
	g_test_add_func("/http-module/event-kind",
	                test_http_module_event_kind);
	g_test_add_func("/http-module/property-port",
	                test_http_module_property_port);
	g_test_add_func("/http-module/property-bind-address",
	                test_http_module_property_bind_address);
	g_test_add_func("/http-module/help-text",
	                test_http_module_help_text);
	g_test_add_func("/http-module/config-example",
	                test_http_module_config_example);
	g_test_add_func("/http-module/activate",
	                test_http_module_activate);
	g_test_add_func("/http-module/unref",
	                test_http_module_unref);
	g_test_add_func("/http-module/unknown-handler",
	                test_http_module_unknown_handler);
	g_test_add_func("/http-module/multiple-instances",
	                test_http_module_multiple_instances);
	g_test_add_func("/http-module/parent-type",
	                test_http_module_parent_type);
	g_test_add_func("/http-module/handler-params/serve-text",
	                test_http_module_handler_params_serve_text);
	g_test_add_func("/http-module/handler-params/serve-file",
	                test_http_module_handler_params_serve_file);
	g_test_add_func("/http-module/handler-params/serve-directory",
	                test_http_module_handler_params_serve_directory);
	g_test_add_func("/http-module/handler-params/unknown",
	                test_http_module_handler_params_unknown);

	g_test_add_func("/http-module/bind-address-not-an-ip",
	                test_http_bind_address_not_an_ip);
	g_test_add_func("/http-module/listens-where-and-how-it-is-told",
	                test_http_listens_where_and_how_it_is_told);
	g_test_add_func("/http-module/positional-serve-text",
	                test_http_module_positional_serve_text);
	g_test_add_func("/http-module/kwargs-serve-text",
	                test_http_module_kwargs_serve_text);
	g_test_add_func("/http-module/padding-keeps-default-content-type",
	                test_http_module_padding_keeps_default_content_type);
	g_test_add_func("/http-module/positional-serve-file",
	                test_http_module_positional_serve_file);
	g_test_add_func("/http/instance/keeps-ctor-arg",
	                test_instance_keeps_ctor_arg);
	g_test_add_func("/http/instance/independent",
	                test_instances_are_independent);

	return g_test_run();
}
