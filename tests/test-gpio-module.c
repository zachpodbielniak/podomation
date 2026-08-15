/*
 * test-gpio-module.c - Unit tests for PodGpioModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

/*
 * Include the module sources directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/gpio/pod-gpio-source.c"
#include "../modules/gpio/pod-gpio-handler.c"
#include "../modules/gpio/pod-gpio-module.c"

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
test_gpio_module_type_registration(void)
{
	GType type;

	type = pod_gpio_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodGpioModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_TYPE_GPIO_MODULE macro matches get_type()                 */
/* ------------------------------------------------------------------ */

static void
test_gpio_module_type_macro(void)
{
	g_assert_true(POD_TYPE_GPIO_MODULE == pod_gpio_module_get_type());
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_gpio_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_GPIO_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "gpio"                                       */
/* ------------------------------------------------------------------ */

static void
test_gpio_module_get_name(void)
{
	PodGpioModule *m;
	const gchar *name;

	m = g_object_new(POD_TYPE_GPIO_MODULE, "pin", 0, NULL);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "gpio");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL non-empty string             */
/* ------------------------------------------------------------------ */

static void
test_gpio_module_get_description(void)
{
	PodGpioModule *m;
	const gchar *desc;

	m = g_object_new(POD_TYPE_GPIO_MODULE, "pin", 0, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events include on_high, on_low, on_change           */
/* ------------------------------------------------------------------ */

static void
test_gpio_module_supported_events(void)
{
	PodGpioModule *m;
	const gchar *const *events;

	m = g_object_new(POD_TYPE_GPIO_MODULE, "pin", 0, NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	g_assert_nonnull(events);
	g_assert_true(strv_contains(events, "on_high"));
	g_assert_true(strv_contains(events, "on_low"));
	g_assert_true(strv_contains(events, "on_change"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count is exactly 3                           */
/* ------------------------------------------------------------------ */

static void
test_gpio_module_supported_events_count(void)
{
	PodGpioModule *m;
	const gchar *const *events;

	m = g_object_new(POD_TYPE_GPIO_MODULE, "pin", 0, NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	g_assert_cmpuint(strv_count(events), ==, 3);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported handlers include set_high, set_low, toggle          */
/* ------------------------------------------------------------------ */

static void
test_gpio_module_supported_handlers(void)
{
	PodGpioModule *m;
	const gchar *const *handlers;

	m = g_object_new(POD_TYPE_GPIO_MODULE, "pin", 0, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));

	g_assert_nonnull(handlers);
	g_assert_true(strv_contains(handlers, "set_high"));
	g_assert_true(strv_contains(handlers, "set_low"));
	g_assert_true(strv_contains(handlers, "toggle"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count is exactly 3                                    */
/* ------------------------------------------------------------------ */

static void
test_gpio_module_handler_count(void)
{
	PodGpioModule *m;
	const gchar *const *handlers;

	m = g_object_new(POD_TYPE_GPIO_MODULE, "pin", 0, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));

	g_assert_cmpuint(strv_count(handlers), ==, 3);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_GPIO                    */
/* ------------------------------------------------------------------ */

static void
test_gpio_module_event_kind(void)
{
	PodGpioModule *m;
	PodEventKind kind;

	m = g_object_new(POD_TYPE_GPIO_MODULE, "pin", 0, NULL);
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_GPIO);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pin property defaults to 0                                    */
/* ------------------------------------------------------------------ */

static void
test_gpio_module_property_pin(void)
{
	PodGpioModule *m;
	guint val = 999;

	m = g_object_new(POD_TYPE_GPIO_MODULE, "pin", 0, NULL);

	g_object_get(m, "pin", &val, NULL);
	g_assert_cmpuint(val, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL string with key sections            */
/* ------------------------------------------------------------------ */

static void
test_gpio_module_help_text(void)
{
	PodGpioModule *m;
	const gchar *help;

	m = g_object_new(POD_TYPE_GPIO_MODULE, "pin", 0, NULL);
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
test_gpio_module_config_example(void)
{
	PodGpioModule *m;
	const gchar *cfg;

	m = g_object_new(POD_TYPE_GPIO_MODULE, "pin", 0, NULL);
	cfg = pod_module_get_config_example(POD_MODULE(m));

	g_assert_nonnull(cfg);
	g_assert_true(strstr(cfg, "gpio:") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_gpio_module_activate(void)
{
	PodGpioModule *m;
	gboolean result;

	m = g_object_new(POD_TYPE_GPIO_MODULE, "pin", 0, NULL);
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                          */
/* ------------------------------------------------------------------ */

static void
test_gpio_module_unref(void)
{
	PodGpioModule *m;

	m = g_object_new(POD_TYPE_GPIO_MODULE, "pin", 0, NULL);
	g_assert_nonnull(m);

	/* Immediately unref -- should not crash */
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler logs warning and returns FALSE                */
/* ------------------------------------------------------------------ */

static void
test_gpio_module_unknown_handler(void)
{
	PodGpioModule *m;
	gboolean ret;

	m = g_object_new(POD_TYPE_GPIO_MODULE, "pin", 0, NULL);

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
test_gpio_module_multiple_instances(void)
{
	PodGpioModule *a;
	PodGpioModule *b;

	a = g_object_new(POD_TYPE_GPIO_MODULE, "pin", 0, NULL);
	b = g_object_new(POD_TYPE_GPIO_MODULE, "pin", 0, NULL);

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
test_gpio_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_gpio_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for set_high — pin (optional)                  */
/* ------------------------------------------------------------------ */

static void
test_gpio_module_handler_params_set_high(void)
{
	PodGpioModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_GPIO_MODULE, "pin", 0, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "set_high", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "pin");
	g_assert_false(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for toggle — pin (optional)                    */
/* ------------------------------------------------------------------ */

static void
test_gpio_module_handler_params_toggle(void)
{
	PodGpioModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_GPIO_MODULE, "pin", 0, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "toggle", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "pin");
	g_assert_false(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for unknown handler yields NULL / count=0      */
/* ------------------------------------------------------------------ */

static void
test_gpio_module_handler_params_unknown(void)
{
	PodGpioModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_GPIO_MODULE, "pin", 0, NULL);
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
    PodGpioModule    *tmpl;
    PodModule *inst;
    GPtrArray *args;
    guint      val = 0;

    tmpl = g_object_new(POD_TYPE_GPIO_MODULE, "pin", (guint)0, NULL);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("17"));

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_assert_nonnull(inst);

    g_object_get(inst, "pin", &val, NULL);
    g_assert_cmpuint(val, ==, 17);

    g_ptr_array_unref(args);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

static void
test_instances_are_independent(void)
{
    PodGpioModule    *tmpl;
    PodModule *a;
    PodModule *b;
    GPtrArray *args;
    guint      va = 0;
    guint      vb = 0;

    tmpl = g_object_new(POD_TYPE_GPIO_MODULE, "pin", (guint)0, NULL);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("17"));
    a = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("27"));
    b = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    g_object_get(a, "pin", &va, NULL);
    g_object_get(b, "pin", &vb, NULL);

    g_assert_cmpuint(va, ==, 17);
    g_assert_cmpuint(vb, ==, 27);
    g_assert_true(a != b);

    g_object_unref(a);
    g_object_unref(b);
    g_object_unref(tmpl);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/gpio-module/type-registration",
	                test_gpio_module_type_registration);
	g_test_add_func("/gpio-module/type-macro",
	                test_gpio_module_type_macro);
	g_test_add_func("/gpio-module/register",
	                test_gpio_module_register);
	g_test_add_func("/gpio-module/get-name",
	                test_gpio_module_get_name);
	g_test_add_func("/gpio-module/get-description",
	                test_gpio_module_get_description);
	g_test_add_func("/gpio-module/supported-events",
	                test_gpio_module_supported_events);
	g_test_add_func("/gpio-module/supported-events-count",
	                test_gpio_module_supported_events_count);
	g_test_add_func("/gpio-module/supported-handlers",
	                test_gpio_module_supported_handlers);
	g_test_add_func("/gpio-module/handler-count",
	                test_gpio_module_handler_count);
	g_test_add_func("/gpio-module/event-kind",
	                test_gpio_module_event_kind);
	g_test_add_func("/gpio-module/property-pin",
	                test_gpio_module_property_pin);
	g_test_add_func("/gpio-module/help-text",
	                test_gpio_module_help_text);
	g_test_add_func("/gpio-module/config-example",
	                test_gpio_module_config_example);
	g_test_add_func("/gpio-module/activate",
	                test_gpio_module_activate);
	g_test_add_func("/gpio-module/unref",
	                test_gpio_module_unref);
	g_test_add_func("/gpio-module/unknown-handler",
	                test_gpio_module_unknown_handler);
	g_test_add_func("/gpio-module/multiple-instances",
	                test_gpio_module_multiple_instances);
	g_test_add_func("/gpio-module/parent-type",
	                test_gpio_module_parent_type);
	g_test_add_func("/gpio-module/handler-params/set-high",
	                test_gpio_module_handler_params_set_high);
	g_test_add_func("/gpio-module/handler-params/toggle",
	                test_gpio_module_handler_params_toggle);
	g_test_add_func("/gpio-module/handler-params/unknown",
	                test_gpio_module_handler_params_unknown);

	g_test_add_func("/gpio/instance/keeps-ctor-arg",
	                test_instance_keeps_ctor_arg);
	g_test_add_func("/gpio/instance/independent",
	                test_instances_are_independent);

	return g_test_run();
}
