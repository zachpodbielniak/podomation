/*
 * test-json-module.c - Unit tests for PodJsonModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

#include "pod-test-cpu.h"
#include "pod-test-quiet.h"

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/json/pod-json-module.c"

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
test_json_module_type_registration(void)
{
	GType type;

	type = pod_json_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodJsonModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_TYPE_JSON_MODULE macro matches get_type()                  */
/* ------------------------------------------------------------------ */

static void
test_json_module_type_macro(void)
{
	g_assert_true(POD_TYPE_JSON_MODULE == pod_json_module_get_type());
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_json_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_JSON_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "json"                                       */
/* ------------------------------------------------------------------ */

static void
test_json_module_get_name(void)
{
	PodJsonModule *m;
	const gchar *name;

	m = g_object_new(POD_TYPE_JSON_MODULE, NULL);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "json");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL non-empty string             */
/* ------------------------------------------------------------------ */

static void
test_json_module_get_description(void)
{
	PodJsonModule *m;
	const gchar *desc;

	m = g_object_new(POD_TYPE_JSON_MODULE, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported handlers include all 5 expected handlers            */
/* ------------------------------------------------------------------ */

static void
test_json_module_supported_handlers(void)
{
	PodJsonModule *m;
	const gchar *const *handlers;

	m = g_object_new(POD_TYPE_JSON_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));

	g_assert_nonnull(handlers);
	g_assert_true(strv_contains(handlers, "parse"));
	g_assert_true(strv_contains(handlers, "extract"));
	g_assert_true(strv_contains(handlers, "stringify"));
	g_assert_true(strv_contains(handlers, "keys"));
	g_assert_true(strv_contains(handlers, "length"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count is exactly 5                                    */
/* ------------------------------------------------------------------ */

static void
test_json_module_handler_count(void)
{
	PodJsonModule *m;
	const gchar *const *handlers;

	m = g_object_new(POD_TYPE_JSON_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));

	g_assert_cmpuint(strv_count(handlers), ==, 5);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL string with key sections            */
/* ------------------------------------------------------------------ */

static void
test_json_module_help_text(void)
{
	PodJsonModule *m;
	const gchar *help;

	m = g_object_new(POD_TYPE_JSON_MODULE, NULL);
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
test_json_module_config_example(void)
{
	PodJsonModule *m;
	const gchar *cfg;

	m = g_object_new(POD_TYPE_JSON_MODULE, NULL);
	cfg = pod_module_get_config_example(POD_MODULE(m));

	g_assert_nonnull(cfg);
	g_assert_true(strstr(cfg, "json:") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_json_module_activate(void)
{
	PodJsonModule *m;
	gboolean result;

	m = g_object_new(POD_TYPE_JSON_MODULE, NULL);
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                          */
/* ------------------------------------------------------------------ */

static void
test_json_module_unref(void)
{
	PodJsonModule *m;

	m = g_object_new(POD_TYPE_JSON_MODULE, NULL);
	g_assert_nonnull(m);

	/* Immediately unref -- should not crash */
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler returns FALSE                                 */
/* ------------------------------------------------------------------ */

static void
test_json_module_unknown_handler(void)
{
	PodJsonModule *m;
	gboolean ret;

	m = g_object_new(POD_TYPE_JSON_MODULE, NULL);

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
test_json_module_multiple_instances(void)
{
	PodJsonModule *a;
	PodJsonModule *b;

	a = g_object_new(POD_TYPE_JSON_MODULE, NULL);
	b = g_object_new(POD_TYPE_JSON_MODULE, NULL);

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
test_json_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_json_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for parse — 1 required param                   */
/* ------------------------------------------------------------------ */

static void
test_json_module_handler_params_parse(void)
{
	PodJsonModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_JSON_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "parse", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "json_string");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for extract — 2 required params                */
/* ------------------------------------------------------------------ */

static void
test_json_module_handler_params_extract(void)
{
	PodJsonModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_JSON_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "extract", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 2);
	g_assert_cmpstr(params[0].name, ==, "json_string");
	g_assert_true(params[0].required);
	g_assert_cmpstr(params[1].name, ==, "path");
	g_assert_true(params[1].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for stringify — 1 required param               */
/* ------------------------------------------------------------------ */

static void
test_json_module_handler_params_stringify(void)
{
	PodJsonModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_JSON_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "stringify", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "json_string");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for keys — 1 required param                    */
/* ------------------------------------------------------------------ */

static void
test_json_module_handler_params_keys(void)
{
	PodJsonModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_JSON_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "keys", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "json_string");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for length — 1 required param                  */
/* ------------------------------------------------------------------ */

static void
test_json_module_handler_params_length(void)
{
	PodJsonModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_JSON_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "length", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "json_string");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for unknown handler yields NULL / count=0      */
/* ------------------------------------------------------------------ */

static void
test_json_module_handler_params_unknown(void)
{
	PodJsonModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_JSON_MODULE, NULL);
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
/* Test: a number is the number that was written                       */
/* ------------------------------------------------------------------ */

static void
test_json_module_numbers(void)
{
	static const struct {
		const gchar *json;
		const gchar *text;
	} numbers[] = {
		{ "98765432.1",       "98765432.1" },
		{ "1733222400.123456", "1733222400.123456" },
		{ "0.1",              "0.1" },
		{ "-2.5",             "-2.5" },
		{ "1.5e300",          "1.5e+300" },
		{ "12345678901234",   "12345678901234" }
	};
	static const gchar *const handlers[] = { "parse", "extract" };
	PodJsonModule *m = g_object_new(POD_TYPE_JSON_MODULE, NULL);
	guint          i;
	guint          j;

	for (i = 0; i < G_N_ELEMENTS(numbers); i++) {
		for (j = 0; j < G_N_ELEMENTS(handlers); j++) {
			g_autofree gchar    *json = NULL;
			g_autoptr(GVariant)  params = NULL;
			g_autoptr(GVariant)  result = NULL;
			g_autoptr(GVariant)  value = NULL;
			g_autofree gchar    *text = NULL;

			json = g_strdup_printf("{\"value\": %s}", numbers[i].json);
			params = g_variant_ref_sink(
			    g_variant_new("(ss)", json, "value"));
			g_assert_true(pod_event_handler_handle_event(
			    POD_EVENT_HANDLER(m), handlers[j], NULL, params,
			    &result));
			g_variant_take_ref(result);
			value = g_variant_lookup_value(result, "value", NULL);
			g_assert_nonnull(value);
			text = g_variant_is_of_type(value, G_VARIANT_TYPE_STRING)
			    ? g_variant_dup_string(value, NULL)
			    : g_variant_print(value, FALSE);
			g_assert_cmpstr(text, ==, numbers[i].text);
		}
	}

	g_object_unref(m);
}

/* Breaks if names that were made to collide, or to repeat, keep a handler
 * busy, or if it fails for them as if it were the pod's fault. */
static void
test_json_module_names(void)
{
	static const gchar *const handlers[] = {
		"parse", "extract", "keys", "length"
	};
	g_autoptr(PodJsonModule) module = g_object_new(POD_TYPE_JSON_MODULE,
	                                               NULL);
	g_autofree gchar        *first = NULL;
	gchar                   *texts[3];
	guint                    i;
	guint                    k;

	first    = pod_test_names("{", "\"", "\":1", ",", ",", 20000, FALSE);
	texts[0] = pod_test_names("{", "\"", "\":1", ",", "}", 20000, FALSE);
	texts[1] = pod_test_names("{", "\"", "\":1", ",", "}", 20000, TRUE);
	texts[2] = pod_test_names(first, "\"", "\":1", ",", "}", 20000, FALSE);

	for (i = 0; i < G_N_ELEMENTS(handlers); i++)
		for (k = 0; k < G_N_ELEMENTS(texts); k++)
		{
			g_autoptr(GVariant) params = NULL;
			g_autoptr(GVariant) result = NULL;
			g_autofree gchar   *said = NULL;
			PodTestQuiet        quiet;
			gboolean            ok;
			gint64              took;

			params = g_variant_ref_sink(
				g_variant_new("(ss)", texts[k], "name7"));
			pod_test_quiet_begin(&quiet);
			took = pod_test_cpu_ms();
			ok   = pod_event_handler_handle_event(
				POD_EVENT_HANDLER(module), handlers[i], NULL,
				params, &result);
			took = pod_test_cpu_ms() - took;
			said = pod_test_quiet_end(&quiet);
			if (result != NULL)
				g_variant_take_ref(result);

			g_test_message("%s %u: %d ms", handlers[i], k,
			               (gint)took);
			g_assert_cmpint(ok, ==, k == 0);
			g_assert_cmpint(took, <, POD_TEST_CPU_LIMIT(400));
			g_assert_nonnull(result);
			g_assert_cmpint(g_variant_lookup(result, "error", "s",
			                                 NULL), ==, k > 0);
			g_assert_cmpint(strstr(said, "undecided") != NULL, ==,
			                k > 0);
		}
	for (k = 0; k < G_N_ELEMENTS(texts); k++)
		g_free(texts[k]);
}


int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/json-module/type-registration",
	                test_json_module_type_registration);
	g_test_add_func("/json-module/type-macro",
	                test_json_module_type_macro);
	g_test_add_func("/json-module/register",
	                test_json_module_register);
	g_test_add_func("/json-module/get-name",
	                test_json_module_get_name);
	g_test_add_func("/json-module/get-description",
	                test_json_module_get_description);
	g_test_add_func("/json-module/supported-handlers",
	                test_json_module_supported_handlers);
	g_test_add_func("/json-module/handler-count",
	                test_json_module_handler_count);
	g_test_add_func("/json-module/help-text",
	                test_json_module_help_text);
	g_test_add_func("/json-module/config-example",
	                test_json_module_config_example);
	g_test_add_func("/json-module/activate",
	                test_json_module_activate);
	g_test_add_func("/json-module/unref",
	                test_json_module_unref);
	g_test_add_func("/json-module/unknown-handler",
	                test_json_module_unknown_handler);
	g_test_add_func("/json-module/multiple-instances",
	                test_json_module_multiple_instances);
	g_test_add_func("/json-module/parent-type",
	                test_json_module_parent_type);
	g_test_add_func("/json-module/handler-params/parse",
	                test_json_module_handler_params_parse);
	g_test_add_func("/json-module/handler-params/extract",
	                test_json_module_handler_params_extract);
	g_test_add_func("/json-module/handler-params/stringify",
	                test_json_module_handler_params_stringify);
	g_test_add_func("/json-module/handler-params/keys",
	                test_json_module_handler_params_keys);
	g_test_add_func("/json-module/handler-params/length",
	                test_json_module_handler_params_length);
	g_test_add_func("/json-module/handler-params/unknown",
	                test_json_module_handler_params_unknown);

	g_test_add_func("/json-module/numbers", test_json_module_numbers);
	g_test_add_func("/json-module/names", test_json_module_names);

	return g_test_run();
}
