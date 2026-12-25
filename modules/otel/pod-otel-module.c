/*
 * pod-otel-module.c - OpenTelemetry OTLP HTTP JSON export handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Handles "start_span", "end_span", "add_event", "set_attribute",
 * "record_span", "emit_counter", "emit_gauge", "emit_histogram",
 * "emit_log", and "flush" events for OpenTelemetry observability.
 *
 * Implements OTLP HTTP JSON export directly using libsoup-3.0,
 * posting to /v1/traces, /v1/metrics, /v1/logs.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <json-glib/json-glib.h>
#include <libsoup/soup.h>

#include "pod-otel-module.h"

/* ------------------------------------------------------------------ */
/* Constants                                                          */
/* ------------------------------------------------------------------ */

#define OTEL_DEFAULT_ENDPOINT       "http://localhost:4318"
#define OTEL_DEFAULT_SERVICE_NAME   "podomation"
#define OTEL_DEFAULT_FLUSH_MS       5000
#define OTEL_DEFAULT_BATCH_SIZE     100
#define OTEL_SCOPE_NAME             "podomation-otel-module"

/* OTLP span kind values */
#define OTEL_SPAN_KIND_INTERNAL  1
#define OTEL_SPAN_KIND_SERVER    2
#define OTEL_SPAN_KIND_CLIENT    3
#define OTEL_SPAN_KIND_PRODUCER  4
#define OTEL_SPAN_KIND_CONSUMER  5

/* OTLP status codes */
#define OTEL_STATUS_UNSET  0
#define OTEL_STATUS_OK     1
#define OTEL_STATUS_ERROR  2

/* OTLP severity numbers */
#define OTEL_SEV_TRACE  1
#define OTEL_SEV_DEBUG  5
#define OTEL_SEV_INFO   9
#define OTEL_SEV_WARN   13
#define OTEL_SEV_ERROR  17
#define OTEL_SEV_FATAL  21

/* ------------------------------------------------------------------ */
/* OtelSpan — in-flight span storage                                  */
/* ------------------------------------------------------------------ */

typedef struct _OtelSpan {
	gchar      *trace_id;       /* 32 hex chars */
	gchar      *span_id;        /* 16 hex chars */
	gchar      *parent_span_id; /* 16 hex chars or NULL */
	gchar      *name;
	gint        kind;           /* OTEL_SPAN_KIND_* */
	gint64      start_time_ns;
	JsonArray  *events;         /* array of event objects */
	JsonObject *attributes;     /* key -> {stringValue: v} etc */
} OtelSpan;

static void
otel_span_free(gpointer data)
{
	OtelSpan *span = (OtelSpan *)data;

	if (span == NULL)
		return;

	g_free(span->trace_id);
	g_free(span->span_id);
	g_free(span->parent_span_id);
	g_free(span->name);
	if (span->events != NULL)
		json_array_unref(span->events);
	if (span->attributes != NULL)
		json_object_unref(span->attributes);
	g_free(span);
}

/* ------------------------------------------------------------------ */
/* PodOtelModule instance                                             */
/* ------------------------------------------------------------------ */

struct _PodOtelModule
{
	PodModule       parent_instance;
	gchar          *endpoint;         /* default "http://localhost:4318" */
	gchar          *service_name;     /* default "podomation" */
	SoupSession    *session;
	GHashTable     *active_spans;     /* span_id -> OtelSpan* */
	JsonArray      *pending_spans;    /* completed spans not yet exported */
	JsonArray      *pending_metrics;
	JsonArray      *pending_logs;
	guint           flush_interval_ms;
	GSource        *flush_source;
	guint64         spans_exported;
	guint64         metrics_exported;
	guint64         logs_exported;
};

/* Forward declaration for interface init */
static void pod_otel_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodOtelModule, pod_otel_module, POD_TYPE_MODULE,
	G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
	                      pod_otel_module_event_handler_init))

/* Supported handler names */
static const gchar *const supported_handlers[] = {
	"start_span",
	"end_span",
	"add_event",
	"set_attribute",
	"record_span",
	"emit_counter",
	"emit_gauge",
	"emit_histogram",
	"emit_log",
	"flush",
	NULL
};

/* ------------------------------------------------------------------ */
/* ID generation helpers                                              */
/* ------------------------------------------------------------------ */

/*
 * generate_hex_id:
 * @n_bytes: number of random bytes (16 for trace_id, 8 for span_id)
 *
 * Generates a hex string of length n_bytes*2 using g_random_int().
 *
 * Returns: (transfer full): hex string. Free with g_free().
 */
static gchar *
generate_hex_id(guint n_bytes)
{
	GString *hex;
	guint    i;

	hex = g_string_sized_new(n_bytes * 2 + 1);

	for (i = 0; i < n_bytes; i++)
	{
		guint8 byte = (guint8)(g_random_int() & 0xFF);
		g_string_append_printf(hex, "%02x", byte);
	}

	return g_string_free(hex, FALSE);
}

static gchar *
generate_trace_id(void)
{
	return generate_hex_id(16);
}

static gchar *
generate_span_id(void)
{
	return generate_hex_id(8);
}

/* ------------------------------------------------------------------ */
/* Time helpers                                                       */
/* ------------------------------------------------------------------ */

static gint64
get_time_ns(void)
{
	return g_get_real_time() * 1000;
}

/* ------------------------------------------------------------------ */
/* OTLP JSON building helpers                                         */
/* ------------------------------------------------------------------ */

/*
 * parse_kind_string:
 * @kind_str: (nullable): one of "INTERNAL", "SERVER", "CLIENT",
 *   "PRODUCER", "CONSUMER"
 *
 * Returns: OTLP integer kind value (defaults to INTERNAL)
 */
static gint
parse_kind_string(const gchar *kind_str)
{
	if (kind_str == NULL)
		return OTEL_SPAN_KIND_INTERNAL;
	if (g_ascii_strcasecmp(kind_str, "SERVER") == 0)
		return OTEL_SPAN_KIND_SERVER;
	if (g_ascii_strcasecmp(kind_str, "CLIENT") == 0)
		return OTEL_SPAN_KIND_CLIENT;
	if (g_ascii_strcasecmp(kind_str, "PRODUCER") == 0)
		return OTEL_SPAN_KIND_PRODUCER;
	if (g_ascii_strcasecmp(kind_str, "CONSUMER") == 0)
		return OTEL_SPAN_KIND_CONSUMER;
	return OTEL_SPAN_KIND_INTERNAL;
}

/*
 * parse_status_string:
 * @status_str: (nullable): one of "OK", "ERROR", "UNSET"
 *
 * Returns: OTLP integer status code
 */
static gint
parse_status_string(const gchar *status_str)
{
	if (status_str == NULL)
		return OTEL_STATUS_OK;
	if (g_ascii_strcasecmp(status_str, "ERROR") == 0)
		return OTEL_STATUS_ERROR;
	if (g_ascii_strcasecmp(status_str, "UNSET") == 0)
		return OTEL_STATUS_UNSET;
	return OTEL_STATUS_OK;
}

/*
 * parse_severity_string:
 * @sev_str: (nullable): one of "TRACE", "DEBUG", "INFO", "WARN",
 *   "ERROR", "FATAL"
 *
 * Returns: OTLP severity number
 */
static gint
parse_severity_string(const gchar *sev_str)
{
	if (sev_str == NULL)
		return OTEL_SEV_INFO;
	if (g_ascii_strcasecmp(sev_str, "TRACE") == 0)
		return OTEL_SEV_TRACE;
	if (g_ascii_strcasecmp(sev_str, "DEBUG") == 0)
		return OTEL_SEV_DEBUG;
	if (g_ascii_strcasecmp(sev_str, "WARN") == 0)
		return OTEL_SEV_WARN;
	if (g_ascii_strcasecmp(sev_str, "ERROR") == 0)
		return OTEL_SEV_ERROR;
	if (g_ascii_strcasecmp(sev_str, "FATAL") == 0)
		return OTEL_SEV_FATAL;
	return OTEL_SEV_INFO;
}

/*
 * severity_to_text:
 * @sev: OTLP severity number
 *
 * Returns: (transfer none): severity text string
 */
static const gchar *
severity_to_text(gint sev)
{
	switch (sev)
	{
	case OTEL_SEV_TRACE: return "TRACE";
	case OTEL_SEV_DEBUG: return "DEBUG";
	case OTEL_SEV_WARN:  return "WARN";
	case OTEL_SEV_ERROR: return "ERROR";
	case OTEL_SEV_FATAL: return "FATAL";
	default:             return "INFO";
	}
}

/*
 * parse_attributes_json:
 * @json_str: (nullable): a JSON string of key:value pairs
 *
 * Parses a JSON object string into a JsonObject.
 *
 * Returns: (transfer full) (nullable): a JsonObject, or %NULL
 */
