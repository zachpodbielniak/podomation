/*
 * test-webhook-module.c - Unit tests for PodWebhookModule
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
#include "../modules/webhook/pod-webhook-module.c"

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
test_webhook_module_type_registration(void)
{
	GType type;

	type = pod_webhook_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodWebhookModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_IS_WEBHOOK_MODULE type macro works                        */
/* ------------------------------------------------------------------ */

static void
test_webhook_module_type_macro(void)
{
	PodWebhookModule *m;

	m = g_object_new(POD_TYPE_WEBHOOK_MODULE, NULL);
	g_assert_true(POD_IS_WEBHOOK_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_webhook_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_WEBHOOK_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "webhook"                                    */
/* ------------------------------------------------------------------ */

static void
test_webhook_module_get_name(void)
{
	PodWebhookModule *m;
	const gchar *name;

	m = g_object_new(POD_TYPE_WEBHOOK_MODULE, NULL);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "webhook");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL, non-empty string            */
/* ------------------------------------------------------------------ */

static void
test_webhook_module_get_description(void)
{
	PodWebhookModule *m;
	const gchar *desc;

	m = g_object_new(POD_TYPE_WEBHOOK_MODULE, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported handlers include "post"                             */
/* ------------------------------------------------------------------ */

static void
test_webhook_module_supported_handlers(void)
{
	PodWebhookModule *m;
	const gchar *const *handlers;

	m = g_object_new(POD_TYPE_WEBHOOK_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	g_assert_true(strv_contains(handlers, "post"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count == 1                                            */
/* ------------------------------------------------------------------ */

static void
test_webhook_module_handler_count(void)
{
	PodWebhookModule *m;
	const gchar *const *handlers;

	m = g_object_new(POD_TYPE_WEBHOOK_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));

	g_assert_cmpuint(strv_count(handlers), ==, 1);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL string with key sections            */
/* ------------------------------------------------------------------ */

static void
test_webhook_module_help_text(void)
{
	PodWebhookModule *m;
	const gchar *help;

	m = g_object_new(POD_TYPE_WEBHOOK_MODULE, NULL);
	help = pod_module_get_help(POD_MODULE(m));

	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);
	g_assert_true(strstr(help, "CONFIG") != NULL);
	g_assert_true(strstr(help, "HANDLERS") != NULL);
	g_assert_true(strstr(help, "EXAMPLES") != NULL);
	g_assert_true(strstr(help, "NOTES") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL string with module name   */
/* ------------------------------------------------------------------ */

static void
test_webhook_module_config_example(void)
{
	PodWebhookModule *m;
	const gchar *cfg;

	m = g_object_new(POD_TYPE_WEBHOOK_MODULE, NULL);
	cfg = pod_module_get_config_example(POD_MODULE(m));

	g_assert_nonnull(cfg);
	g_assert_true(strstr(cfg, "webhook:") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_webhook_module_activate(void)
{
	PodWebhookModule *m;

	m = g_object_new(POD_TYPE_WEBHOOK_MODULE, NULL);

	g_assert_true(pod_module_activate(POD_MODULE(m)));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_webhook_module_unref(void)
{
	PodWebhookModule *m;

	m = g_object_new(POD_TYPE_WEBHOOK_MODULE, NULL);
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler returns FALSE and warns                       */
/* ------------------------------------------------------------------ */

static void
test_webhook_module_unknown_handler(void)
{
	PodWebhookModule *m;
	gboolean ret;

	m = g_object_new(POD_TYPE_WEBHOOK_MODULE, NULL);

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
test_webhook_module_multiple_instances(void)
{
	PodWebhookModule *a, *b;

	a = g_object_new(POD_TYPE_WEBHOOK_MODULE, NULL);
	b = g_object_new(POD_TYPE_WEBHOOK_MODULE, NULL);

	g_assert_true(G_OBJECT(a) != G_OBJECT(b));
	g_assert_true(POD_IS_WEBHOOK_MODULE(a));
	g_assert_true(POD_IS_WEBHOOK_MODULE(b));

	g_object_unref(a);
	g_object_unref(b);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_webhook_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_webhook_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for post — url (required)                      */
/* ------------------------------------------------------------------ */

static void
test_webhook_module_handler_params_post(void)
{
	PodWebhookModule *m;
	const PodHandlerParamInfo *params;
	guint n;

	m = g_object_new(POD_TYPE_WEBHOOK_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "post", &n);

	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "url");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for unknown handler returns NULL, n_params = 0 */
/* ------------------------------------------------------------------ */

static void
test_webhook_module_handler_params_unknown(void)
{
	PodWebhookModule *m;
	const PodHandlerParamInfo *params;
	guint n = 99;

	m = g_object_new(POD_TYPE_WEBHOOK_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "no_such_handler", &n);

	g_assert_null(params);
	g_assert_cmpuint(n, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* Test: the answer is as long as it is, wherever its bytes end        */
/* ------------------------------------------------------------------ */

static void
test_webhook_module_result(void)
{
	static const struct {
		const gchar *data;
		gsize        length;
		const gchar *text;
	} bodies[] = {
		{ "accepted, and what follows it in memory", 8, "accepted" },
		{ "a\0b", 3, "a\357\277\275b" },
		{ "\377ok", 3, "\357\277\275ok" },
		{ "", 0, "" }
	};
	guint i;

	for (i = 0; i <= G_N_ELEMENTS(bodies); i++) {
		g_autoptr(GBytes)   body = NULL;
		g_autoptr(GVariant) result = NULL;
		const gchar        *text = NULL;
		const gchar        *expected = "";
		guint               status = 0;

		/* The last time round there is none at all. */
		if (i < G_N_ELEMENTS(bodies)) {
			body = g_bytes_new_static(bodies[i].data, bodies[i].length);
			expected = bodies[i].text;
		}

		result = g_variant_ref_sink(
		    webhook_result(202, "https://example.com/hook", body));
		g_assert_true(g_variant_lookup(result, "status_code", "u", &status));
		g_assert_cmpuint(status, ==, 202);
		g_assert_true(g_variant_lookup(result, "response_body", "&s", &text));
		g_assert_cmpstr(text, ==, expected);
	}
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/webhook-module/type-registration",
	                test_webhook_module_type_registration);
	g_test_add_func("/webhook-module/type-macro",
	                test_webhook_module_type_macro);
	g_test_add_func("/webhook-module/register",
	                test_webhook_module_register);
	g_test_add_func("/webhook-module/get-name",
	                test_webhook_module_get_name);
	g_test_add_func("/webhook-module/get-description",
	                test_webhook_module_get_description);
	g_test_add_func("/webhook-module/supported-handlers",
	                test_webhook_module_supported_handlers);
	g_test_add_func("/webhook-module/handler-count",
	                test_webhook_module_handler_count);
	g_test_add_func("/webhook-module/help-text",
	                test_webhook_module_help_text);
	g_test_add_func("/webhook-module/config-example",
	                test_webhook_module_config_example);
	g_test_add_func("/webhook-module/activate",
	                test_webhook_module_activate);
	g_test_add_func("/webhook-module/unref",
	                test_webhook_module_unref);
	g_test_add_func("/webhook-module/unknown-handler",
	                test_webhook_module_unknown_handler);
	g_test_add_func("/webhook-module/multiple-instances",
	                test_webhook_module_multiple_instances);
	g_test_add_func("/webhook-module/parent-type",
	                test_webhook_module_parent_type);
	g_test_add_func("/webhook-module/handler-params/post",
	                test_webhook_module_handler_params_post);
	g_test_add_func("/webhook-module/result", test_webhook_module_result);
	g_test_add_func("/webhook-module/handler-params/unknown",
	                test_webhook_module_handler_params_unknown);

	return g_test_run();
}
