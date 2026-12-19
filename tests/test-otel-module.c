/*
 * test-otel-module.c - Unit tests for PodOtelModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <json-glib/json-glib.h>
#include <string.h>

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "pod-test-context.h"
#include "pod-test-variant.h"

#include "../modules/otel/pod-otel-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration                                           */
/* ------------------------------------------------------------------ */

static void
test_otel_type_registration(void)
{
	GType type;

	type = pod_otel_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodOtelModule");
}

/* ------------------------------------------------------------------ */
/* Test: repeated GType calls return same value                       */
/* ------------------------------------------------------------------ */

static void
test_otel_type_stable(void)
{
	GType a, b;

	a = pod_otel_module_get_type();
	b = pod_otel_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: create instance and verify type hierarchy                     */
/* ------------------------------------------------------------------ */

static void
test_otel_instance_type(void)
{
	GObject *m;

	m = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	g_assert_nonnull(m);
	g_assert_true(POD_IS_OTEL_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));
	g_assert_false(POD_IS_EVENT_SOURCE(m));
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "otel"                                       */
/* ------------------------------------------------------------------ */

static void
test_otel_get_name(void)
{
	GObject *m;
	const gchar *name;

	m = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "otel");
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns a non-NULL string                     */
/* ------------------------------------------------------------------ */

static void
test_otel_get_description(void)
{
	GObject *m;
	const gchar *desc;

	m = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_cmpuint(strlen(desc), >, 0);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL help text                           */
/* ------------------------------------------------------------------ */

static void
test_otel_get_help(void)
{
	GObject *m;
	const gchar *help;

	m = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_cmpuint(strlen(help), >, 100);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL YAML                      */
/* ------------------------------------------------------------------ */

static void
test_otel_get_config_example(void)
{
	GObject *m;
	const gchar *cfg;

	m = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	cfg = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(cfg);
	g_assert_true(strstr(cfg, "otel:") != NULL);
	g_assert_true(strstr(cfg, "endpoint") != NULL);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported_handlers includes all 10 handlers                   */
/* ------------------------------------------------------------------ */

static void
test_otel_supported_handlers(void)
{
	GObject *m;
	const gchar *const *handlers;
	gboolean found[10];
	const gchar *expected[] = {
		"start_span", "end_span", "add_event", "set_attribute",
		"record_span", "emit_counter", "emit_gauge", "emit_histogram",
		"emit_log", "flush"
	};
	guint i, j;

	memset(found, 0, sizeof(found));

	m = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		for (j = 0; j < G_N_ELEMENTS(expected); j++)
		{
			if (g_strcmp0(handlers[i], expected[j]) == 0)
				found[j] = TRUE;
		}
	}

	for (j = 0; j < G_N_ELEMENTS(expected); j++)
		g_assert_true(found[j]);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count is exactly 10                                   */
/* ------------------------------------------------------------------ */

static void
test_otel_handler_count(void)
{
	GObject *m;
	const gchar *const *handlers;
	guint count = 0;

	m = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 10);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params for all handlers                               */
/* ------------------------------------------------------------------ */

static void
test_otel_handler_params_start_span(void)
{
	GObject *m;
	const PodHandlerParamInfo *params;
	guint n_params = 0;

	m = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "start_span", &n_params);
	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 5);
	g_assert_cmpstr(params[0].name, ==, "name");
	g_assert_true(params[0].required);
	g_assert_false(params[1].required); /* trace_id optional */
	g_object_unref(m);
}

static void
test_otel_handler_params_end_span(void)
{
	GObject *m;
	const PodHandlerParamInfo *params;
	guint n_params = 0;

	m = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "end_span", &n_params);
	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 4);
	g_assert_cmpstr(params[0].name, ==, "span_id");
	g_assert_true(params[0].required);
	g_object_unref(m);
}

static void
test_otel_handler_params_add_event(void)
{
	GObject *m;
	const PodHandlerParamInfo *params;
	guint n_params = 0;

	m = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "add_event", &n_params);
	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 3);
	g_assert_true(params[0].required); /* span_id */
	g_assert_true(params[1].required); /* name */
	g_object_unref(m);
}

static void
test_otel_handler_params_set_attribute(void)
{
	GObject *m;
	const PodHandlerParamInfo *params;
	guint n_params = 0;

	m = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "set_attribute", &n_params);
	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 4);
	g_assert_true(params[0].required); /* span_id */
	g_assert_true(params[1].required); /* key */
	g_assert_true(params[2].required); /* value */
	g_assert_false(params[3].required); /* type */
	g_object_unref(m);
}

static void
test_otel_handler_params_record_span(void)
{
	GObject *m;
	const PodHandlerParamInfo *params;
	guint n_params = 0;

	m = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "record_span", &n_params);
	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 5);
	g_assert_true(params[0].required); /* name */
	g_assert_true(params[1].required); /* duration_ms */
	g_object_unref(m);
}