static JsonObject *
parse_attributes_json(const gchar *json_str)
{
	JsonParser *parser;
	JsonNode   *root;
	JsonObject *obj;
	GError     *error = NULL;

	if (json_str == NULL || json_str[0] == '\0')
		return NULL;

	parser = json_parser_new();
	if (!json_parser_load_from_data(parser, json_str, -1, &error))
	{
		g_warning("OTel: failed to parse attributes JSON: %s", error->message);
		g_error_free(error);
		g_object_unref(parser);
		return NULL;
	}

	root = json_parser_get_root(parser);
	if (root == NULL || json_node_get_node_type(root) != JSON_NODE_OBJECT)
	{
		g_warning("OTel: attributes JSON is not an object");
		g_object_unref(parser);
		return NULL;
	}

	obj = json_node_dup_object(root);
	g_object_unref(parser);
	return obj;
}

/*
 * build_otlp_attributes:
 * @attrs: (nullable): a JsonObject with string keys and values
 *
 * Converts a simple {key: value} object into OTLP attribute array format:
 * [{"key": "k", "value": {"stringValue": "v"}}, ...]
 *
 * Returns: (transfer full): a JsonArray of OTLP attribute objects
 */
static JsonArray *
build_otlp_attributes(JsonObject *attrs)
{
	JsonArray *arr;

	arr = json_array_new();

	if (attrs != NULL)
	{
		GList   *members;
		GList   *l;

		members = json_object_get_members(attrs);
		for (l = members; l != NULL; l = l->next)
		{
			const gchar *key = (const gchar *)l->data;
			JsonNode    *val_node;
			JsonObject  *attr_obj;
			JsonObject  *val_obj;

			val_node = json_object_get_member(attrs, key);
			attr_obj = json_object_new();
			val_obj  = json_object_new();

			json_object_set_string_member(attr_obj, "key", key);

			if (val_node != NULL && json_node_get_value_type(val_node) == G_TYPE_INT64)
			{
				json_object_set_int_member(val_obj, "intValue",
				                           json_node_get_int(val_node));
			}
			else if (val_node != NULL && json_node_get_value_type(val_node) == G_TYPE_DOUBLE)
			{
				json_object_set_double_member(val_obj, "doubleValue",
				                              json_node_get_double(val_node));
			}
			else if (val_node != NULL && json_node_get_value_type(val_node) == G_TYPE_BOOLEAN)
			{
				json_object_set_boolean_member(val_obj, "boolValue",
				                               json_node_get_boolean(val_node));
			}
			else
			{
				const gchar *sval = "";
				if (val_node != NULL && json_node_get_value_type(val_node) == G_TYPE_STRING)
					sval = json_node_get_string(val_node);
				json_object_set_string_member(val_obj, "stringValue", sval);
			}

			json_object_set_object_member(attr_obj, "value", val_obj);
			json_array_add_object_element(arr, attr_obj);
		}
		g_list_free(members);
	}

	return arr;
}

/*
 * build_resource_object:
 * @service_name: the service.name value
 *
 * Returns: (transfer full): a JsonObject for "resource"
 */
static JsonObject *
build_resource_object(const gchar *service_name)
{
	JsonObject *resource;
	JsonArray  *attrs;
	JsonObject *attr;
	JsonObject *val;

	resource = json_object_new();
	attrs    = json_array_new();
	attr     = json_object_new();
	val      = json_object_new();

	json_object_set_string_member(attr, "key", "service.name");
	json_object_set_string_member(val, "stringValue", service_name);
	json_object_set_object_member(attr, "value", val);
	json_array_add_object_element(attrs, attr);
	json_object_set_array_member(resource, "attributes", attrs);

	return resource;
}

/*
 * build_scope_object:
 *
 * Returns: (transfer full): a JsonObject for "scope"
 */
static JsonObject *
build_scope_object(void)
{
	JsonObject *scope;

	scope = json_object_new();
	json_object_set_string_member(scope, "name", OTEL_SCOPE_NAME);
	return scope;
}

/* ------------------------------------------------------------------ */
/* OTLP JSON export: traces                                           */
/* ------------------------------------------------------------------ */

/*
 * build_span_json:
 * @span: the completed OtelSpan
 * @end_time_ns: span end time
 * @status_code: OTLP status code
 * @status_message: (nullable): optional status message
 * @extra_attrs: (nullable): additional attributes to merge
 *
 * Builds a single span JSON object in OTLP format.
 *
 * Returns: (transfer full): a JsonObject
 */
static JsonObject *
build_span_json(OtelSpan    *span,
                gint64       end_time_ns,
                gint         status_code,
                const gchar *status_message,
                JsonObject  *extra_attrs)
{
	JsonObject *obj;
	JsonObject *status;
	JsonArray  *attrs_arr;
	gchar       start_buf[32];
	gchar       end_buf[32];

	obj = json_object_new();

	json_object_set_string_member(obj, "traceId", span->trace_id);
	json_object_set_string_member(obj, "spanId", span->span_id);
	if (span->parent_span_id != NULL)
		json_object_set_string_member(obj, "parentSpanId", span->parent_span_id);
	json_object_set_string_member(obj, "name", span->name);
	json_object_set_int_member(obj, "kind", span->kind);

	g_snprintf(start_buf, sizeof(start_buf), "%" G_GINT64_FORMAT, span->start_time_ns);
	g_snprintf(end_buf, sizeof(end_buf), "%" G_GINT64_FORMAT, end_time_ns);
	json_object_set_string_member(obj, "startTimeUnixNano", start_buf);
	json_object_set_string_member(obj, "endTimeUnixNano", end_buf);

	/* Merge span attributes and extra_attrs */
	{
		JsonObject *merged;

		merged = json_object_new();
		if (span->attributes != NULL)
		{
			GList *members = json_object_get_members(span->attributes);
			GList *l;
			for (l = members; l != NULL; l = l->next)
			{
				const gchar *k = (const gchar *)l->data;
				JsonNode *v = json_object_dup_member(span->attributes, k);
				json_object_set_member(merged, k, v);
			}
			g_list_free(members);
		}
		if (extra_attrs != NULL)
		{
			GList *members = json_object_get_members(extra_attrs);
			GList *l;
			for (l = members; l != NULL; l = l->next)
			{
				const gchar *k = (const gchar *)l->data;
				JsonNode *v = json_object_dup_member(extra_attrs, k);
				json_object_set_member(merged, k, v);
			}
			g_list_free(members);
		}

		attrs_arr = build_otlp_attributes(merged);
		json_object_unref(merged);
	}
	json_object_set_array_member(obj, "attributes", attrs_arr);

	/* Events */
	if (span->events != NULL && json_array_get_length(span->events) > 0)
	{
		json_object_set_array_member(obj, "events",
		                             json_array_ref(span->events));
	}

	/* Status */
	status = json_object_new();
	json_object_set_int_member(status, "code", status_code);
	if (status_message != NULL)
		json_object_set_string_member(status, "message", status_message);
	json_object_set_object_member(obj, "status", status);

	return obj;
}

/*
 * build_traces_payload:
 * @self: the module instance
 * @spans: a JsonArray of span objects
 *
 * Wraps span objects in the full OTLP /v1/traces payload.
 *
 * Returns: (transfer full): a JsonNode (root of the payload)
 */
static JsonNode *
build_traces_payload(PodOtelModule *self,
                     JsonArray     *spans)
{
	JsonObject *root;
	JsonArray  *resource_spans_arr;
	JsonObject *resource_span;
	JsonArray  *scope_spans_arr;
	JsonObject *scope_span;
	JsonNode   *node;

	root                = json_object_new();
	resource_spans_arr  = json_array_new();
	resource_span       = json_object_new();
	scope_spans_arr     = json_array_new();
	scope_span          = json_object_new();

	json_object_set_object_member(scope_span, "scope", build_scope_object());
	json_object_set_array_member(scope_span, "spans", json_array_ref(spans));
	json_array_add_object_element(scope_spans_arr, scope_span);

	json_object_set_object_member(resource_span, "resource",
	                              build_resource_object(self->service_name));
	json_object_set_array_member(resource_span, "scopeSpans", scope_spans_arr);
	json_array_add_object_element(resource_spans_arr, resource_span);

	json_object_set_array_member(root, "resourceSpans", resource_spans_arr);

	node = json_node_new(JSON_NODE_OBJECT);
	json_node_set_object(node, root);
	json_object_unref(root);
	return node;
}

/* ------------------------------------------------------------------ */
/* OTLP JSON export: metrics                                          */
/* ------------------------------------------------------------------ */

/*
 * build_metrics_payload:
 * @self: the module instance
 * @metrics: a JsonArray of metric objects
 *
 * Returns: (transfer full): a JsonNode
 */
