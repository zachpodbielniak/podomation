/*
 * test-unifi-module.c - Unit tests for PodUnifiModule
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
#include "../modules/unifi/pod-unifi-module.c"
#include "../modules/unifi/pod-unifi-source.c"
#include "../modules/unifi/pod-unifi-handler.c"

#include "pod-test-quiet.h"

/* ------------------------------------------------------------------ */
/* Test: GType registration                                           */
/* ------------------------------------------------------------------ */

static void
test_unifi_type_registration(void)
{
	GType type;

	type = pod_unifi_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodUnifiModule");
}

/* ------------------------------------------------------------------ */
/* Test: repeated GType calls return same value                       */
/* ------------------------------------------------------------------ */

static void
test_unifi_type_stable(void)
{
	GType a, b;

	a = pod_unifi_module_get_type();
	b = pod_unifi_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: instance type hierarchy                                       */
/* ------------------------------------------------------------------ */

static void
test_unifi_instance_type(void)
{
	GObject *m;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	g_assert_nonnull(m);
	g_assert_true(POD_IS_UNIFI_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "unifi"                                      */
/* ------------------------------------------------------------------ */

static void
test_unifi_get_name(void)
{
	GObject *m;
	const gchar *name;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "unifi");
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns a non-empty string                    */
/* ------------------------------------------------------------------ */

static void
test_unifi_get_description(void)
{
	GObject *m;
	const gchar *desc;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_cmpuint(strlen(desc), >, 0);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL                           */
/* ------------------------------------------------------------------ */

static void
test_unifi_get_config_example(void)
{
	GObject *m;
	const gchar *cfg;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	cfg = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(cfg);
	g_assert_true(strstr(cfg, "unifi") != NULL);
	g_assert_true(strstr(cfg, "host") != NULL);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns comprehensive help text                      */
/* ------------------------------------------------------------------ */

static void
test_unifi_get_help(void)
{
	GObject *m;
	const gchar *help;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);

	/* Check that all event names appear */
	g_assert_true(strstr(help, "on_client_connect") != NULL);
	g_assert_true(strstr(help, "on_motion") != NULL);
	g_assert_true(strstr(help, "on_smart_detect") != NULL);

	/* Check that handler names appear */
	g_assert_true(strstr(help, "list_clients") != NULL);
	g_assert_true(strstr(help, "block_client") != NULL);
	g_assert_true(strstr(help, "list_cameras") != NULL);
	g_assert_true(strstr(help, "set_recording_mode") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_unifi_activate(void)
{
	GObject *m;
	gboolean ret;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	ret = pod_module_activate(POD_MODULE(m));
	g_assert_true(ret);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_unifi_event_kind(void)
{
	GObject *m;
	PodEventKind kind;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events — all 8 network + protect events             */
/* ------------------------------------------------------------------ */

static void
test_unifi_supported_events(void)
{
	GObject *m;
	const gchar *const *events;
	gboolean found[8] = { FALSE };
	const gchar *expected[] = {
		"on_client_connect", "on_client_disconnect",
		"on_device_state", "on_alert", "on_speedtest_done",
		"on_motion", "on_ring", "on_smart_detect"
	};
	guint i, j, count;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	count = 0;
	for (i = 0; events[i] != NULL; i++)
	{
		count++;
		for (j = 0; j < G_N_ELEMENTS(expected); j++)
		{
			if (g_strcmp0(events[i], expected[j]) == 0)
				found[j] = TRUE;
		}
	}

	g_assert_cmpuint(count, ==, 8);
	for (j = 0; j < G_N_ELEMENTS(expected); j++)
		g_assert_true(found[j]);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported handlers — all 14 handlers                          */
/* ------------------------------------------------------------------ */

static void
test_unifi_supported_handlers(void)
{
	GObject *m;
	const gchar *const *handlers;
	gboolean found[14] = { FALSE };
	const gchar *expected[] = {
		"list_clients", "list_devices", "get_health",
		"block_client", "unblock_client", "kick_client",
		"restart_device", "create_voucher", "run_speedtest",
		"get_events",
		"list_cameras", "get_snapshot", "list_protect_events",
		"set_recording_mode"
	};
	guint i, j, count;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	count = 0;
	for (i = 0; handlers[i] != NULL; i++)
	{
		count++;
		for (j = 0; j < G_N_ELEMENTS(expected); j++)
		{
			if (g_strcmp0(handlers[i], expected[j]) == 0)
				found[j] = TRUE;
		}
	}

	g_assert_cmpuint(count, ==, 14);
	for (j = 0; j < G_N_ELEMENTS(expected); j++)
		g_assert_true(found[j]);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — block_client requires 'mac'                  */
/* ------------------------------------------------------------------ */

static void
test_unifi_handler_params_block_client(void)
{
	GObject *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "block_client", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "mac");
	g_assert_cmpstr(params[0].type_name, ==, "string");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — create_voucher has 6 optional params         */
/* ------------------------------------------------------------------ */

static void
test_unifi_handler_params_create_voucher(void)
{
	GObject *m;
	const PodHandlerParamInfo *params;
	guint n_params;
	guint i;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "create_voucher", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 6);

	/* All voucher params are optional */
	for (i = 0; i < n_params; i++)
		g_assert_false(params[i].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — list_clients has no params                   */
/* ------------------------------------------------------------------ */

static void
test_unifi_handler_params_list_clients(void)
{
	GObject *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "list_clients", &n_params);

	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — get_snapshot requires camera_id              */
/* ------------------------------------------------------------------ */

static void
test_unifi_handler_params_get_snapshot(void)
{
	GObject *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "get_snapshot", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 3);
	g_assert_cmpstr(params[0].name, ==, "camera_id");
	g_assert_true(params[0].required);
	/* width and height are optional */
	g_assert_false(params[1].required);
	g_assert_false(params[2].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — set_recording_mode requires camera_id + mode */
/* ------------------------------------------------------------------ */

static void
test_unifi_handler_params_set_recording_mode(void)
{
	GObject *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "set_recording_mode", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 2);
	g_assert_cmpstr(params[0].name, ==, "camera_id");
	g_assert_true(params[0].required);
	g_assert_cmpstr(params[1].name, ==, "mode");
	g_assert_true(params[1].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — unknown handler returns NULL                 */
/* ------------------------------------------------------------------ */

static void
test_unifi_handler_params_unknown(void)
{
	GObject *m;
	const PodHandlerParamInfo *params;
	guint n_params;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "nonexistent_handler", &n_params);

	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event data fields — on_client_connect                         */
/* ------------------------------------------------------------------ */

static void
test_unifi_event_fields_client_connect(void)
{
	GObject *m;
	const PodEventDataFieldInfo *fields;
	guint n_fields;
	gboolean found_mac, found_ip, found_hostname;
	guint i;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	fields = pod_event_source_get_event_data_fields(
		POD_EVENT_SOURCE(m), "on_client_connect", &n_fields);

	g_assert_nonnull(fields);
	g_assert_cmpuint(n_fields, >, 0);

	found_mac = found_ip = found_hostname = FALSE;
	for (i = 0; i < n_fields; i++)
	{
		if (g_strcmp0(fields[i].name, "mac") == 0)
			found_mac = TRUE;
		else if (g_strcmp0(fields[i].name, "ip") == 0)
			found_ip = TRUE;
		else if (g_strcmp0(fields[i].name, "hostname") == 0)
			found_hostname = TRUE;
	}

	g_assert_true(found_mac);
	g_assert_true(found_ip);
	g_assert_true(found_hostname);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event data fields — on_motion                                 */
/* ------------------------------------------------------------------ */

static void
test_unifi_event_fields_motion(void)
{
	GObject *m;
	const PodEventDataFieldInfo *fields;
	guint n_fields;
	gboolean found_camera_id, found_score;
	guint i;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	fields = pod_event_source_get_event_data_fields(
		POD_EVENT_SOURCE(m), "on_motion", &n_fields);

	g_assert_nonnull(fields);
	g_assert_cmpuint(n_fields, >, 0);

	found_camera_id = found_score = FALSE;
	for (i = 0; i < n_fields; i++)
	{
		if (g_strcmp0(fields[i].name, "camera_id") == 0)
			found_camera_id = TRUE;
		else if (g_strcmp0(fields[i].name, "score") == 0)
			found_score = TRUE;
	}

	g_assert_true(found_camera_id);
	g_assert_true(found_score);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event data fields — on_smart_detect has types field            */
/* ------------------------------------------------------------------ */

static void
test_unifi_event_fields_smart_detect(void)
{
	GObject *m;
	const PodEventDataFieldInfo *fields;
	guint n_fields;
	gboolean found_types;
	guint i;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	fields = pod_event_source_get_event_data_fields(
		POD_EVENT_SOURCE(m), "on_smart_detect", &n_fields);

	g_assert_nonnull(fields);
	g_assert_cmpuint(n_fields, >, 0);

	found_types = FALSE;
	for (i = 0; i < n_fields; i++)
	{
		if (g_strcmp0(fields[i].name, "types") == 0)
			found_types = TRUE;
	}

	g_assert_true(found_types);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event data fields — on_speedtest_done                         */
/* ------------------------------------------------------------------ */

static void
test_unifi_event_fields_speedtest(void)
{
	GObject *m;
	const PodEventDataFieldInfo *fields;
	guint n_fields;
	gboolean found_download, found_upload, found_latency;
	guint i;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	fields = pod_event_source_get_event_data_fields(
		POD_EVENT_SOURCE(m), "on_speedtest_done", &n_fields);

	g_assert_nonnull(fields);

	found_download = found_upload = found_latency = FALSE;
	for (i = 0; i < n_fields; i++)
	{
		if (g_strcmp0(fields[i].name, "download_mbps") == 0)
			found_download = TRUE;
		else if (g_strcmp0(fields[i].name, "upload_mbps") == 0)
			found_upload = TRUE;
		else if (g_strcmp0(fields[i].name, "latency_ms") == 0)
			found_latency = TRUE;
	}

	g_assert_true(found_download);
	g_assert_true(found_upload);
	g_assert_true(found_latency);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: event data fields — unknown event returns NULL                */
/* ------------------------------------------------------------------ */

static void
test_unifi_event_fields_unknown(void)
{
	GObject *m;
	const PodEventDataFieldInfo *fields;
	guint n_fields;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	fields = pod_event_source_get_event_data_fields(
		POD_EVENT_SOURCE(m), "on_nonexistent", &n_fields);

	g_assert_null(fields);
	g_assert_cmpuint(n_fields, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: all 8 events have data field definitions                      */
/* ------------------------------------------------------------------ */

static void
test_unifi_all_events_have_fields(void)
{
	GObject *m;
	const gchar *const *events;
	guint i;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		const PodEventDataFieldInfo *fields;
		guint n_fields;

		fields = pod_event_source_get_event_data_fields(
			POD_EVENT_SOURCE(m), events[i], &n_fields);
		g_assert_nonnull(fields);
		g_assert_cmpuint(n_fields, >, 0);
	}

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler return fields — all handlers return json              */
/* ------------------------------------------------------------------ */

static void
test_unifi_handler_return_fields(void)
{
	GObject *m;
	const gchar *const *handlers;
	guint i;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		const PodHandlerReturnInfo *fields;
		guint n_fields;

		fields = pod_event_handler_get_handler_return_fields(
			POD_EVENT_HANDLER(m), handlers[i], &n_fields);
		g_assert_nonnull(fields);
		g_assert_cmpuint(n_fields, ==, 1);
		g_assert_cmpstr(fields[0].name, ==, "json");
	}

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler return fields — unknown handler returns NULL          */
/* ------------------------------------------------------------------ */

static void
test_unifi_handler_return_fields_unknown(void)
{
	GObject *m;
	const PodHandlerReturnInfo *fields;
	guint n_fields;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	fields = pod_event_handler_get_handler_return_fields(
		POD_EVENT_HANDLER(m), "nonexistent_handler", &n_fields);

	g_assert_null(fields);
	g_assert_cmpuint(n_fields, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: GObject properties — default values                           */
/* ------------------------------------------------------------------ */

static void
test_unifi_properties_defaults(void)
{
	PodUnifiModule *m;
	g_autofree gchar *host = NULL;
	g_autofree gchar *site = NULL;
	guint port;
	gboolean verify_ssl;
	gboolean is_udm;

	m = pod_unifi_module_new();
	g_object_get(m,
	             "host", &host,
	             "port", &port,
	             "site", &site,
	             "verify-ssl", &verify_ssl,
	             "is-udm", &is_udm,
	             NULL);

	g_assert_cmpstr(host, ==, "192.168.1.1");
	g_assert_cmpuint(port, ==, 443);
	g_assert_cmpstr(site, ==, "default");
	g_assert_true(verify_ssl);
	g_assert_true(is_udm);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: GObject properties — set and get                              */
/* ------------------------------------------------------------------ */

static void
test_unifi_properties_set_get(void)
{
	PodUnifiModule *m;
	g_autofree gchar *host = NULL;
	g_autofree gchar *site = NULL;
	guint port;
	gboolean verify_ssl;
	gboolean is_udm;

	m = pod_unifi_module_new();
	g_object_set(m,
	             "host", "10.0.0.1",
	             "port", (guint)8443,
	             "site", "mysite",
	             "verify-ssl", FALSE,
	             "is-udm", FALSE,
	             NULL);
	g_object_get(m,
	             "host", &host,
	             "port", &port,
	             "site", &site,
	             "verify-ssl", &verify_ssl,
	             "is-udm", &is_udm,
	             NULL);

	g_assert_cmpstr(host, ==, "10.0.0.1");
	g_assert_cmpuint(port, ==, 8443);
	g_assert_cmpstr(site, ==, "mysite");
	g_assert_false(verify_ssl);
	g_assert_false(is_udm);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: URL builders — UDM mode                                       */
/* ------------------------------------------------------------------ */

static void
test_unifi_url_builder_udm(void)
{
	PodUnifiModule *m;
	g_autofree gchar *url = NULL;
	g_autofree gchar *protect_url = NULL;

	m = pod_unifi_module_new();
	g_object_set(m,
	             "host", "192.168.1.1",
	             "site", "default",
	             "is-udm", TRUE,
	             NULL);

	url = pod_unifi_build_url(m, "stat/sta");
	g_assert_cmpstr(url, ==,
		"https://192.168.1.1/proxy/network/api/s/default/stat/sta");

	protect_url = pod_unifi_build_protect_url(m, "cameras");
	g_assert_cmpstr(protect_url, ==,
		"https://192.168.1.1/proxy/protect/api/cameras");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: URL builders — controller mode                                */
/* ------------------------------------------------------------------ */

static void
test_unifi_url_builder_controller(void)
{
	PodUnifiModule *m;
	g_autofree gchar *url = NULL;

	m = pod_unifi_module_new();
	g_object_set(m,
	             "host", "10.0.0.50",
	             "port", (guint)8443,
	             "site", "mysite",
	             "is-udm", FALSE,
	             NULL);

	url = pod_unifi_build_url(m, "stat/device");
	g_assert_cmpstr(url, ==,
		"https://10.0.0.50:8443/api/s/mysite/stat/device");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register returns correct GType                     */
/* ------------------------------------------------------------------ */

static void
test_unifi_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_UNIFI_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_unifi_multiple_instances(void)
{
	GObject *m1;
	GObject *m2;

	m1 = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	m2 = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	g_assert_true(m1 != m2);
	g_assert_true(POD_IS_UNIFI_MODULE(m1));
	g_assert_true(POD_IS_UNIFI_MODULE(m2));
	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                          */
/* ------------------------------------------------------------------ */

static void
test_unifi_unref(void)
{
	GObject *m;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle_event with unknown event returns FALSE                 */
/* ------------------------------------------------------------------ */

static void
test_unifi_unknown_handler_event(void)
{
	GObject *m;
	GVariant *result = NULL;
	gboolean ret;

	m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);
	ret = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "nonexistent_handler",
		NULL, NULL, &result);
	g_assert_false(ret);
	g_assert_null(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: construct with properties                                     */
/* ------------------------------------------------------------------ */

static void
test_unifi_construct_with_props(void)
{
	PodUnifiModule *m;
	g_autofree gchar *host = NULL;

	m = g_object_new(POD_TYPE_UNIFI_MODULE,
	                 "host", "unifi.local",
	                 "port", (guint)443,
	                 "site", "office",
	                 "verify-ssl", TRUE,
	                 "is-udm", TRUE,
	                 NULL);

	g_object_get(m, "host", &host, NULL);
	g_assert_cmpstr(host, ==, "unifi.local");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* Both marshallings reach the accessor                                */
/*                                                                     */
/* The DSL sends a positional tuple for both call forms; a C caller     */
/* sends an a{sv}. This module read only the a{sv}, with                */
/* g_variant_lookup_value(), which asserts its argument is a            */
/* dictionary -- so every UniFi handler called from the DSL took a      */
/* GLib CRITICAL and then refused for an argument that had been         */
/* supplied.                                                            */
/*                                                                     */
/* The accessor is the subject rather than handle_event(), because      */
/* every handler here talks to a controller and `make test` must open   */
/* no socket. It is also where the defect was.                          */
/* ------------------------------------------------------------------ */

static void
test_unifi_accessor_reads_both_shapes(void)
{
    PodUnifiModule  *m;
    GVariant        *tuple;
    GVariant        *dict;
    GVariantBuilder  b;

    m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);

    tuple = g_variant_ref_sink(g_variant_new("(s)", "aa:bb:cc:dd:ee:ff"));

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "mac",
                          g_variant_new_string("aa:bb:cc:dd:ee:ff"));
    dict = g_variant_ref_sink(g_variant_builder_end(&b));

    g_assert_cmpstr(get_string_param(m, "block_client", tuple, "mac"),
                    ==, "aa:bb:cc:dd:ee:ff");
    g_assert_cmpstr(get_string_param(m, "block_client", dict, "mac"),
                    ==, "aa:bb:cc:dd:ee:ff");

    g_variant_unref(tuple);
    g_variant_unref(dict);
    g_object_unref(m);
}

/*
 * create_voucher declares six optional integers. From the DSL they
 * arrive as strings in declared order, padded with "" for the ones
 * nobody supplied -- and "" must leave the default alone.
 */
static void
test_unifi_int_accessor_reads_both_shapes(void)
{
    PodUnifiModule  *m;
    GVariant        *tuple;
    GVariant        *dict;
    GVariantBuilder  b;

    m = g_object_new(POD_TYPE_UNIFI_MODULE, NULL);

    tuple = g_variant_ref_sink(
        g_variant_new("(ssssss)", "60", "5", "", "", "", ""));

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "expire_minutes",
                          g_variant_new_int64(60));
    g_variant_builder_add(&b, "{sv}", "count",
                          g_variant_new_int64(5));
    dict = g_variant_ref_sink(g_variant_builder_end(&b));

    g_assert_cmpint(get_int_param(m, "create_voucher", tuple,
                                  "expire_minutes", 1440), ==, 60);
    g_assert_cmpint(get_int_param(m, "create_voucher", dict,
                                  "expire_minutes", 1440), ==, 60);

    g_assert_cmpint(get_int_param(m, "create_voucher", tuple,
                                  "count", 1), ==, 5);
    g_assert_cmpint(get_int_param(m, "create_voucher", dict,
                                  "count", 1), ==, 5);

    /* The padding must not read as zero. */
    g_assert_cmpint(get_int_param(m, "create_voucher", tuple,
                                  "quota", 1), ==, 1);
    g_assert_cmpint(get_int_param(m, "create_voucher", dict,
                                  "quota", 1), ==, 1);

    g_variant_unref(tuple);
    g_variant_unref(dict);
    g_object_unref(m);
}

/* Certificates are verified whatever verify_ssl says, and it says so. */
static void
test_unifi_verify_ssl(void)
{
	guint i;

	for (i = 0; i < 2; i++) {
		PodUnifiModule   *m = pod_unifi_module_new();
		PodTestQuiet      quiet;
		g_autofree gchar *said = NULL;

		g_object_set(m, "verify-ssl", i == 0, NULL);
		pod_test_quiet_begin(&quiet);
		ensure_session(m);
		said = pod_test_quiet_end(&quiet);
		g_assert_true((strstr(said, "verify_ssl: false has no effect")
		               != NULL) == (i == 1));
		g_object_unref(m);
	}
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	/* Type / hierarchy */
	g_test_add_func("/unifi/verify-ssl", test_unifi_verify_ssl);
	g_test_add_func("/unifi/type-registration",
	                test_unifi_type_registration);
	g_test_add_func("/unifi/type-stable",
	                test_unifi_type_stable);
	g_test_add_func("/unifi/instance-type",
	                test_unifi_instance_type);

	/* Module interface */
	g_test_add_func("/unifi/get-name",
	                test_unifi_get_name);
	g_test_add_func("/unifi/get-description",
	                test_unifi_get_description);
	g_test_add_func("/unifi/get-config-example",
	                test_unifi_get_config_example);
	g_test_add_func("/unifi/get-help",
	                test_unifi_get_help);
	g_test_add_func("/unifi/activate",
	                test_unifi_activate);
	g_test_add_func("/unifi/module-register",
	                test_unifi_module_register);

	/* Event source */
	g_test_add_func("/unifi/event-kind",
	                test_unifi_event_kind);
	g_test_add_func("/unifi/supported-events",
	                test_unifi_supported_events);

	/* Handler */
	g_test_add_func("/unifi/supported-handlers",
	                test_unifi_supported_handlers);
	g_test_add_func("/unifi/handler-params/block-client",
	                test_unifi_handler_params_block_client);
	g_test_add_func("/unifi/handler-params/create-voucher",
	                test_unifi_handler_params_create_voucher);
	g_test_add_func("/unifi/handler-params/list-clients",
	                test_unifi_handler_params_list_clients);
	g_test_add_func("/unifi/handler-params/get-snapshot",
	                test_unifi_handler_params_get_snapshot);
	g_test_add_func("/unifi/handler-params/set-recording-mode",
	                test_unifi_handler_params_set_recording_mode);
	g_test_add_func("/unifi/handler-params/unknown",
	                test_unifi_handler_params_unknown);
	g_test_add_func("/unifi/unknown-handler-event",
	                test_unifi_unknown_handler_event);

	/* Event data field introspection */
	g_test_add_func("/unifi/event-fields/client-connect",
	                test_unifi_event_fields_client_connect);
	g_test_add_func("/unifi/event-fields/motion",
	                test_unifi_event_fields_motion);
	g_test_add_func("/unifi/event-fields/smart-detect",
	                test_unifi_event_fields_smart_detect);
	g_test_add_func("/unifi/event-fields/speedtest",
	                test_unifi_event_fields_speedtest);
	g_test_add_func("/unifi/event-fields/unknown",
	                test_unifi_event_fields_unknown);
	g_test_add_func("/unifi/event-fields/all-events-have-fields",
	                test_unifi_all_events_have_fields);

	/* Handler return field introspection */
	g_test_add_func("/unifi/handler-return-fields",
	                test_unifi_handler_return_fields);
	g_test_add_func("/unifi/handler-return-fields/unknown",
	                test_unifi_handler_return_fields_unknown);

	/* Properties */
	g_test_add_func("/unifi/properties/defaults",
	                test_unifi_properties_defaults);
	g_test_add_func("/unifi/properties/set-get",
	                test_unifi_properties_set_get);
	g_test_add_func("/unifi/construct-with-props",
	                test_unifi_construct_with_props);

	/* URL builders */
	g_test_add_func("/unifi/url-builder/udm",
	                test_unifi_url_builder_udm);
	g_test_add_func("/unifi/params/accessor-reads-both-shapes",
	                test_unifi_accessor_reads_both_shapes);
	g_test_add_func("/unifi/params/int-accessor-reads-both-shapes",
	                test_unifi_int_accessor_reads_both_shapes);
	g_test_add_func("/unifi/url-builder/controller",
	                test_unifi_url_builder_controller);

	/* Instance lifecycle */
	g_test_add_func("/unifi/multiple-instances",
	                test_unifi_multiple_instances);
	g_test_add_func("/unifi/unref",
	                test_unifi_unref);

	return g_test_run();
}
