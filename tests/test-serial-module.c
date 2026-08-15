/*
 * test-serial-module.c - Unit tests for PodSerialModule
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
#include "../modules/serial/pod-serial-source.c"
#include "../modules/serial/pod-serial-handler.c"
#include "../modules/serial/pod-serial-module.c"

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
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
test_serial_module_type_registration(void)
{
	GType type;

	type = pod_serial_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodSerialModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_TYPE_SERIAL_MODULE macro matches get_type()               */
/* ------------------------------------------------------------------ */

static void
test_serial_module_type_macro(void)
{
	g_assert_true(POD_TYPE_SERIAL_MODULE == pod_serial_module_get_type());
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_serial_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_SERIAL_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "serial"                                     */
/* ------------------------------------------------------------------ */

static void
test_serial_module_get_name(void)
{
	PodSerialModule *m;
	const gchar *name;

	m = pod_serial_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "serial");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL, non-empty string            */
/* ------------------------------------------------------------------ */

static void
test_serial_module_get_description(void)
{
	PodSerialModule *m;
	const gchar *desc;

	m = pod_serial_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events include all 5 expected events                */
/* ------------------------------------------------------------------ */

static void
test_serial_module_supported_events(void)
{
	PodSerialModule *m;
	const gchar *const *events;

	m = pod_serial_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	g_assert_nonnull(events);
	g_assert_true(strv_contains(events, "on_data"));
	g_assert_true(strv_contains(events, "on_line"));
	g_assert_true(strv_contains(events, "on_device_error"));
	g_assert_true(strv_contains(events, "on_device_opened"));
	g_assert_true(strv_contains(events, "on_device_closed"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count is exactly 5                           */
/* ------------------------------------------------------------------ */

static void
test_serial_module_supported_events_count(void)
{
	PodSerialModule *m;
	const gchar *const *events;

	m = pod_serial_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	g_assert_cmpuint(strv_count(events), ==, 5);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported handlers include write, write_line, flush, close    */
/* ------------------------------------------------------------------ */

static void
test_serial_module_supported_handlers(void)
{
	PodSerialModule *m;
	const gchar *const *handlers;

	m = pod_serial_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));

	g_assert_nonnull(handlers);
	g_assert_true(strv_contains(handlers, "write"));
	g_assert_true(strv_contains(handlers, "write_line"));
	g_assert_true(strv_contains(handlers, "flush"));
	g_assert_true(strv_contains(handlers, "close"));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count is exactly 4                                    */
/* ------------------------------------------------------------------ */

static void
test_serial_module_handler_count(void)
{
	PodSerialModule *m;
	const gchar *const *handlers;

	m = pod_serial_module_new();
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));

	g_assert_cmpuint(strv_count(handlers), ==, 4);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_serial_module_event_kind(void)
{
	PodSerialModule *m;
	PodEventKind kind;

	m = pod_serial_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: device property defaults to /dev/ttyUSB0                      */
/* ------------------------------------------------------------------ */

static void
test_serial_module_property_device(void)
{
	PodSerialModule *m;
	gchar *val = NULL;

	m = pod_serial_module_new();

	g_object_get(m, "device", &val, NULL);
	g_assert_cmpstr(val, ==, "/dev/ttyUSB0");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: baud-rate property defaults to 9600                           */
/* ------------------------------------------------------------------ */

static void
test_serial_module_property_baud_rate(void)
{
	PodSerialModule *m;
	guint val = 0;

	m = pod_serial_module_new();

	g_object_get(m, "baud-rate", &val, NULL);
	g_assert_cmpuint(val, ==, 9600);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: data-bits property defaults to 8                              */
/* ------------------------------------------------------------------ */

static void
test_serial_module_property_data_bits(void)
{
	PodSerialModule *m;
	guint val = 0;

	m = pod_serial_module_new();

	g_object_get(m, "data-bits", &val, NULL);
	g_assert_cmpuint(val, ==, 8);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: stop-bits property defaults to 1                              */
/* ------------------------------------------------------------------ */

static void
test_serial_module_property_stop_bits(void)
{
	PodSerialModule *m;
	guint val = 0;

	m = pod_serial_module_new();

	g_object_get(m, "stop-bits", &val, NULL);
	g_assert_cmpuint(val, ==, 1);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: parity property defaults to "none"                            */
/* ------------------------------------------------------------------ */

static void
test_serial_module_property_parity(void)
{
	PodSerialModule *m;
	gchar *val = NULL;

	m = pod_serial_module_new();

	g_object_get(m, "parity", &val, NULL);
	g_assert_cmpstr(val, ==, "none");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: line-mode property defaults to TRUE                           */
/* ------------------------------------------------------------------ */

static void
test_serial_module_property_line_mode(void)
{
	PodSerialModule *m;
	gboolean val = FALSE;

	m = pod_serial_module_new();

	g_object_get(m, "line-mode", &val, NULL);
	g_assert_true(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL string with key sections            */
/* ------------------------------------------------------------------ */

static void
test_serial_module_help_text(void)
{
	PodSerialModule *m;
	const gchar *help;

	m = pod_serial_module_new();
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
test_serial_module_config_example(void)
{
	PodSerialModule *m;
	const gchar *cfg;

	m = pod_serial_module_new();
	cfg = pod_module_get_config_example(POD_MODULE(m));

	g_assert_nonnull(cfg);
	g_assert_true(strstr(cfg, "serial:") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_serial_module_activate(void)
{
	PodSerialModule *m;
	gboolean result;

	m = pod_serial_module_new();
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                          */
/* ------------------------------------------------------------------ */

static void
test_serial_module_unref(void)
{
	PodSerialModule *m;

	m = pod_serial_module_new();
	g_assert_nonnull(m);

	/* Immediately unref -- should not crash */
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler logs warning and returns FALSE                */
/* ------------------------------------------------------------------ */

static void
test_serial_module_unknown_handler(void)
{
	PodSerialModule *m;
	gboolean ret;

	m = pod_serial_module_new();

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
test_serial_module_multiple_instances(void)
{
	PodSerialModule *a;
	PodSerialModule *b;

	a = pod_serial_module_new();
	b = pod_serial_module_new();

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
test_serial_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_serial_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for write — data (required)                    */
/* ------------------------------------------------------------------ */

static void
test_serial_module_handler_params_write(void)
{
	PodSerialModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = pod_serial_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "write", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "data");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for write_line — data (required)               */
/* ------------------------------------------------------------------ */

static void
test_serial_module_handler_params_write_line(void)
{
	PodSerialModule *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = pod_serial_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "write_line", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "data");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for flush — no params                          */
/* ------------------------------------------------------------------ */

static void
test_serial_module_handler_params_flush(void)
{
	PodSerialModule *m;
	const PodHandlerParamInfo *params;
	guint n_params = 99;

	m = pod_serial_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "flush", &n_params);

	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for close — no params                          */
/* ------------------------------------------------------------------ */

static void
test_serial_module_handler_params_close(void)
{
	PodSerialModule *m;
	const PodHandlerParamInfo *params;
	guint n_params = 99;

	m = pod_serial_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "close", &n_params);

	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for unknown handler yields NULL / count=0      */
/* ------------------------------------------------------------------ */

static void
test_serial_module_handler_params_unknown(void)
{
	PodSerialModule *m;
	const PodHandlerParamInfo *params;
	guint n_params = 999;

	m = pod_serial_module_new();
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
/* Per-pod targets                                                     */
/*                                                                     */
/* The module took its target only from the `modules:` YAML block, so   */
/* one engine could talk to exactly one server. Each pod now names its  */
/* own, falling back to the module-level config when it does not.       */
/* ------------------------------------------------------------------ */

static void
test_instance_keeps_ctor_target(void)
{
    PodSerialModule    *tmpl;
    PodModule *inst;
    GPtrArray *args;
    gchar     *val = NULL;

    tmpl = pod_serial_module_new();

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("/dev/ttyUSB0"));

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_assert_nonnull(inst);

    g_object_get(inst, "device", &val, NULL);
    g_assert_cmpstr(val, ==, "/dev/ttyUSB0");

    g_free(val);
    g_ptr_array_unref(args);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

static void
test_instances_target_different_servers(void)
{
    PodSerialModule    *tmpl;
    PodModule *a;
    PodModule *b;
    GPtrArray *args;
    gchar     *va = NULL;
    gchar     *vb = NULL;

    tmpl = pod_serial_module_new();

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("/dev/ttyUSB0"));
    a = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("/dev/ttyUSB1"));
    b = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    g_object_get(a, "device", &va, NULL);
    g_object_get(b, "device", &vb, NULL);

    g_assert_cmpstr(va, ==, "/dev/ttyUSB0");
    g_assert_cmpstr(vb, ==, "/dev/ttyUSB1");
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
    PodSerialModule    *tmpl;
    PodModule *inst;
    gchar     *val = NULL;

    tmpl = pod_serial_module_new();
    g_object_set(tmpl, "device", "/dev/ttyUSB0", NULL);

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", NULL);
    g_assert_nonnull(inst);

    g_object_get(inst, "device", &val, NULL);
    g_assert_cmpstr(val, ==, "/dev/ttyUSB0");

    g_free(val);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/serial-module/type-registration",
	                test_serial_module_type_registration);
	g_test_add_func("/serial-module/type-macro",
	                test_serial_module_type_macro);
	g_test_add_func("/serial-module/register",
	                test_serial_module_register);
	g_test_add_func("/serial-module/get-name",
	                test_serial_module_get_name);
	g_test_add_func("/serial-module/get-description",
	                test_serial_module_get_description);
	g_test_add_func("/serial-module/supported-events",
	                test_serial_module_supported_events);
	g_test_add_func("/serial-module/supported-events-count",
	                test_serial_module_supported_events_count);
	g_test_add_func("/serial-module/supported-handlers",
	                test_serial_module_supported_handlers);
	g_test_add_func("/serial-module/handler-count",
	                test_serial_module_handler_count);
	g_test_add_func("/serial-module/event-kind",
	                test_serial_module_event_kind);
	g_test_add_func("/serial-module/property-device",
	                test_serial_module_property_device);
	g_test_add_func("/serial-module/property-baud-rate",
	                test_serial_module_property_baud_rate);
	g_test_add_func("/serial-module/property-data-bits",
	                test_serial_module_property_data_bits);
	g_test_add_func("/serial-module/property-stop-bits",
	                test_serial_module_property_stop_bits);
	g_test_add_func("/serial-module/property-parity",
	                test_serial_module_property_parity);
	g_test_add_func("/serial-module/property-line-mode",
	                test_serial_module_property_line_mode);
	g_test_add_func("/serial-module/help-text",
	                test_serial_module_help_text);
	g_test_add_func("/serial-module/config-example",
	                test_serial_module_config_example);
	g_test_add_func("/serial-module/activate",
	                test_serial_module_activate);
	g_test_add_func("/serial-module/unref",
	                test_serial_module_unref);
	g_test_add_func("/serial-module/unknown-handler",
	                test_serial_module_unknown_handler);
	g_test_add_func("/serial-module/multiple-instances",
	                test_serial_module_multiple_instances);
	g_test_add_func("/serial-module/parent-type",
	                test_serial_module_parent_type);
	g_test_add_func("/serial-module/handler-params/write",
	                test_serial_module_handler_params_write);
	g_test_add_func("/serial-module/handler-params/write-line",
	                test_serial_module_handler_params_write_line);
	g_test_add_func("/serial-module/handler-params/flush",
	                test_serial_module_handler_params_flush);
	g_test_add_func("/serial-module/handler-params/close",
	                test_serial_module_handler_params_close);
	g_test_add_func("/serial-module/handler-params/unknown",
	                test_serial_module_handler_params_unknown);

	g_test_add_func("/serial/instance/keeps-ctor-target",
	                test_instance_keeps_ctor_target);
	g_test_add_func("/serial/instance/different-servers",
	                test_instances_target_different_servers);
	g_test_add_func("/serial/instance/inherits-config",
	                test_instance_inherits_module_config);

	return g_test_run();
}