static JsonNode *
build_metrics_payload(PodOtelModule *self,
                      JsonArray     *metrics)
{
	JsonObject *root;
	JsonArray  *resource_metrics_arr;
	JsonObject *resource_metric;
	JsonArray  *scope_metrics_arr;
	JsonObject *scope_metric;
	JsonNode   *node;

	root                  = json_object_new();
	resource_metrics_arr  = json_array_new();
	resource_metric       = json_object_new();
	scope_metrics_arr     = json_array_new();
	scope_metric          = json_object_new();

	json_object_set_object_member(scope_metric, "scope", build_scope_object());
	json_object_set_array_member(scope_metric, "metrics", json_array_ref(metrics));
	json_array_add_object_element(scope_metrics_arr, scope_metric);

	json_object_set_object_member(resource_metric, "resource",
	                              build_resource_object(self->service_name));
	json_object_set_array_member(resource_metric, "scopeMetrics", scope_metrics_arr);
	json_array_add_object_element(resource_metrics_arr, resource_metric);

	json_object_set_array_member(root, "resourceMetrics", resource_metrics_arr);

	node = json_node_new(JSON_NODE_OBJECT);
	json_node_set_object(node, root);
	json_object_unref(root);
	return node;
}

/* ------------------------------------------------------------------ */
/* OTLP JSON export: logs                                             */
/* ------------------------------------------------------------------ */

/*
 * build_logs_payload:
 * @self: the module instance
 * @logs: a JsonArray of log record objects
 *
 * Returns: (transfer full): a JsonNode
 */
static JsonNode *
build_logs_payload(PodOtelModule *self,
                   JsonArray     *logs)
{
	JsonObject *root;
	JsonArray  *resource_logs_arr;
	JsonObject *resource_log;
	JsonArray  *scope_logs_arr;
	JsonObject *scope_log;
	JsonNode   *node;

	root              = json_object_new();
	resource_logs_arr = json_array_new();
	resource_log      = json_object_new();
	scope_logs_arr    = json_array_new();
	scope_log         = json_object_new();

	json_object_set_object_member(scope_log, "scope", build_scope_object());
	json_object_set_array_member(scope_log, "logRecords", json_array_ref(logs));
	json_array_add_object_element(scope_logs_arr, scope_log);

	json_object_set_object_member(resource_log, "resource",
	                              build_resource_object(self->service_name));
	json_object_set_array_member(resource_log, "scopeLogs", scope_logs_arr);
	json_array_add_object_element(resource_logs_arr, resource_log);

	json_object_set_array_member(root, "resourceLogs", resource_logs_arr);

	node = json_node_new(JSON_NODE_OBJECT);
	json_node_set_object(node, root);
	json_object_unref(root);
	return node;
}

/* ------------------------------------------------------------------ */
/* HTTP export                                                        */
/* ------------------------------------------------------------------ */

/*
 * json_node_to_string:
 * @node: a JsonNode
 *
 * Returns: (transfer full): JSON string. Free with g_free().
 */
static gchar *
json_node_to_string(JsonNode *node)
{
	JsonGenerator *gen;
	gchar         *data;

	gen = json_generator_new();
	json_generator_set_root(gen, node);
	data = json_generator_to_data(gen, NULL);
	g_object_unref(gen);
	return data;
}

/*
 * post_otlp:
 * @self: the module instance
 * @path: OTLP path (e.g. "/v1/traces")
 * @payload: JSON payload node
 *
 * POSTs the JSON payload to the OTLP endpoint. Logs warnings on error.
 *
 * Returns: %TRUE if the POST succeeded (2xx response)
 */
static gboolean
post_otlp(PodOtelModule *self,
          const gchar   *path,
          JsonNode      *payload)
{
	SoupMessage *msg;
	GBytes      *response;
	GError      *error = NULL;
	gchar       *url;
	gchar       *body;
	gboolean     success = FALSE;

	if (self->session == NULL)
		return FALSE;

	url  = g_strdup_printf("%s%s", self->endpoint, path);
	body = json_node_to_string(payload);

	msg = pod_http_message_new("POST", url, POD_HTTP_NO_CREDENTIALS);
	if (msg == NULL)
	{
		g_warning("OTel: invalid URL '%s'", url);
		g_free(url);
		g_free(body);
		return FALSE;
	}

	soup_message_set_request_body_from_bytes(msg, "application/json",
	                                          g_bytes_new_take(body, strlen(body)));

	response = pod_http_send_and_read(self->session, msg, NULL, &error);

	if (error != NULL)
	{
		g_warning("OTel: POST to %s failed: %s", url, error->message);
		g_error_free(error);
	}
	else
	{
		guint status_code;

		status_code = soup_message_get_status(msg);
		if (status_code >= 200 && status_code < 300)
		{
			success = TRUE;
		}
		else
		{
			g_warning("OTel: POST to %s returned %u", url, status_code);
		}
	}

	if (response != NULL)
		g_bytes_unref(response);
	g_object_unref(msg);
	g_free(url);

	return success;
}

/* ------------------------------------------------------------------ */
/* Flush logic                                                        */
/* ------------------------------------------------------------------ */

/*
 * flush_pending:
 * @self: the module instance
 * @out_spans: (out): number of spans flushed
 * @out_metrics: (out): number of metrics flushed
 * @out_logs: (out): number of logs flushed
 *
 * Flushes all pending spans, metrics, and logs to the OTLP collector.
 *
 * Returns: %TRUE if all exports succeeded (or nothing to flush)
 */
static gboolean
flush_pending(PodOtelModule *self,
              guint         *out_spans,
              guint         *out_metrics,
              guint         *out_logs)
{
	gboolean ok = TRUE;
	guint    n_spans   = 0;
	guint    n_metrics = 0;
	guint    n_logs    = 0;

	/* Flush pending spans */
	if (self->pending_spans != NULL &&
	    json_array_get_length(self->pending_spans) > 0)
	{
		JsonNode *payload;

		n_spans = json_array_get_length(self->pending_spans);
		payload = build_traces_payload(self, self->pending_spans);

		if (post_otlp(self, "/v1/traces", payload))
		{
			self->spans_exported += n_spans;
		}
		else
		{
			ok = FALSE;
		}

		json_node_unref(payload);

		/* Clear pending */
		json_array_unref(self->pending_spans);
		self->pending_spans = json_array_new();
	}

	/* Flush pending metrics */
	if (self->pending_metrics != NULL &&
	    json_array_get_length(self->pending_metrics) > 0)
	{
		JsonNode *payload;

		n_metrics = json_array_get_length(self->pending_metrics);
		payload = build_metrics_payload(self, self->pending_metrics);

		if (post_otlp(self, "/v1/metrics", payload))
		{
			self->metrics_exported += n_metrics;
		}
		else
		{
			ok = FALSE;
		}

		json_node_unref(payload);

		json_array_unref(self->pending_metrics);
		self->pending_metrics = json_array_new();
	}

	/* Flush pending logs */
	if (self->pending_logs != NULL &&
	    json_array_get_length(self->pending_logs) > 0)
	{
		JsonNode *payload;

		n_logs = json_array_get_length(self->pending_logs);
		payload = build_logs_payload(self, self->pending_logs);

		if (post_otlp(self, "/v1/logs", payload))
		{
			self->logs_exported += n_logs;
		}
		else
		{
			ok = FALSE;
		}

		json_node_unref(payload);

		json_array_unref(self->pending_logs);
		self->pending_logs = json_array_new();
	}

	if (out_spans != NULL)
		*out_spans = n_spans;
	if (out_metrics != NULL)
		*out_metrics = n_metrics;
	if (out_logs != NULL)
		*out_logs = n_logs;

	return ok;
}

/*
 * flush_timer_cb:
 *
 * GSource callback for periodic auto-flush.
 */