static void
test_otel_handler_params_emit_counter(void)
{
	GObject *m;
	const PodHandlerParamInfo *params;
	guint n_params = 0;

	m = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "emit_counter", &n_params);
	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 5);
	g_assert_true(params[0].required); /* name */
	g_assert_true(params[1].required); /* value */
	g_object_unref(m);
}

static void
test_otel_handler_params_emit_gauge(void)
{
	GObject *m;
	const PodHandlerParamInfo *params;
	guint n_params = 0;

	m = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "emit_gauge", &n_params);
	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 5);
	g_assert_true(params[0].required);
	g_assert_true(params[1].required);
	g_object_unref(m);
}

static void
test_otel_handler_params_emit_histogram(void)
{
	GObject *m;
	const PodHandlerParamInfo *params;
	guint n_params = 0;

	m = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "emit_histogram", &n_params);
	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 6);
	g_assert_true(params[0].required); /* name */
	g_assert_true(params[1].required); /* value */
	g_assert_false(params[5].required); /* bounds */
	g_object_unref(m);
}

static void
test_otel_handler_params_emit_log(void)
{
	GObject *m;
	const PodHandlerParamInfo *params;
	guint n_params = 0;

	m = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "emit_log", &n_params);
	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, ==, 5);
	g_assert_cmpstr(params[0].name, ==, "body");
	g_assert_true(params[0].required);
	g_object_unref(m);
}

static void
test_otel_handler_params_flush(void)
{
	GObject *m;
	const PodHandlerParamInfo *params;
	guint n_params = 99;

	m = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "flush", &n_params);
	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_otel_activate(void)
{
	GObject *m;
	gboolean ret;

	m = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	ret = pod_module_activate(POD_MODULE(m));
	g_assert_true(ret);
	pod_module_deactivate(POD_MODULE(m));
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: trace ID generation (32 hex chars)                            */
/* ------------------------------------------------------------------ */

static void
test_otel_trace_id_generation(void)
{
	gchar *tid;
	gsize  len;
	gsize  i;

	tid = generate_trace_id();
	g_assert_nonnull(tid);

	len = strlen(tid);
	g_assert_cmpuint(len, ==, 32);

	for (i = 0; i < len; i++)
		g_assert_true(g_ascii_isxdigit(tid[i]));

	g_free(tid);
}

/* ------------------------------------------------------------------ */
/* Test: span ID generation (16 hex chars)                             */
/* ------------------------------------------------------------------ */

static void
test_otel_span_id_generation(void)
{
	gchar *sid;
	gsize  len;
	gsize  i;

	sid = generate_span_id();
	g_assert_nonnull(sid);

	len = strlen(sid);
	g_assert_cmpuint(len, ==, 16);

	for (i = 0; i < len; i++)
		g_assert_true(g_ascii_isxdigit(sid[i]));

	g_free(sid);
}

/* ------------------------------------------------------------------ */
/* Test: IDs are unique across calls                                   */
/* ------------------------------------------------------------------ */

static void
test_otel_id_uniqueness(void)
{
	gchar *a, *b;

	a = generate_trace_id();
	b = generate_trace_id();
	/* Extremely unlikely to collide */
	g_assert_cmpstr(a, !=, b);
	g_free(a);
	g_free(b);

	a = generate_span_id();
	b = generate_span_id();
	g_assert_cmpstr(a, !=, b);
	g_free(a);
	g_free(b);
}

/* ------------------------------------------------------------------ */
/* Test: OTLP JSON traces payload structure                            */
/* ------------------------------------------------------------------ */

static void
test_otel_otlp_traces_json(void)
{
	PodOtelModule *self;
	JsonArray     *spans;
	JsonObject    *span_obj;
	JsonNode      *payload;
	JsonObject    *root;
	JsonArray     *resource_spans;
	JsonObject    *rs;
	JsonObject    *resource;
	JsonArray     *scope_spans;
	JsonObject    *ss;
	JsonObject    *scope;
	gchar         *json_str;

	self = (PodOtelModule *)g_object_new(POD_TYPE_OTEL_MODULE, NULL);

	/* Build a minimal span object */
	span_obj = json_object_new();
	json_object_set_string_member(span_obj, "traceId",
		"0123456789abcdef0123456789abcdef");
	json_object_set_string_member(span_obj, "spanId",
		"0123456789abcdef");
	json_object_set_string_member(span_obj, "name", "test-span");
	json_object_set_int_member(span_obj, "kind", 1);
	json_object_set_string_member(span_obj, "startTimeUnixNano", "1000");
	json_object_set_string_member(span_obj, "endTimeUnixNano", "2000");

	spans = json_array_new();
	json_array_add_object_element(spans, span_obj);

	payload = build_traces_payload(self, spans);
	g_assert_nonnull(payload);

	root = json_node_get_object(payload);
	g_assert_nonnull(root);

	/* Verify structure: resourceSpans[0].resource.attributes */
	resource_spans = json_object_get_array_member(root, "resourceSpans");
	g_assert_nonnull(resource_spans);
	g_assert_cmpuint(json_array_get_length(resource_spans), ==, 1);

	rs = json_array_get_object_element(resource_spans, 0);
	resource = json_object_get_object_member(rs, "resource");
	g_assert_nonnull(resource);
	g_assert_true(json_object_has_member(resource, "attributes"));

	/* Verify structure: scopeSpans[0].scope.name */
	scope_spans = json_object_get_array_member(rs, "scopeSpans");
	g_assert_nonnull(scope_spans);
	g_assert_cmpuint(json_array_get_length(scope_spans), ==, 1);

	ss = json_array_get_object_element(scope_spans, 0);
	scope = json_object_get_object_member(ss, "scope");
	g_assert_nonnull(scope);
	g_assert_cmpstr(json_object_get_string_member(scope, "name"),
	                ==, OTEL_SCOPE_NAME);

	/* Verify spans array is present */
	g_assert_true(json_object_has_member(ss, "spans"));
	g_assert_cmpuint(
		json_array_get_length(json_object_get_array_member(ss, "spans")),
		==, 1);

	/* Verify it serializes to valid JSON */
	json_str = json_node_to_string(payload);
	g_assert_nonnull(json_str);
	g_assert_true(strstr(json_str, "resourceSpans") != NULL);
	g_assert_true(strstr(json_str, "test-span") != NULL);
	g_free(json_str);

	json_array_unref(spans);
	json_node_unref(payload);
	g_object_unref(self);
}

/* ------------------------------------------------------------------ */
/* Test: OTLP JSON metrics payload structure                           */
/* ------------------------------------------------------------------ */

static void
test_otel_otlp_metrics_json(void)
{
	PodOtelModule *self;
	JsonArray     *metrics;
	JsonObject    *metric_obj;
	JsonNode      *payload;
	JsonObject    *root;
	JsonArray     *resource_metrics;
	JsonObject    *rm;
	JsonArray     *scope_metrics;
	gchar         *json_str;

	self = (PodOtelModule *)g_object_new(POD_TYPE_OTEL_MODULE, NULL);

	metric_obj = json_object_new();
	json_object_set_string_member(metric_obj, "name", "test_counter");

	metrics = json_array_new();
	json_array_add_object_element(metrics, metric_obj);

	payload = build_metrics_payload(self, metrics);
	g_assert_nonnull(payload);

	root = json_node_get_object(payload);
	resource_metrics = json_object_get_array_member(root, "resourceMetrics");
	g_assert_nonnull(resource_metrics);
	g_assert_cmpuint(json_array_get_length(resource_metrics), ==, 1);

	rm = json_array_get_object_element(resource_metrics, 0);
	scope_metrics = json_object_get_array_member(rm, "scopeMetrics");
	g_assert_nonnull(scope_metrics);
	g_assert_cmpuint(json_array_get_length(scope_metrics), ==, 1);

	json_str = json_node_to_string(payload);
	g_assert_true(strstr(json_str, "resourceMetrics") != NULL);
	g_assert_true(strstr(json_str, "test_counter") != NULL);
	g_free(json_str);

	json_array_unref(metrics);
	json_node_unref(payload);
	g_object_unref(self);
}

/* ------------------------------------------------------------------ */
/* Test: OTLP JSON logs payload structure                              */
/* ------------------------------------------------------------------ */

static void
test_otel_otlp_logs_json(void)
{
	PodOtelModule *self;
	JsonArray     *logs;
	JsonObject    *log_obj;
	JsonNode      *payload;
	JsonObject    *root;
	JsonArray     *resource_logs;
	JsonObject    *rl;
	JsonArray     *scope_logs;
	gchar         *json_str;

	self = (PodOtelModule *)g_object_new(POD_TYPE_OTEL_MODULE, NULL);

	log_obj = json_object_new();
	json_object_set_string_member(log_obj, "body", "test log message");

	logs = json_array_new();
	json_array_add_object_element(logs, log_obj);

	payload = build_logs_payload(self, logs);
	g_assert_nonnull(payload);

	root = json_node_get_object(payload);
	resource_logs = json_object_get_array_member(root, "resourceLogs");
	g_assert_nonnull(resource_logs);
	g_assert_cmpuint(json_array_get_length(resource_logs), ==, 1);

	rl = json_array_get_object_element(resource_logs, 0);
	scope_logs = json_object_get_array_member(rl, "scopeLogs");
	g_assert_nonnull(scope_logs);
	g_assert_cmpuint(json_array_get_length(scope_logs), ==, 1);

	json_str = json_node_to_string(payload);
	g_assert_true(strstr(json_str, "resourceLogs") != NULL);
	g_assert_true(strstr(json_str, "test log message") != NULL);
	g_free(json_str);

	json_array_unref(logs);
	json_node_unref(payload);
	g_object_unref(self);
}

/* ------------------------------------------------------------------ */
/* Helper: build a{sv} params dict                                     */
/* ------------------------------------------------------------------ */

static GVariant *
make_params(const gchar *first_key, ...)
{
	GVariantBuilder builder;
	va_list         args;
	const gchar    *key;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

	va_start(args, first_key);
	key = first_key;
	while (key != NULL)
	{
		const gchar *val = va_arg(args, const gchar *);
		g_variant_builder_add(&builder, "{sv}", key,
		                      g_variant_new_string(val));
		key = va_arg(args, const gchar *);
	}
	va_end(args);

	/* the handler takes it (transfer none): see pod-test-variant.h */
	return pod_test_variant_owned(g_variant_builder_end(&builder));
}

/* ------------------------------------------------------------------ */
/* Test: span lifecycle — start, add_event, set_attribute, end         */
/* ------------------------------------------------------------------ */

static void
test_otel_span_lifecycle(void)
{
	GObject         *m;
	PodEventHandler *handler;
	GVariant        *params;
	GVariant        *result = NULL;
	gboolean         ret;
	const gchar     *span_id;
	const gchar     *trace_id;
	gchar           *span_id_copy;

	m       = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	/* 1. start_span */
	params = make_params("name", "test-lifecycle-span",
	                     "kind", "SERVER", NULL);
	ret = pod_event_handler_handle_event(handler, "start_span",
	                                     NULL, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	/* Extract trace_id and span_id from result */
	{
		GVariant *v;

		v = g_variant_lookup_value(result, "trace_id", G_VARIANT_TYPE_STRING);
		g_assert_nonnull(v);
		trace_id = g_variant_get_string(v, NULL);
		g_assert_cmpuint(strlen(trace_id), ==, 32);
		g_variant_unref(v);

		v = g_variant_lookup_value(result, "span_id", G_VARIANT_TYPE_STRING);
		g_assert_nonnull(v);
		span_id = g_variant_get_string(v, NULL);
		g_assert_cmpuint(strlen(span_id), ==, 16);
		span_id_copy = g_strdup(span_id);
		g_variant_unref(v);

		v = g_variant_lookup_value(result, "start_time", G_VARIANT_TYPE_STRING);
		g_assert_nonnull(v);
		g_variant_unref(v);
	}
	g_variant_unref(result);
	result = NULL;

	/* 2. add_event */
	params = make_params("span_id", span_id_copy,
	                     "name", "checkpoint-reached", NULL);
	ret = pod_event_handler_handle_event(handler, "add_event",
	                                     NULL, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);
	{
		GVariant *v;

		v = g_variant_lookup_value(result, "success", G_VARIANT_TYPE_BOOLEAN);
		g_assert_nonnull(v);
		g_assert_true(g_variant_get_boolean(v));
		g_variant_unref(v);
	}
	g_variant_unref(result);
	result = NULL;

	/* 3. set_attribute */
	params = make_params("span_id", span_id_copy,
	                     "key", "http.method",
	                     "value", "GET", NULL);
	ret = pod_event_handler_handle_event(handler, "set_attribute",
	                                     NULL, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);
	g_variant_unref(result);
	result = NULL;

	/* 4. end_span */
	params = make_params("span_id", span_id_copy,
	                     "status", "OK", NULL);
	ret = pod_event_handler_handle_event(handler, "end_span",
	                                     NULL, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);
	{
		GVariant *v;

		v = g_variant_lookup_value(result, "success", G_VARIANT_TYPE_BOOLEAN);
		g_assert_nonnull(v);
		g_assert_true(g_variant_get_boolean(v));
		g_variant_unref(v);

		v = g_variant_lookup_value(result, "duration_ns", G_VARIANT_TYPE_INT64);
		g_assert_nonnull(v);
		g_assert_cmpint(g_variant_get_int64(v), >=, 0);
		g_variant_unref(v);
	}
	g_variant_unref(result);

	/* Verify span moved to pending_spans */
	{
		PodOtelModule *self = POD_OTEL_MODULE(m);
		g_assert_cmpuint(json_array_get_length(self->pending_spans), ==, 1);
		g_assert_cmpuint(g_hash_table_size(self->active_spans), ==, 0);
	}

	g_free(span_id_copy);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: duration calculation is non-negative                          */
/* ------------------------------------------------------------------ */

static void
test_otel_duration_calculation(void)
{
	GObject         *m;
	PodEventHandler *handler;
	GVariant        *params;
	GVariant        *result = NULL;
	gboolean         ret;
	gchar           *span_id_copy;

	m       = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	/* Start span */
	params = make_params("name", "duration-test", NULL);
	ret = pod_event_handler_handle_event(handler, "start_span",
	                                     NULL, params, &result);
	g_assert_true(ret);
	{
		GVariant *v;
		v = g_variant_lookup_value(result, "span_id", G_VARIANT_TYPE_STRING);
		span_id_copy = g_strdup(g_variant_get_string(v, NULL));
		g_variant_unref(v);
	}
	g_variant_unref(result);
	result = NULL;

	/* Small delay to ensure duration > 0 */
	g_usleep(1000); /* 1ms */

	/* End span */
	params = make_params("span_id", span_id_copy, NULL);
	ret = pod_event_handler_handle_event(handler, "end_span",
	                                     NULL, params, &result);
	g_assert_true(ret);
	{
		GVariant *v;
		gint64 dur;

		v = g_variant_lookup_value(result, "duration_ns", G_VARIANT_TYPE_INT64);
		dur = g_variant_get_int64(v);
		/* Duration should be at least 1000 ns (we slept 1ms = 1000000ns) */
		g_assert_cmpint(dur, >, 0);
		g_variant_unref(v);
	}
	g_variant_unref(result);

	g_free(span_id_copy);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: record_span creates a complete span immediately               */
/* ------------------------------------------------------------------ */

static void
test_otel_record_span(void)
{
	GObject         *m;
	PodEventHandler *handler;
	GVariant        *params;
	GVariant        *result = NULL;
	gboolean         ret;

	m       = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	params = make_params("name", "quick-span",
	                     "duration_ms", "150.5",
	                     "status", "OK", NULL);
	ret = pod_event_handler_handle_event(handler, "record_span",
	                                     NULL, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *v;

		v = g_variant_lookup_value(result, "trace_id", G_VARIANT_TYPE_STRING);
		g_assert_nonnull(v);
		g_assert_cmpuint(strlen(g_variant_get_string(v, NULL)), ==, 32);
		g_variant_unref(v);

		v = g_variant_lookup_value(result, "span_id", G_VARIANT_TYPE_STRING);
		g_assert_nonnull(v);
		g_assert_cmpuint(strlen(g_variant_get_string(v, NULL)), ==, 16);
		g_variant_unref(v);

		v = g_variant_lookup_value(result, "success", G_VARIANT_TYPE_BOOLEAN);
		g_assert_nonnull(v);
		g_assert_true(g_variant_get_boolean(v));
		g_variant_unref(v);
	}

	/* Verify it went to pending_spans, not active_spans */
	{
		PodOtelModule *self = POD_OTEL_MODULE(m);
		g_assert_cmpuint(json_array_get_length(self->pending_spans), ==, 1);
		g_assert_cmpuint(g_hash_table_size(self->active_spans), ==, 0);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: emit_counter adds to pending metrics                          */
/* ------------------------------------------------------------------ */

static void
test_otel_emit_counter(void)
{
	GObject         *m;
	PodEventHandler *handler;
	GVariant        *params;
	GVariant        *result = NULL;
	gboolean         ret;
	PodOtelModule   *self;

	m       = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);
	self    = POD_OTEL_MODULE(m);

	params = make_params("name", "requests_total",
	                     "value", "42.0",
	                     "unit", "1",
	                     "description", "Total requests", NULL);
	ret = pod_event_handler_handle_event(handler, "emit_counter",
	                                     NULL, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	g_assert_cmpuint(json_array_get_length(self->pending_metrics), ==, 1);

	/* Verify the metric structure */
	{
		JsonObject *metric;
		JsonObject *sum_obj;

		metric = json_array_get_object_element(self->pending_metrics, 0);
		g_assert_cmpstr(json_object_get_string_member(metric, "name"),
		                ==, "requests_total");
		g_assert_cmpstr(json_object_get_string_member(metric, "unit"),
		                ==, "1");

		sum_obj = json_object_get_object_member(metric, "sum");
		g_assert_nonnull(sum_obj);
		g_assert_true(json_object_get_boolean_member(sum_obj, "isMonotonic"));
		g_assert_cmpint(json_object_get_int_member(sum_obj,
			"aggregationTemporality"), ==, 2);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: emit_gauge adds to pending metrics                            */
/* ------------------------------------------------------------------ */

static void
test_otel_emit_gauge(void)
{
	GObject         *m;
	PodEventHandler *handler;
	GVariant        *params;
	GVariant        *result = NULL;
	gboolean         ret;
	PodOtelModule   *self;

	m       = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);
	self    = POD_OTEL_MODULE(m);

	params = make_params("name", "temperature",
	                     "value", "98.6", NULL);
	ret = pod_event_handler_handle_event(handler, "emit_gauge",
	                                     NULL, params, &result);
	g_assert_true(ret);

	g_assert_cmpuint(json_array_get_length(self->pending_metrics), ==, 1);

	{
		JsonObject *metric;
		metric = json_array_get_object_element(self->pending_metrics, 0);
		g_assert_true(json_object_has_member(metric, "gauge"));
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: emit_histogram adds to pending metrics                        */
/* ------------------------------------------------------------------ */

static void
test_otel_emit_histogram(void)
{
	GObject         *m;
	PodEventHandler *handler;
	GVariant        *params;
	GVariant        *result = NULL;
	gboolean         ret;
	PodOtelModule   *self;

	m       = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);
	self    = POD_OTEL_MODULE(m);

	params = make_params("name", "response_time",
	                     "value", "123.4",
	                     "unit", "ms",
	                     "bounds", "10,50,100,250,500", NULL);
	ret = pod_event_handler_handle_event(handler, "emit_histogram",
	                                     NULL, params, &result);
	g_assert_true(ret);

	g_assert_cmpuint(json_array_get_length(self->pending_metrics), ==, 1);

	{
		JsonObject *metric;
		JsonObject *hist;
		JsonArray  *dps;
		JsonObject *dp;

		metric = json_array_get_object_element(self->pending_metrics, 0);
		g_assert_true(json_object_has_member(metric, "histogram"));

		hist = json_object_get_object_member(metric, "histogram");
		dps  = json_object_get_array_member(hist, "dataPoints");
		g_assert_cmpuint(json_array_get_length(dps), ==, 1);

		dp = json_array_get_object_element(dps, 0);
		g_assert_true(json_object_has_member(dp, "explicitBounds"));
		g_assert_true(json_object_has_member(dp, "bucketCounts"));
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: emit_log adds to pending logs                                 */
/* ------------------------------------------------------------------ */

static void
test_otel_emit_log(void)
{
	GObject         *m;
	PodEventHandler *handler;
	GVariant        *params;
	GVariant        *result = NULL;
	gboolean         ret;
	PodOtelModule   *self;

	m       = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);
	self    = POD_OTEL_MODULE(m);

	params = make_params("body", "something happened",
	                     "severity", "WARN",
	                     "trace_id", "aabbccddaabbccddaabbccddaabbccdd",
	                     NULL);
	ret = pod_event_handler_handle_event(handler, "emit_log",
	                                     NULL, params, &result);
	g_assert_true(ret);

	g_assert_cmpuint(json_array_get_length(self->pending_logs), ==, 1);

	{
		JsonObject *log_rec;

		log_rec = json_array_get_object_element(self->pending_logs, 0);
		g_assert_cmpint(json_object_get_int_member(log_rec, "severityNumber"),
		                ==, OTEL_SEV_WARN);
		g_assert_cmpstr(json_object_get_string_member(log_rec, "severityText"),
		                ==, "WARN");
		g_assert_cmpstr(json_object_get_string_member(log_rec, "traceId"),
		                ==, "aabbccddaabbccddaabbccddaabbccdd");
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: flush with no data succeeds                                   */
/* ------------------------------------------------------------------ */

static void
test_otel_flush_empty(void)
{
	GObject         *m;
	PodEventHandler *handler;
	GVariant        *result = NULL;
	gboolean         ret;

	m       = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	ret = pod_event_handler_handle_event(handler, "flush",
	                                     NULL, NULL, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *v;

		v = g_variant_lookup_value(result, "success", G_VARIANT_TYPE_BOOLEAN);
		g_assert_nonnull(v);
		g_assert_true(g_variant_get_boolean(v));
		g_variant_unref(v);

		v = g_variant_lookup_value(result, "spans_flushed", G_VARIANT_TYPE_INT64);
		g_assert_nonnull(v);
		g_assert_cmpint(g_variant_get_int64(v), ==, 0);
		g_variant_unref(v);
	}

	g_variant_unref(result);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown event returns FALSE                                   */
/* ------------------------------------------------------------------ */

static void
test_otel_unknown_event(void)
{
	GObject         *m;
	PodEventHandler *handler;
	GVariant        *result = NULL;
	gboolean         ret;

	m       = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*unsupported event*");
	ret = pod_event_handler_handle_event(handler, "nonexistent",
	                                     NULL, NULL, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                          */
/* ------------------------------------------------------------------ */

static void
test_otel_unref(void)
{
	GObject *m;

	m = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_otel_multiple_instances(void)
{
	GObject *m1, *m2;

	m1 = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	m2 = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	g_assert_true(m1 != m2);

	/* Each has its own active_spans hash table */
	g_assert_true(POD_OTEL_MODULE(m1)->active_spans !=
	              POD_OTEL_MODULE(m2)->active_spans);

	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parse_kind_string covers all kinds                            */
/* ------------------------------------------------------------------ */

static void
test_otel_parse_kind_string(void)
{
	g_assert_cmpint(parse_kind_string(NULL), ==, OTEL_SPAN_KIND_INTERNAL);
	g_assert_cmpint(parse_kind_string("INTERNAL"), ==, OTEL_SPAN_KIND_INTERNAL);
	g_assert_cmpint(parse_kind_string("SERVER"), ==, OTEL_SPAN_KIND_SERVER);
	g_assert_cmpint(parse_kind_string("CLIENT"), ==, OTEL_SPAN_KIND_CLIENT);
	g_assert_cmpint(parse_kind_string("PRODUCER"), ==, OTEL_SPAN_KIND_PRODUCER);
	g_assert_cmpint(parse_kind_string("CONSUMER"), ==, OTEL_SPAN_KIND_CONSUMER);
	g_assert_cmpint(parse_kind_string("bogus"), ==, OTEL_SPAN_KIND_INTERNAL);
}

/* ------------------------------------------------------------------ */
/* Test: parse_status_string                                           */
/* ------------------------------------------------------------------ */

static void
test_otel_parse_status_string(void)
{
	g_assert_cmpint(parse_status_string(NULL), ==, OTEL_STATUS_OK);
	g_assert_cmpint(parse_status_string("OK"), ==, OTEL_STATUS_OK);
	g_assert_cmpint(parse_status_string("ERROR"), ==, OTEL_STATUS_ERROR);
	g_assert_cmpint(parse_status_string("UNSET"), ==, OTEL_STATUS_UNSET);
}

/* ------------------------------------------------------------------ */
/* Test: parse_severity_string                                         */
/* ------------------------------------------------------------------ */

static void
test_otel_parse_severity_string(void)
{
	g_assert_cmpint(parse_severity_string(NULL), ==, OTEL_SEV_INFO);
	g_assert_cmpint(parse_severity_string("TRACE"), ==, OTEL_SEV_TRACE);
	g_assert_cmpint(parse_severity_string("DEBUG"), ==, OTEL_SEV_DEBUG);
	g_assert_cmpint(parse_severity_string("INFO"), ==, OTEL_SEV_INFO);
	g_assert_cmpint(parse_severity_string("WARN"), ==, OTEL_SEV_WARN);
	g_assert_cmpint(parse_severity_string("ERROR"), ==, OTEL_SEV_ERROR);
	g_assert_cmpint(parse_severity_string("FATAL"), ==, OTEL_SEV_FATAL);
}

/* ------------------------------------------------------------------ */
/* Test: build_otlp_attributes produces correct format                 */
/* ------------------------------------------------------------------ */

static void
test_otel_build_otlp_attributes(void)
{
	JsonObject *attrs;
	JsonArray  *arr;
	JsonObject *first;
	JsonObject *val_obj;

	attrs = json_object_new();
	json_object_set_string_member(attrs, "http.method", "GET");
	json_object_set_int_member(attrs, "http.status_code", 200);

	arr = build_otlp_attributes(attrs);
	g_assert_nonnull(arr);
	g_assert_cmpuint(json_array_get_length(arr), ==, 2);

	/* Check first element structure */
	first = json_array_get_object_element(arr, 0);
	g_assert_true(json_object_has_member(first, "key"));
	g_assert_true(json_object_has_member(first, "value"));

	val_obj = json_object_get_object_member(first, "value");
	g_assert_nonnull(val_obj);
	/* Should have either stringValue or intValue */
	g_assert_true(json_object_has_member(val_obj, "stringValue") ||
	              json_object_has_member(val_obj, "intValue"));

	json_array_unref(arr);
	json_object_unref(attrs);
}

/* ------------------------------------------------------------------ */
/* Test: start_span with explicit trace_id uses it                     */
/* ------------------------------------------------------------------ */

static void
test_otel_start_span_explicit_trace_id(void)
{
	GObject         *m;
	PodEventHandler *handler;
	GVariant        *params;
	GVariant        *result = NULL;
	gboolean         ret;

	m       = g_object_new(POD_TYPE_OTEL_MODULE, NULL);
	handler = POD_EVENT_HANDLER(m);

	params = make_params("name", "explicit-trace",
	                     "trace_id", "aabbccddaabbccddaabbccddaabbccdd",
	                     NULL);
	ret = pod_event_handler_handle_event(handler, "start_span",
	                                     NULL, params, &result);
	g_assert_true(ret);
	g_assert_nonnull(result);

	{
		GVariant *v;

		v = g_variant_lookup_value(result, "trace_id", G_VARIANT_TYPE_STRING);
		g_assert_cmpstr(g_variant_get_string(v, NULL), ==,
		                "aabbccddaabbccddaabbccddaabbccdd");
		g_variant_unref(v);
	}

	g_variant_unref(result);
	/* Clean up: end the span so we don't leak */
	{
		PodOtelModule *self = POD_OTEL_MODULE(m);
		g_hash_table_remove_all(self->active_spans);
	}
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* The auto-flush timer reads the thread-default context               */
/*                                                                     */
/* This one is a handler, so it has no start(GMainContext *) to be     */
/* handed a context in: the timer is armed from                        */
/* PodModuleClass.activate, which takes none, and the engine does not  */
/* push its own around the call. NULL -- the thread-default -- is the  */
/* best available, and it is a real fix rather than a rename:          */
/* g_timeout_add() attaches to the *global default* context however    */
/* the thread-default is set, so under an embedded engine the          */
/* auto-flush never ran and spans, metrics and logs accumulated in     */
/* memory until something called otel->flush() by hand.                */
/*                                                                     */
/* Hence the push: it is exactly what the old spelling ignored.        */
/* ------------------------------------------------------------------ */

static void
test_otel_flush_timer_reads_the_thread_default(void)
{
	PodOtelModule *m;
	GMainContext  *context;
	GSource       *held;

	m = POD_OTEL_MODULE(g_object_new(POD_TYPE_OTEL_MODULE, NULL));
	g_assert_cmpuint(m->flush_interval_ms, >, 0);

	context = g_main_context_new();

	g_main_context_push_thread_default(context);
	g_assert_true(pod_module_activate(POD_MODULE(m)));
	g_main_context_pop_thread_default(context);

	pod_test_assert_source_on(m->flush_source, context);

	/*
	 * And deactivate really destroys it. Asked of a reference taken
	 * beforehand rather than of the field: a handle dropped without a
	 * destroy -- which is what g_source_remove() amounts to when it
	 * searches a context the source is not on -- leaves a live timer
	 * flushing into a deactivated module and a struct that reads NULL.
	 */
	held = g_source_ref(m->flush_source);
	pod_module_deactivate(POD_MODULE(m));
	g_assert_null(m->flush_source);
	pod_test_assert_source_destroyed(held);
	g_source_unref(held);

	g_main_context_unref(context);
	g_object_unref(m);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	/* Module lifecycle */
	g_test_add_func("/otel/type-registration",
	                test_otel_type_registration);
	g_test_add_func("/otel/type-stable",
	                test_otel_type_stable);
	g_test_add_func("/otel/instance-type",
	                test_otel_instance_type);
	g_test_add_func("/otel/get-name",
	                test_otel_get_name);
	g_test_add_func("/otel/get-description",
	                test_otel_get_description);
	g_test_add_func("/otel/get-help",
	                test_otel_get_help);
	g_test_add_func("/otel/get-config-example",
	                test_otel_get_config_example);
	g_test_add_func("/otel/activate",
	                test_otel_activate);
	g_test_add_func("/otel/unref",
	                test_otel_unref);
	g_test_add_func("/otel/multiple-instances",
	                test_otel_multiple_instances);

	/* Handler enumeration */
	g_test_add_func("/otel/supported-handlers",
	                test_otel_supported_handlers);
	g_test_add_func("/otel/handler-count",
	                test_otel_handler_count);
	g_test_add_func("/otel/unknown-event",
	                test_otel_unknown_event);

	/* Handler params for all 10 handlers */
	g_test_add_func("/otel/params/start-span",
	                test_otel_handler_params_start_span);
	g_test_add_func("/otel/params/end-span",
	                test_otel_handler_params_end_span);
	g_test_add_func("/otel/params/add-event",
	                test_otel_handler_params_add_event);
	g_test_add_func("/otel/params/set-attribute",
	                test_otel_handler_params_set_attribute);
	g_test_add_func("/otel/params/record-span",
	                test_otel_handler_params_record_span);
	g_test_add_func("/otel/params/emit-counter",
	                test_otel_handler_params_emit_counter);
	g_test_add_func("/otel/params/emit-gauge",
	                test_otel_handler_params_emit_gauge);
	g_test_add_func("/otel/params/emit-histogram",
	                test_otel_handler_params_emit_histogram);
	g_test_add_func("/otel/params/emit-log",
	                test_otel_handler_params_emit_log);
	g_test_add_func("/otel/params/flush",
	                test_otel_handler_params_flush);

	/* ID generation */
	g_test_add_func("/otel/trace-id-generation",
	                test_otel_trace_id_generation);
	g_test_add_func("/otel/span-id-generation",
	                test_otel_span_id_generation);
	g_test_add_func("/otel/id-uniqueness",
	                test_otel_id_uniqueness);

	/* OTLP JSON structure */
	g_test_add_func("/otel/otlp-traces-json",
	                test_otel_otlp_traces_json);
	g_test_add_func("/otel/otlp-metrics-json",
	                test_otel_otlp_metrics_json);
	g_test_add_func("/otel/otlp-logs-json",
	                test_otel_otlp_logs_json);

	/* Span lifecycle */
	g_test_add_func("/otel/span-lifecycle",
	                test_otel_span_lifecycle);
	g_test_add_func("/otel/duration-calculation",
	                test_otel_duration_calculation);
	g_test_add_func("/otel/start-span-explicit-trace-id",
	                test_otel_start_span_explicit_trace_id);

	/* Convenience handlers */
	g_test_add_func("/otel/record-span",
	                test_otel_record_span);
	g_test_add_func("/otel/emit-counter",
	                test_otel_emit_counter);
	g_test_add_func("/otel/emit-gauge",
	                test_otel_emit_gauge);
	g_test_add_func("/otel/emit-histogram",
	                test_otel_emit_histogram);
	g_test_add_func("/otel/emit-log",
	                test_otel_emit_log);
	g_test_add_func("/otel/flush-empty",
	                test_otel_flush_empty);

	/* Parsing helpers */
	g_test_add_func("/otel/parse-kind-string",
	                test_otel_parse_kind_string);
	g_test_add_func("/otel/parse-status-string",
	                test_otel_parse_status_string);
	g_test_add_func("/otel/parse-severity-string",
	                test_otel_parse_severity_string);
	g_test_add_func("/otel/build-otlp-attributes",
	                test_otel_build_otlp_attributes);

	g_test_add_func("/otel/flush-timer-reads-the-thread-default",
	                test_otel_flush_timer_reads_the_thread_default);

	return g_test_run();
}