static gboolean
flush_timer_cb(gpointer user_data)
{
	PodOtelModule *self = POD_OTEL_MODULE(user_data);

	flush_pending(self, NULL, NULL, NULL);
	return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* Param extraction helpers                                           */
/* ------------------------------------------------------------------ */

/*
 * get_string_param:
 * @params: a GVariant tuple of handler parameters
 * @key: the parameter name to look up
 *
 * Extracts a string value from a{sv} or (sss...) style params.
 * In podomation, handler params arrive as a GVariant with event_data
 * being an a{sv} dict.
 *
 * Returns: (transfer none) (nullable): the string value, or %NULL
 */
static const gchar *
get_string_param(GVariant    *params,
                 const gchar *key)
{
	const gchar *val = NULL;

	if (params == NULL)
		return NULL;

	if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
	{
		g_variant_lookup(params, key, "&s", &val);
		return val;
	}

	/* Also check event_data style — sometimes params is a tuple
	 * wrapping an a{sv} */
	if (g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
	    g_variant_n_children(params) > 0)
	{
		GVariant *child = g_variant_get_child_value(params, 0);
		if (g_variant_is_of_type(child, G_VARIANT_TYPE("a{sv}")))
		{
			g_variant_lookup(child, key, "&s", &val);
		}
		g_variant_unref(child);
	}

	return val;
}

static gdouble
get_double_param(GVariant    *params,
                 const gchar *key,
                 gdouble      fallback)
{
	gdouble val = fallback;

	if (params == NULL)
		return fallback;

	if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
	{
		GVariant *v = g_variant_lookup_value(params, key, NULL);
		if (v != NULL)
		{
			if (g_variant_is_of_type(v, G_VARIANT_TYPE_DOUBLE))
				val = g_variant_get_double(v);
			else if (g_variant_is_of_type(v, G_VARIANT_TYPE_INT64))
				val = (gdouble)g_variant_get_int64(v);
			else if (g_variant_is_of_type(v, G_VARIANT_TYPE_INT32))
				val = (gdouble)g_variant_get_int32(v);
			else if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
				val = g_ascii_strtod(g_variant_get_string(v, NULL), NULL);
			g_variant_unref(v);
		}
	}

	return val;
}

/* ------------------------------------------------------------------ */
/* Handler: start_span                                                */
/* ------------------------------------------------------------------ */

static gboolean
handle_start_span(PodOtelModule  *self,
                  GVariant       *event_data,
                  GVariant       *params,
                  GVariant      **result)
{
	const gchar *name;
	const gchar *trace_id_param;
	const gchar *parent_span_id;
	const gchar *kind_str;
	const gchar *attrs_json;
	OtelSpan    *span;
	GVariant    *source;
	gchar        time_buf[32];

	(void)event_data;

	source = (params != NULL) ? params : event_data;

	name = get_string_param(source, "name");
	if (name == NULL)
	{
		g_warning("OTel: start_span requires 'name' parameter");
		return FALSE;
	}

	trace_id_param = get_string_param(source, "trace_id");
	parent_span_id = get_string_param(source, "parent_span_id");
	kind_str       = get_string_param(source, "kind");
	attrs_json     = get_string_param(source, "attributes");

	span = g_new0(OtelSpan, 1);
	span->trace_id       = (trace_id_param != NULL) ? g_strdup(trace_id_param)
	                                                 : generate_trace_id();
	span->span_id        = generate_span_id();
	span->parent_span_id = (parent_span_id != NULL) ? g_strdup(parent_span_id)
	                                                 : NULL;
	span->name           = g_strdup(name);
	span->kind           = parse_kind_string(kind_str);
	span->start_time_ns  = get_time_ns();
	span->events         = json_array_new();
	span->attributes     = parse_attributes_json(attrs_json);
	if (span->attributes == NULL)
		span->attributes = json_object_new();

	g_hash_table_insert(self->active_spans, g_strdup(span->span_id), span);

	if (result != NULL)
	{
		GVariantBuilder rb;

		g_snprintf(time_buf, sizeof(time_buf), "%" G_GINT64_FORMAT,
		           span->start_time_ns);

		g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
		g_variant_builder_add(&rb, "{sv}", "trace_id",
		                      pod_variant_new_string_lossy(span->trace_id));
		g_variant_builder_add(&rb, "{sv}", "span_id",
		                      pod_variant_new_string_lossy(span->span_id));
		g_variant_builder_add(&rb, "{sv}", "start_time",
		                      pod_variant_new_string_lossy(time_buf));
		*result = g_variant_builder_end(&rb);
	}

	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: end_span                                                  */
/* ------------------------------------------------------------------ */

static gboolean
handle_end_span(PodOtelModule  *self,
                GVariant       *event_data,
                GVariant       *params,
                GVariant      **result)
{
	const gchar *span_id;
	const gchar *status_str;
	const gchar *status_message;
	const gchar *attrs_json;
	OtelSpan    *span;
	gint64       end_time_ns;
	gint64       duration_ns;
	gint         status_code;
	JsonObject  *extra_attrs;
	JsonObject  *span_json;
	GVariant    *source;

	(void)event_data;

	source = (params != NULL) ? params : event_data;

	span_id = get_string_param(source, "span_id");
	if (span_id == NULL)
	{
		g_warning("OTel: end_span requires 'span_id' parameter");
		return FALSE;
	}

	span = (OtelSpan *)g_hash_table_lookup(self->active_spans, span_id);
	if (span == NULL)
	{
		g_warning("OTel: end_span: span '%s' not found", span_id);
		return FALSE;
	}

	end_time_ns    = get_time_ns();
	duration_ns    = end_time_ns - span->start_time_ns;
	status_str     = get_string_param(source, "status");
	status_message = get_string_param(source, "status_message");
	attrs_json     = get_string_param(source, "attributes");
	status_code    = parse_status_string(status_str);
	extra_attrs    = parse_attributes_json(attrs_json);

	span_json = build_span_json(span, end_time_ns, status_code,
	                            status_message, extra_attrs);
	json_array_add_object_element(self->pending_spans, span_json);

	if (extra_attrs != NULL)
		json_object_unref(extra_attrs);

	/* Remove from active spans (frees the OtelSpan) */
	g_hash_table_remove(self->active_spans, span_id);

	if (result != NULL)
	{
		GVariantBuilder rb;

		g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
		g_variant_builder_add(&rb, "{sv}", "success",
		                      g_variant_new_boolean(TRUE));
		g_variant_builder_add(&rb, "{sv}", "duration_ns",
		                      g_variant_new_int64(duration_ns));
		*result = g_variant_builder_end(&rb);
	}

	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: add_event                                                 */
/* ------------------------------------------------------------------ */

static gboolean
handle_add_event(PodOtelModule  *self,
                 GVariant       *event_data,
                 GVariant       *params,
                 GVariant      **result)
{
	const gchar *span_id;
	const gchar *name;
	const gchar *attrs_json;
	OtelSpan    *span;
	JsonObject  *event_obj;
	JsonObject  *parsed_attrs;
	JsonArray   *otlp_attrs;
	gchar        time_buf[32];
	GVariant    *source;

	(void)event_data;

	source = (params != NULL) ? params : event_data;

	span_id = get_string_param(source, "span_id");
	name    = get_string_param(source, "name");

	if (span_id == NULL || name == NULL)
	{
		g_warning("OTel: add_event requires 'span_id' and 'name' parameters");
		return FALSE;
	}

	span = (OtelSpan *)g_hash_table_lookup(self->active_spans, span_id);
	if (span == NULL)
	{
		g_warning("OTel: add_event: span '%s' not found", span_id);
		return FALSE;
	}

	attrs_json   = get_string_param(source, "attributes");
	parsed_attrs = parse_attributes_json(attrs_json);
	otlp_attrs   = build_otlp_attributes(parsed_attrs);

	event_obj = json_object_new();
	json_object_set_string_member(event_obj, "name", name);
	g_snprintf(time_buf, sizeof(time_buf), "%" G_GINT64_FORMAT, get_time_ns());
	json_object_set_string_member(event_obj, "timeUnixNano", time_buf);
	json_object_set_array_member(event_obj, "attributes", otlp_attrs);

	json_array_add_object_element(span->events, event_obj);

	if (parsed_attrs != NULL)
		json_object_unref(parsed_attrs);

	if (result != NULL)
	{
		GVariantBuilder rb;

		g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
		g_variant_builder_add(&rb, "{sv}", "success",
		                      g_variant_new_boolean(TRUE));
		*result = g_variant_builder_end(&rb);
	}

	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: set_attribute                                             */
/* ------------------------------------------------------------------ */

static gboolean
handle_set_attribute(PodOtelModule  *self,
                     GVariant       *event_data,
                     GVariant       *params,
                     GVariant      **result)
{
	const gchar *span_id;
	const gchar *key;
	const gchar *value;
	const gchar *type_str;
	OtelSpan    *span;
	GVariant    *source;

	(void)event_data;

	source = (params != NULL) ? params : event_data;

	span_id  = get_string_param(source, "span_id");
	key      = get_string_param(source, "key");
	value    = get_string_param(source, "value");

	if (span_id == NULL || key == NULL || value == NULL)
	{
		g_warning("OTel: set_attribute requires 'span_id', 'key', 'value'");
		return FALSE;
	}

	span = (OtelSpan *)g_hash_table_lookup(self->active_spans, span_id);
	if (span == NULL)
	{
		g_warning("OTel: set_attribute: span '%s' not found", span_id);
		return FALSE;
	}

	type_str = get_string_param(source, "type");

	if (type_str != NULL && g_ascii_strcasecmp(type_str, "int") == 0)
	{
		json_object_set_int_member(span->attributes, key,
		                           g_ascii_strtoll(value, NULL, 10));
	}
	else if (type_str != NULL && g_ascii_strcasecmp(type_str, "double") == 0)
	{
		json_object_set_double_member(span->attributes, key,
		                              g_ascii_strtod(value, NULL));
	}
	else if (type_str != NULL && g_ascii_strcasecmp(type_str, "bool") == 0)
	{
		json_object_set_boolean_member(span->attributes, key,
		                               g_ascii_strcasecmp(value, "true") == 0);
	}
	else
	{
		json_object_set_string_member(span->attributes, key, value);
	}

	if (result != NULL)
	{
		GVariantBuilder rb;

		g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
		g_variant_builder_add(&rb, "{sv}", "success",
		                      g_variant_new_boolean(TRUE));
		*result = g_variant_builder_end(&rb);
	}

	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: record_span                                               */
/* ------------------------------------------------------------------ */

static gboolean
handle_record_span(PodOtelModule  *self,
                   GVariant       *event_data,
                   GVariant       *params,
                   GVariant      **result)
{
	const gchar *name;
	const gchar *trace_id_param;
	const gchar *status_str;
	const gchar *attrs_json;
	gdouble      duration_ms;
	gchar       *trace_id;
	gchar       *span_id;
	gint64       end_time_ns;
	gint64       start_time_ns;
	gint         status_code;
	OtelSpan     tmp_span;
	JsonObject  *span_json;
	JsonObject  *parsed_attrs;
	GVariant    *source;

	(void)event_data;

	source = (params != NULL) ? params : event_data;

	name = get_string_param(source, "name");
	if (name == NULL)
	{
		g_warning("OTel: record_span requires 'name' parameter");
		return FALSE;
	}

	duration_ms = get_double_param(source, "duration_ms", -1.0);
	if (duration_ms < 0.0)
	{
		g_warning("OTel: record_span requires 'duration_ms' parameter");
		return FALSE;
	}

	trace_id_param = get_string_param(source, "trace_id");
	status_str     = get_string_param(source, "status");
	attrs_json     = get_string_param(source, "attributes");

	trace_id       = (trace_id_param != NULL) ? g_strdup(trace_id_param)
	                                           : generate_trace_id();
	span_id        = generate_span_id();
	end_time_ns    = get_time_ns();
	start_time_ns  = end_time_ns - (gint64)(duration_ms * 1000000.0);
	status_code    = parse_status_string(status_str);
	parsed_attrs   = parse_attributes_json(attrs_json);

	memset(&tmp_span, 0, sizeof(tmp_span));
	tmp_span.trace_id       = trace_id;
	tmp_span.span_id        = span_id;
	tmp_span.parent_span_id = NULL;
	tmp_span.name           = (gchar *)name;
	tmp_span.kind           = OTEL_SPAN_KIND_INTERNAL;
	tmp_span.start_time_ns  = start_time_ns;
	tmp_span.events         = NULL;
	tmp_span.attributes     = (parsed_attrs != NULL) ? parsed_attrs
	                                                  : json_object_new();

	span_json = build_span_json(&tmp_span, end_time_ns, status_code, NULL, NULL);
	json_array_add_object_element(self->pending_spans, span_json);

	if (result != NULL)
	{
		GVariantBuilder rb;

		g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
		g_variant_builder_add(&rb, "{sv}", "trace_id",
		                      pod_variant_new_string_lossy(trace_id));
		g_variant_builder_add(&rb, "{sv}", "span_id",
		                      pod_variant_new_string_lossy(span_id));
		g_variant_builder_add(&rb, "{sv}", "success",
		                      g_variant_new_boolean(TRUE));
		*result = g_variant_builder_end(&rb);
	}

	g_free(trace_id);
	g_free(span_id);
	if (parsed_attrs != NULL)
		json_object_unref(parsed_attrs);
	else
		json_object_unref(tmp_span.attributes);

	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Metric helpers                                                     */
/* ------------------------------------------------------------------ */

/*
 * build_data_point:
 * @value: the metric value
 * @attrs_json: (nullable): attribute JSON string
 *
 * Returns: (transfer full): a JsonObject for a metric data point
 */
static JsonObject *
build_data_point(gdouble      value,
                 const gchar *attrs_json)
{
	JsonObject *dp;
	JsonObject *parsed;
	JsonArray  *otlp_attrs;
	gchar       time_buf[32];

	dp = json_object_new();
	json_object_set_double_member(dp, "asDouble", value);

	g_snprintf(time_buf, sizeof(time_buf), "%" G_GINT64_FORMAT, get_time_ns());
	json_object_set_string_member(dp, "timeUnixNano", time_buf);

	parsed    = parse_attributes_json(attrs_json);
	otlp_attrs = build_otlp_attributes(parsed);
	json_object_set_array_member(dp, "attributes", otlp_attrs);

	if (parsed != NULL)
		json_object_unref(parsed);

	return dp;
}

/* ------------------------------------------------------------------ */
/* Handler: emit_counter                                              */
/* ------------------------------------------------------------------ */

static gboolean
handle_emit_counter(PodOtelModule  *self,
                    GVariant       *event_data,
                    GVariant       *params,
                    GVariant      **result)
{
	const gchar *name;
	const gchar *unit;
	const gchar *description;
	const gchar *attrs_json;
	gdouble      value;
	JsonObject  *metric;
	JsonObject  *sum;
	JsonArray   *data_points;
	GVariant    *source;

	(void)event_data;

	source = (params != NULL) ? params : event_data;

	name = get_string_param(source, "name");
	if (name == NULL)
	{
		g_warning("OTel: emit_counter requires 'name' parameter");
		return FALSE;
	}

	value       = get_double_param(source, "value", 0.0);
	unit        = get_string_param(source, "unit");
	description = get_string_param(source, "description");
	attrs_json  = get_string_param(source, "attributes");

	metric      = json_object_new();
	json_object_set_string_member(metric, "name", name);
	if (unit != NULL)
		json_object_set_string_member(metric, "unit", unit);
	if (description != NULL)
		json_object_set_string_member(metric, "description", description);

	sum         = json_object_new();
	data_points = json_array_new();
	json_array_add_object_element(data_points,
	                              build_data_point(value, attrs_json));
	json_object_set_array_member(sum, "dataPoints", data_points);
	json_object_set_int_member(sum, "aggregationTemporality", 2);
	json_object_set_boolean_member(sum, "isMonotonic", TRUE);
	json_object_set_object_member(metric, "sum", sum);

	json_array_add_object_element(self->pending_metrics, metric);

	if (result != NULL)
	{
		GVariantBuilder rb;

		g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
		g_variant_builder_add(&rb, "{sv}", "success",
		                      g_variant_new_boolean(TRUE));
		*result = g_variant_builder_end(&rb);
	}

	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: emit_gauge                                                */
/* ------------------------------------------------------------------ */

static gboolean
handle_emit_gauge(PodOtelModule  *self,
                  GVariant       *event_data,
                  GVariant       *params,
                  GVariant      **result)
{
	const gchar *name;
	const gchar *unit;
	const gchar *description;
	const gchar *attrs_json;
	gdouble      value;
	JsonObject  *metric;
	JsonObject  *gauge;
	JsonArray   *data_points;
	GVariant    *source;

	(void)event_data;

	source = (params != NULL) ? params : event_data;

	name = get_string_param(source, "name");
	if (name == NULL)
	{
		g_warning("OTel: emit_gauge requires 'name' parameter");
		return FALSE;
	}

	value       = get_double_param(source, "value", 0.0);
	unit        = get_string_param(source, "unit");
	description = get_string_param(source, "description");
	attrs_json  = get_string_param(source, "attributes");

	metric      = json_object_new();
	json_object_set_string_member(metric, "name", name);
	if (unit != NULL)
		json_object_set_string_member(metric, "unit", unit);
	if (description != NULL)
		json_object_set_string_member(metric, "description", description);

	gauge       = json_object_new();
	data_points = json_array_new();
	json_array_add_object_element(data_points,
	                              build_data_point(value, attrs_json));
	json_object_set_array_member(gauge, "dataPoints", data_points);
	json_object_set_object_member(metric, "gauge", gauge);

	json_array_add_object_element(self->pending_metrics, metric);

	if (result != NULL)
	{
		GVariantBuilder rb;

		g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
		g_variant_builder_add(&rb, "{sv}", "success",
		                      g_variant_new_boolean(TRUE));
		*result = g_variant_builder_end(&rb);
	}

	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: emit_histogram                                            */
/* ------------------------------------------------------------------ */

static gboolean
handle_emit_histogram(PodOtelModule  *self,
                      GVariant       *event_data,
                      GVariant       *params,
                      GVariant      **result)
{
	const gchar *name;
	const gchar *unit;
	const gchar *description;
	const gchar *attrs_json;
	const gchar *bounds_str;
	gdouble      value;
	JsonObject  *metric;
	JsonObject  *histogram;
	JsonArray   *data_points;
	JsonObject  *dp;
	JsonObject  *parsed_attrs;
	JsonArray   *otlp_attrs;
	gchar        time_buf[32];
	GVariant    *source;

	(void)event_data;

	source = (params != NULL) ? params : event_data;

	name = get_string_param(source, "name");
	if (name == NULL)
	{
		g_warning("OTel: emit_histogram requires 'name' parameter");
		return FALSE;
	}

	value       = get_double_param(source, "value", 0.0);
	unit        = get_string_param(source, "unit");
	description = get_string_param(source, "description");
	attrs_json  = get_string_param(source, "attributes");
	bounds_str  = get_string_param(source, "bounds");

	metric      = json_object_new();
	json_object_set_string_member(metric, "name", name);
	if (unit != NULL)
		json_object_set_string_member(metric, "unit", unit);
	if (description != NULL)
		json_object_set_string_member(metric, "description", description);

	histogram   = json_object_new();
	data_points = json_array_new();
	dp          = json_object_new();

	g_snprintf(time_buf, sizeof(time_buf), "%" G_GINT64_FORMAT, get_time_ns());
	json_object_set_string_member(dp, "timeUnixNano", time_buf);
	json_object_set_double_member(dp, "sum", value);
	json_object_set_int_member(dp, "count", 1);
	json_object_set_double_member(dp, "min", value);
	json_object_set_double_member(dp, "max", value);

	/* Parse explicit bucket boundaries */
	if (bounds_str != NULL && bounds_str[0] != '\0')
	{
		gchar   **parts;
		JsonArray *explicit_bounds;
		JsonArray *bucket_counts;
		guint      n_bounds;
		guint      i;
		gboolean   counted = FALSE;

		parts           = g_strsplit(bounds_str, ",", -1);
		explicit_bounds = json_array_new();
		bucket_counts   = json_array_new();
		n_bounds        = g_strv_length(parts);

		for (i = 0; i < n_bounds; i++)
		{
			gdouble bound = g_ascii_strtod(g_strstrip(parts[i]), NULL);
			json_array_add_double_element(explicit_bounds, bound);

			if (!counted && value <= bound)
			{
				json_array_add_int_element(bucket_counts, 1);
				counted = TRUE;
			}
			else
			{
				json_array_add_int_element(bucket_counts, 0);
			}
		}
		/* Overflow bucket */
		json_array_add_int_element(bucket_counts, counted ? 0 : 1);

		json_object_set_array_member(dp, "explicitBounds", explicit_bounds);
		json_object_set_array_member(dp, "bucketCounts", bucket_counts);
		g_strfreev(parts);
	}

	parsed_attrs = parse_attributes_json(attrs_json);
	otlp_attrs   = build_otlp_attributes(parsed_attrs);
	json_object_set_array_member(dp, "attributes", otlp_attrs);
	if (parsed_attrs != NULL)
		json_object_unref(parsed_attrs);

	json_array_add_object_element(data_points, dp);
	json_object_set_array_member(histogram, "dataPoints", data_points);
	json_object_set_int_member(histogram, "aggregationTemporality", 2);
	json_object_set_object_member(metric, "histogram", histogram);

	json_array_add_object_element(self->pending_metrics, metric);

	if (result != NULL)
	{
		GVariantBuilder rb;

		g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
		g_variant_builder_add(&rb, "{sv}", "success",
		                      g_variant_new_boolean(TRUE));
		*result = g_variant_builder_end(&rb);
	}

	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: emit_log                                                  */
/* ------------------------------------------------------------------ */

static gboolean
handle_emit_log(PodOtelModule  *self,
                GVariant       *event_data,
                GVariant       *params,
                GVariant      **result)
{
	const gchar *body;
	const gchar *severity_str;
	const gchar *trace_id;
	const gchar *span_id;
	const gchar *attrs_json;
	gint         severity;
	JsonObject  *log_record;
	JsonObject  *body_obj;
	JsonObject  *parsed_attrs;
	JsonArray   *otlp_attrs;
	gchar        time_buf[32];
	GVariant    *source;

	(void)event_data;

	source = (params != NULL) ? params : event_data;

	body = get_string_param(source, "body");
	if (body == NULL)
	{
		g_warning("OTel: emit_log requires 'body' parameter");
		return FALSE;
	}

	severity_str = get_string_param(source, "severity");
	trace_id     = get_string_param(source, "trace_id");
	span_id      = get_string_param(source, "span_id");
	attrs_json   = get_string_param(source, "attributes");
	severity     = parse_severity_string(severity_str);

	log_record = json_object_new();
	g_snprintf(time_buf, sizeof(time_buf), "%" G_GINT64_FORMAT, get_time_ns());
	json_object_set_string_member(log_record, "timeUnixNano", time_buf);
	json_object_set_int_member(log_record, "severityNumber", severity);
	json_object_set_string_member(log_record, "severityText",
	                              severity_to_text(severity));

	body_obj = json_object_new();
	json_object_set_string_member(body_obj, "stringValue", body);
	json_object_set_object_member(log_record, "body", body_obj);

	if (trace_id != NULL)
		json_object_set_string_member(log_record, "traceId", trace_id);
	if (span_id != NULL)
		json_object_set_string_member(log_record, "spanId", span_id);

	parsed_attrs = parse_attributes_json(attrs_json);
	otlp_attrs   = build_otlp_attributes(parsed_attrs);
	json_object_set_array_member(log_record, "attributes", otlp_attrs);
	if (parsed_attrs != NULL)
		json_object_unref(parsed_attrs);

	json_array_add_object_element(self->pending_logs, log_record);

	if (result != NULL)
	{
		GVariantBuilder rb;

		g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
		g_variant_builder_add(&rb, "{sv}", "success",
		                      g_variant_new_boolean(TRUE));
		*result = g_variant_builder_end(&rb);
	}

	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: flush                                                     */
/* ------------------------------------------------------------------ */

static gboolean
handle_flush(PodOtelModule  *self,
             GVariant       *event_data,
             GVariant       *params,
             GVariant      **result)
{
	guint    n_spans   = 0;
	guint    n_metrics = 0;
	guint    n_logs    = 0;
	gboolean ok;

	(void)event_data;
	(void)params;

	ok = flush_pending(self, &n_spans, &n_metrics, &n_logs);

	if (result != NULL)
	{
		GVariantBuilder rb;

		g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
		g_variant_builder_add(&rb, "{sv}", "success",
		                      g_variant_new_boolean(ok));
		g_variant_builder_add(&rb, "{sv}", "spans_flushed",
		                      g_variant_new_int64((gint64)n_spans));
		g_variant_builder_add(&rb, "{sv}", "metrics_flushed",
		                      g_variant_new_int64((gint64)n_metrics));
		g_variant_builder_add(&rb, "{sv}", "logs_flushed",
		                      g_variant_new_int64((gint64)n_logs));
		*result = g_variant_builder_end(&rb);
	}

	return TRUE;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_otel_module_handle_event(PodEventHandler  *handler,
                             const gchar      *event_name,
                             GVariant         *event_data,
                             GVariant         *params,
                             GVariant        **result)
{
	PodOtelModule *self = POD_OTEL_MODULE(handler);

	g_return_val_if_fail(event_name != NULL, FALSE);

	if (result != NULL)
		*result = NULL;

	if (g_strcmp0(event_name, "start_span") == 0)
		return handle_start_span(self, event_data, params, result);
	if (g_strcmp0(event_name, "end_span") == 0)
		return handle_end_span(self, event_data, params, result);
	if (g_strcmp0(event_name, "add_event") == 0)
		return handle_add_event(self, event_data, params, result);
	if (g_strcmp0(event_name, "set_attribute") == 0)
		return handle_set_attribute(self, event_data, params, result);
	if (g_strcmp0(event_name, "record_span") == 0)
		return handle_record_span(self, event_data, params, result);
	if (g_strcmp0(event_name, "emit_counter") == 0)
		return handle_emit_counter(self, event_data, params, result);
	if (g_strcmp0(event_name, "emit_gauge") == 0)
		return handle_emit_gauge(self, event_data, params, result);
	if (g_strcmp0(event_name, "emit_histogram") == 0)
		return handle_emit_histogram(self, event_data, params, result);
	if (g_strcmp0(event_name, "emit_log") == 0)
		return handle_emit_log(self, event_data, params, result);
	if (g_strcmp0(event_name, "flush") == 0)
		return handle_flush(self, event_data, params, result);

	g_warning("OTel: unsupported event '%s'", event_name);
	return FALSE;
}

static const gchar *const *
pod_otel_module_get_supported_handlers(PodEventHandler *handler)
{
	(void)handler;
	return supported_handlers;
}

static const PodHandlerParamInfo *
pod_otel_module_get_handler_params(PodEventHandler *handler,
                                   const gchar     *handler_name,
                                   guint           *n_params)
{
	static const PodHandlerParamInfo start_span_params[] = {
		{ "name",           "string", "Span name",                                    TRUE  },
		{ "trace_id",       "string", "Trace ID (auto-generated if missing)",         FALSE },
		{ "parent_span_id", "string", "Parent span ID for nesting",                   FALSE },
		{ "kind",           "string", "INTERNAL|SERVER|CLIENT|PRODUCER|CONSUMER",      FALSE },
		{ "attributes",     "string", "JSON object of key:value attributes",          FALSE },
	};
	static const PodHandlerParamInfo end_span_params[] = {
		{ "span_id",        "string", "ID of the active span to end",                TRUE  },
		{ "status",         "string", "OK|ERROR|UNSET (default OK)",                  FALSE },
		{ "status_message", "string", "Optional status description",                  FALSE },
		{ "attributes",     "string", "Additional attributes JSON to merge",          FALSE },
	};
	static const PodHandlerParamInfo add_event_params[] = {
		{ "span_id",    "string", "ID of the active span",                     TRUE  },
		{ "name",       "string", "Event name",                                TRUE  },
		{ "attributes", "string", "Event attributes JSON",                     FALSE },
	};
	static const PodHandlerParamInfo set_attribute_params[] = {
		{ "span_id", "string", "ID of the active span",                        TRUE  },
		{ "key",     "string", "Attribute key",                                TRUE  },
		{ "value",   "string", "Attribute value",                              TRUE  },
		{ "type",    "string", "string|int|double|bool (default string)",      FALSE },
	};
	static const PodHandlerParamInfo record_span_params[] = {
		{ "name",        "string", "Span name",                                TRUE  },
		{ "duration_ms", "double", "Span duration in milliseconds",            TRUE  },
		{ "trace_id",    "string", "Trace ID (auto-generated if missing)",     FALSE },
		{ "status",      "string", "OK|ERROR|UNSET (default OK)",              FALSE },
		{ "attributes",  "string", "JSON object of key:value attributes",     FALSE },
	};
	static const PodHandlerParamInfo emit_counter_params[] = {
		{ "name",        "string", "Counter metric name",                      TRUE  },
		{ "value",       "double", "Counter value",                            TRUE  },
		{ "unit",        "string", "Unit of measurement",                      FALSE },
		{ "description", "string", "Metric description",                       FALSE },
		{ "attributes",  "string", "Attributes JSON",                          FALSE },
	};
	static const PodHandlerParamInfo emit_gauge_params[] = {
		{ "name",        "string", "Gauge metric name",                        TRUE  },
		{ "value",       "double", "Gauge value",                              TRUE  },
		{ "unit",        "string", "Unit of measurement",                      FALSE },
		{ "description", "string", "Metric description",                       FALSE },
		{ "attributes",  "string", "Attributes JSON",                          FALSE },
	};
	static const PodHandlerParamInfo emit_histogram_params[] = {
		{ "name",        "string", "Histogram metric name",                    TRUE  },
		{ "value",       "double", "Observed value",                           TRUE  },
		{ "unit",        "string", "Unit of measurement",                      FALSE },
		{ "description", "string", "Metric description",                       FALSE },
		{ "attributes",  "string", "Attributes JSON",                          FALSE },
		{ "bounds",      "string", "Comma-separated bucket boundaries",        FALSE },
	};
	static const PodHandlerParamInfo emit_log_params[] = {
		{ "body",       "string", "Log message body",                          TRUE  },
		{ "severity",   "string", "TRACE|DEBUG|INFO|WARN|ERROR|FATAL",         FALSE },
		{ "trace_id",   "string", "Correlate with trace",                      FALSE },
		{ "span_id",    "string", "Correlate with span",                       FALSE },
		{ "attributes", "string", "Attributes JSON",                           FALSE },
	};
	/* flush has no parameters */

	(void)handler;
	g_return_val_if_fail(n_params != NULL, NULL);

	if (g_strcmp0(handler_name, "start_span") == 0)
	{
		*n_params = G_N_ELEMENTS(start_span_params);
		return start_span_params;
	}
	if (g_strcmp0(handler_name, "end_span") == 0)
	{
		*n_params = G_N_ELEMENTS(end_span_params);
		return end_span_params;
	}
	if (g_strcmp0(handler_name, "add_event") == 0)
	{
		*n_params = G_N_ELEMENTS(add_event_params);
		return add_event_params;
	}
	if (g_strcmp0(handler_name, "set_attribute") == 0)
	{
		*n_params = G_N_ELEMENTS(set_attribute_params);
		return set_attribute_params;
	}
	if (g_strcmp0(handler_name, "record_span") == 0)
	{
		*n_params = G_N_ELEMENTS(record_span_params);
		return record_span_params;
	}
	if (g_strcmp0(handler_name, "emit_counter") == 0)
	{
		*n_params = G_N_ELEMENTS(emit_counter_params);
		return emit_counter_params;
	}
	if (g_strcmp0(handler_name, "emit_gauge") == 0)
	{
		*n_params = G_N_ELEMENTS(emit_gauge_params);
		return emit_gauge_params;
	}
	if (g_strcmp0(handler_name, "emit_histogram") == 0)
	{
		*n_params = G_N_ELEMENTS(emit_histogram_params);
		return emit_histogram_params;
	}
	if (g_strcmp0(handler_name, "emit_log") == 0)
	{
		*n_params = G_N_ELEMENTS(emit_log_params);
		return emit_log_params;
	}
	if (g_strcmp0(handler_name, "flush") == 0)
	{
		*n_params = 0;
		return NULL;
	}

	*n_params = 0;
	return NULL;
}

static void
pod_otel_module_event_handler_init(PodEventHandlerInterface *iface)
{
	iface->handle_event           = pod_otel_module_handle_event;
	iface->get_supported_handlers = pod_otel_module_get_supported_handlers;
	iface->get_handler_params     = pod_otel_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_otel_module_get_name(PodModule *module)
{
	(void)module;
	return "otel";
}

static const gchar *
pod_otel_module_get_description(PodModule *module)
{
	(void)module;
	return "OpenTelemetry OTLP HTTP JSON export handler";
}

static const gchar *
pod_otel_module_get_config_example(PodModule *module)
{
	(void)module;
	return
		"  otel:\n"
		"    enabled: true\n"
		"    endpoint: \"http://localhost:4318\"\n"
		"    service_name: \"podomation\"\n"
		"    flush_interval_ms: 5000\n";
}

static const gchar *
pod_otel_module_get_help(PodModule *module)
{
	(void)module;
	return
		"CONFIG\n"
		"  otel:\n"
		"    enabled: true\n"
		"    endpoint: \"http://localhost:4318\"   # OTLP HTTP endpoint\n"
		"    service_name: \"podomation\"          # service.name resource attribute\n"
		"    flush_interval_ms: 5000               # auto-flush interval (0 = immediate)\n"
		"\n"
		"HANDLERS\n"
		"  start_span       Start a new trace span\n"
		"    Params: name (string, required), trace_id (string, optional),\n"
		"            parent_span_id (string, optional),\n"
		"            kind (string, optional: INTERNAL|SERVER|CLIENT|PRODUCER|CONSUMER),\n"
		"            attributes (string, optional: JSON key:value object)\n"
		"    Returns: {trace_id, span_id, start_time}\n"
		"\n"
		"  end_span         End an active span and export it\n"
		"    Params: span_id (string, required),\n"
		"            status (string, optional: OK|ERROR|UNSET),\n"
		"            status_message (string, optional),\n"
		"            attributes (string, optional: additional JSON attributes)\n"
		"    Returns: {success (bool), duration_ns (int)}\n"
		"\n"
		"  add_event        Add an event to an active span\n"
		"    Params: span_id (string, required), name (string, required),\n"
		"            attributes (string, optional: JSON)\n"
		"    Returns: {success (bool)}\n"
		"\n"
		"  set_attribute    Set an attribute on an active span\n"
		"    Params: span_id (string, required), key (string, required),\n"
		"            value (string, required),\n"
		"            type (string, optional: string|int|double|bool)\n"
		"    Returns: {success (bool)}\n"
		"\n"
		"  record_span      Create and immediately export a complete span\n"
		"    Params: name (string, required), duration_ms (double, required),\n"
		"            trace_id (string, optional), status (string, optional),\n"
		"            attributes (string, optional: JSON)\n"
		"    Returns: {trace_id, span_id, success (bool)}\n"
		"\n"
		"  emit_counter     Emit a monotonic counter metric\n"
		"    Params: name (string, required), value (double, required),\n"
		"            unit (string, optional), description (string, optional),\n"
		"            attributes (string, optional: JSON)\n"
		"    Returns: {success (bool)}\n"
		"\n"
		"  emit_gauge       Emit a gauge metric\n"
		"    Params: name (string, required), value (double, required),\n"
		"            unit (string, optional), description (string, optional),\n"
		"            attributes (string, optional: JSON)\n"
		"    Returns: {success (bool)}\n"
		"\n"
		"  emit_histogram   Emit a histogram data point\n"
		"    Params: name (string, required), value (double, required),\n"
		"            unit (string, optional), description (string, optional),\n"
		"            attributes (string, optional: JSON),\n"
		"            bounds (string, optional: comma-separated boundaries)\n"
		"    Returns: {success (bool)}\n"
		"\n"
		"  emit_log         Emit a log record\n"
		"    Params: body (string, required),\n"
		"            severity (string, optional: TRACE|DEBUG|INFO|WARN|ERROR|FATAL),\n"
		"            trace_id (string, optional), span_id (string, optional),\n"
		"            attributes (string, optional: JSON)\n"
		"    Returns: {success (bool)}\n"
		"\n"
		"  flush            Force flush all pending data to collector\n"
		"    Params: (none)\n"
		"    Returns: {success (bool), spans_flushed, metrics_flushed, logs_flushed}\n"
		"\n"
		"EXAMPLES\n"
		"  # Start a span, do work, end it\n"
		"  res span := timer->on_tick => otel->start_span(\"my-operation\");\n"
		"  timer->on_tick => otel->end_span(\"{span->span_id}\");\n"
		"\n"
		"  # Record a completed span with known duration\n"
		"  timer->on_tick => otel->record_span(\"batch-job\", 1500);\n"
		"\n"
		"  # Emit metrics\n"
		"  timer->on_tick => otel->emit_counter(\"requests_total\", 1, \"1\");\n"
		"  timer->on_tick => otel->emit_gauge(\"cpu_usage\", 42.5, \"%\");\n"
		"  timer->on_tick => otel->emit_histogram(\"response_time\", 123.4, \"ms\");\n"
		"\n"
		"  # Emit a log correlated with a trace\n"
		"  timer->on_tick => otel->emit_log(\"processing started\", \"INFO\");\n"
		"\n"
		"NOTES\n"
		"  - No OpenTelemetry SDK required; OTLP HTTP JSON is spoken directly.\n"
		"  - Export targets /v1/traces, /v1/metrics, /v1/logs on the endpoint.\n"
		"  - Spans are buffered until end_span or flush is called.\n"
		"  - Metrics and logs are buffered until flush or auto-flush fires.\n"
		"  - trace_id is 32 hex chars, span_id is 16 hex chars.\n"
		"  - Attributes are passed as JSON strings: '{\"key\": \"value\"}'.\n";
}

static gboolean
pod_otel_module_activate(PodModule *module)
{
	PodOtelModule *self = POD_OTEL_MODULE(module);

	/* Start auto-flush timer if interval > 0 */
	if (self->flush_interval_ms > 0 && self->flush_source == NULL)
	{
		/*
		 * The thread-default, asked for by name.
		 *
		 * g_timeout_add() attaches to the *global default*
		 * context however the thread-default is set, so under an
		 * embedded engine the auto-flush never ran: spans,
		 * metrics and logs accumulated in memory until something
		 * called otel->flush() by hand. Passing NULL here would
		 * be the identical bug with a new spelling --
		 * g_source_attach(src, NULL) is the global default too,
		 * checked against GLib 2.88.3 rather than assumed.
		 *
		 * PodModuleClass.activate is handed no context -- otel is
		 * a handler, so it has no start(GMainContext *) to be
		 * given one in -- and the engine does not push its own
		 * around the call, so the thread-default is as close as
		 * this module can get and is right whenever an embedded
		 * host pushed its context before driving the engine. If a
		 * context ever reaches a module through the base class,
		 * this is one of the two call sites that wants it; the
		 * other is PodMqttBroker.
		 *
		 * The GSource is held rather than its id for the same
		 * reason: g_source_remove() searches the global default,
		 * which is now not necessarily where this landed.
		 */
		self->flush_source = pod_timeout_source_attach(
			g_main_context_get_thread_default(),
			self->flush_interval_ms, flush_timer_cb, self);
	}

	return TRUE;
}

static void
pod_otel_module_deactivate(PodModule *module)
{
	PodOtelModule *self = POD_OTEL_MODULE(module);

	/* Stop auto-flush timer */
	pod_source_clear(&self->flush_source);

	/* Final flush */
	flush_pending(self, NULL, NULL, NULL);
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

static void
pod_otel_module_finalize(GObject *object)
{
	PodOtelModule *self = POD_OTEL_MODULE(object);

	pod_source_clear(&self->flush_source);

	g_free(self->endpoint);
	g_free(self->service_name);

	g_clear_object(&self->session);

	if (self->active_spans != NULL)
		g_hash_table_unref(self->active_spans);
	if (self->pending_spans != NULL)
		json_array_unref(self->pending_spans);
	if (self->pending_metrics != NULL)
		json_array_unref(self->pending_metrics);
	if (self->pending_logs != NULL)
		json_array_unref(self->pending_logs);

	G_OBJECT_CLASS(pod_otel_module_parent_class)->finalize(object);
}

/*
 * The settings the help has always listed. Without a property for each of
 * them a configured endpoint was dropped, and everything went to localhost.
 */
enum
{
	PROP_0,
	PROP_ENDPOINT,
	PROP_SERVICE_NAME,
	PROP_FLUSH_INTERVAL_MS
};

static void
pod_otel_module_get_property(GObject    *object,
                             guint       prop_id,
                             GValue     *value,
                             GParamSpec *pspec)
{
	PodOtelModule *self = POD_OTEL_MODULE(object);

	switch (prop_id)
	{
	case PROP_ENDPOINT:
		g_value_set_string(value, self->endpoint);
		break;
	case PROP_SERVICE_NAME:
		g_value_set_string(value, self->service_name);
		break;
	case PROP_FLUSH_INTERVAL_MS:
		g_value_set_uint(value, self->flush_interval_ms);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		break;
	}
}

/* An empty endpoint or service name is the default, not an empty one. */
static void
pod_otel_module_set_property(GObject      *object,
                             guint         prop_id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
	PodOtelModule *self = POD_OTEL_MODULE(object);
	const gchar   *text;

	switch (prop_id)
	{
	case PROP_ENDPOINT:
		text = g_value_get_string(value);
		g_free(self->endpoint);
		self->endpoint = g_strdup((text != NULL && *text != '\0')
		                          ? text : OTEL_DEFAULT_ENDPOINT);
		break;
	case PROP_SERVICE_NAME:
		text = g_value_get_string(value);
		g_free(self->service_name);
		self->service_name = g_strdup((text != NULL && *text != '\0')
		                              ? text : OTEL_DEFAULT_SERVICE_NAME);
		break;
	case PROP_FLUSH_INTERVAL_MS:
		self->flush_interval_ms = g_value_get_uint(value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		break;
	}
}

static void
pod_otel_module_class_init(PodOtelModuleClass *klass)
{
	GObjectClass   *gobject_class = G_OBJECT_CLASS(klass);
	PodModuleClass *module_class  = POD_MODULE_CLASS(klass);

	gobject_class->finalize     = pod_otel_module_finalize;
	gobject_class->get_property = pod_otel_module_get_property;
	gobject_class->set_property = pod_otel_module_set_property;

	g_object_class_install_property(gobject_class, PROP_ENDPOINT,
		g_param_spec_string("endpoint", "Endpoint",
		                    "OTLP HTTP endpoint", OTEL_DEFAULT_ENDPOINT,
		                    G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
	g_object_class_install_property(gobject_class, PROP_SERVICE_NAME,
		g_param_spec_string("service-name", "Service name",
		                    "The service.name resource attribute",
		                    OTEL_DEFAULT_SERVICE_NAME,
		                    G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
	g_object_class_install_property(gobject_class, PROP_FLUSH_INTERVAL_MS,
		g_param_spec_uint("flush-interval-ms", "Flush interval",
		                  "Milliseconds between two automatic exports "
		                  "(0 = none)",
		                  0, G_MAXUINT, OTEL_DEFAULT_FLUSH_MS,
		                  G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

	module_class->get_name           = pod_otel_module_get_name;
	module_class->get_description    = pod_otel_module_get_description;
	module_class->get_config_example = pod_otel_module_get_config_example;
	module_class->get_help           = pod_otel_module_get_help;
	module_class->activate           = pod_otel_module_activate;
	module_class->deactivate         = pod_otel_module_deactivate;
}

static void
pod_otel_module_init(PodOtelModule *self)
{
	self->endpoint         = g_strdup(OTEL_DEFAULT_ENDPOINT);
	self->service_name     = g_strdup(OTEL_DEFAULT_SERVICE_NAME);
	self->session          = soup_session_new();
	self->active_spans     = g_hash_table_new_full(g_str_hash, g_str_equal,
	                                                g_free, otel_span_free);
	self->pending_spans    = json_array_new();
	self->pending_metrics  = json_array_new();
	self->pending_logs     = json_array_new();
	self->flush_interval_ms = OTEL_DEFAULT_FLUSH_MS;
	self->flush_source     = NULL;
	self->spans_exported   = 0;
	self->metrics_exported = 0;
	self->logs_exported    = 0;
}

/* ------------------------------------------------------------------ */
/* Module entry point                                                 */
/* ------------------------------------------------------------------ */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
	return POD_TYPE_OTEL_MODULE;
}
