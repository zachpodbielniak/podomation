/*
 * pod-admin-server.c - Admin API server (JSON-RPC 2.0 over Unix socket)
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>
#include <gio/gio.h>
#include <gio/gunixsocketaddress.h>

#include "pod-admin-server.h"
#include "pod-engine.h"
#include "pod-source.h"
#include "pod-engine-stats.h"
#include "pod-pod.h"
#include "pod-enums.h"
#include "config/pod-config.h"
#include "pod-error.h"
#include "pod-tracer.h"

/**
 * SECTION:pod-admin-server
 * @title: PodAdminServer
 * @short_description: Admin API over Unix domain socket
 *
 * #PodAdminServer provides a JSON-RPC 2.0 interface over a Unix domain
 * socket for managing a running #PodEngine.  Clients send newline-
 * delimited JSON requests and receive JSON responses.
 *
 * Supported methods:
 *
 *  - `engine.status`  — returns engine state and uptime
 *  - `engine.stats`   — returns all PodEngineStats counters
 *  - `engine.reload`  — triggers configuration reload
 *  - `engine.stop`    — triggers graceful shutdown
 *  - `pods.list`      — lists all pod names
 *  - `stats.reset`    — resets statistics counters
 */

struct _PodAdminServer
{
    GObject           parent_instance;

    PodEngine        *engine;         /* weak ref, owned by caller */
    GSocketService   *socket_service;
    gchar            *socket_path;    /* path to remove on stop */
    gboolean          running;
};

G_DEFINE_FINAL_TYPE(PodAdminServer, pod_admin_server, G_TYPE_OBJECT)

/* ------------------------------------------------------------------ */
/* Internal: state name helper                                         */
/* ------------------------------------------------------------------ */

static const gchar *
engine_state_to_string(PodEngineState state)
{
    switch (state) {
    case POD_ENGINE_STATE_IDLE:
        return "idle";
    case POD_ENGINE_STATE_RUNNING:
        return "running";
    case POD_ENGINE_STATE_SHUTTING_DOWN:
        return "shutting_down";
    case POD_ENGINE_STATE_STOPPED:
        return "stopped";
    default:
        return "unknown";
    }
}

/* ------------------------------------------------------------------ */
/* Internal: JSON-RPC helpers                                          */
/* ------------------------------------------------------------------ */

/*
 * Escape a string for JSON output.  Handles double-quotes,
 * backslashes, and control characters.
 */
static void
json_append_escaped(GString *buf, const gchar *str)
{
    const gchar *p;

    if (str == NULL) {
        g_string_append(buf, "null");
        return;
    }

    g_string_append_c(buf, '"');
    for (p = str; *p != '\0'; p++) {
        switch (*p) {
        case '"':
            g_string_append(buf, "\\\"");
            break;
        case '\\':
            g_string_append(buf, "\\\\");
            break;
        case '\n':
            g_string_append(buf, "\\n");
            break;
        case '\r':
            g_string_append(buf, "\\r");
            break;
        case '\t':
            g_string_append(buf, "\\t");
            break;
        default:
            if ((guchar)*p < 0x20) {
                g_string_append_printf(buf, "\\u%04x",
                                       (guint)(guchar)*p);
            } else {
                g_string_append_c(buf, *p);
            }
            break;
        }
    }
    g_string_append_c(buf, '"');
}

/*
 * Build a JSON-RPC 2.0 success response.
 * @id_raw: the raw JSON "id" field from the request (string or number).
 * @result_json: a JSON fragment for the "result" field (already formatted).
 */
static gchar *
jsonrpc_success(const gchar *id_raw, const gchar *result_json)
{
    GString *buf;

    buf = g_string_sized_new(256);
    g_string_append(buf, "{\"jsonrpc\":\"2.0\",\"result\":");
    g_string_append(buf, result_json);
    g_string_append(buf, ",\"id\":");
    g_string_append(buf, id_raw ? id_raw : "null");
    g_string_append(buf, "}\n");

    return g_string_free(buf, FALSE);
}

/*
 * Build a JSON-RPC 2.0 error response.
 */
static gchar *
jsonrpc_error(const gchar *id_raw, gint code, const gchar *message)
{
    GString *buf;

    buf = g_string_sized_new(256);
    g_string_append(buf, "{\"jsonrpc\":\"2.0\",\"error\":{\"code\":");
    g_string_append_printf(buf, "%d", code);
    g_string_append(buf, ",\"message\":");
    json_append_escaped(buf, message);
    g_string_append(buf, "},\"id\":");
    g_string_append(buf, id_raw ? id_raw : "null");
    g_string_append(buf, "}\n");

    return g_string_free(buf, FALSE);
}

/* ------------------------------------------------------------------ */
/* Internal: simple JSON field extraction                              */
/* ------------------------------------------------------------------ */

/*
 * Extract the "method" string from a JSON-RPC request.
 * Returns a newly allocated string or NULL.
 */
static gchar *
extract_json_string_field(const gchar *json, const gchar *field)
{
    gchar *search_key;
    const gchar *start;
    const gchar *end;
    gchar *value;

    search_key = g_strdup_printf("\"%s\"", field);
    start = strstr(json, search_key);
    g_free(search_key);

    if (start == NULL)
        return NULL;

    /* Skip past the key and find the colon */
    start += strlen(field) + 2; /* skip past "field" */
    while (*start == ' ' || *start == '\t' || *start == ':')
        start++;

    if (*start != '"')
        return NULL;

    start++; /* skip opening quote */
    end = strchr(start, '"');
    if (end == NULL)
        return NULL;

    value = g_strndup(start, (gsize)(end - start));
    return value;
}

/*
 * Extract the "id" field as raw JSON (could be string, number, or null).
 * Returns a newly allocated string or NULL.
 */
static gchar *
extract_json_id(const gchar *json)
{
    const gchar *start;
    const gchar *end;

    start = strstr(json, "\"id\"");
    if (start == NULL)
        return NULL;

    start += 4; /* skip past "id" */
    while (*start == ' ' || *start == '\t' || *start == ':')
        start++;

    if (*start == '\0')
        return NULL;

    /* If it's a string, find the closing quote */
    if (*start == '"') {
        end = strchr(start + 1, '"');
        if (end == NULL)
            return NULL;
        return g_strndup(start, (gsize)(end - start + 1));
    }

    /* If it's a number or null, read until comma, brace, or whitespace */
    end = start;
    while (*end != '\0' && *end != ',' && *end != '}' &&
           *end != ' ' && *end != '\t' && *end != '\n')
        end++;

    return g_strndup(start, (gsize)(end - start));
}

/* ------------------------------------------------------------------ */
/* Internal: method handlers                                           */
/* ------------------------------------------------------------------ */

static gchar *
handle_engine_status(PodAdminServer *self, const gchar *id_raw)
{
    GString *result;
    const PodEngineStats *stats;
    gint64 uptime_us;

    stats = pod_engine_get_stats(self->engine);
    uptime_us = g_get_monotonic_time() - stats->start_time_us;

    result = g_string_sized_new(128);
    g_string_append(result, "{\"state\":");
    json_append_escaped(result,
                        engine_state_to_string(
                            pod_engine_get_state(self->engine)));
    g_string_append_printf(result,
                           ",\"uptime_seconds\":%.3f}",
                           (gdouble)uptime_us / 1000000.0);

    {
        g_autofree gchar *result_str = g_string_free(result, FALSE);
        return jsonrpc_success(id_raw, result_str);
    }
}

static gchar *
handle_engine_stats(PodAdminServer *self, const gchar *id_raw)
{
    GString *result;
    const PodEngineStats *stats;
    gint64 uptime_us;

    stats = pod_engine_get_stats(self->engine);
    uptime_us = g_get_monotonic_time() - stats->start_time_us;

    result = g_string_sized_new(512);
    g_string_append_printf(result,
        "{"
        "\"uptime_seconds\":%.3f,"
        "\"events_dispatched\":%" G_GUINT64_FORMAT ","
        "\"handlers_called\":%" G_GUINT64_FORMAT ","
        "\"handlers_succeeded\":%" G_GUINT64_FORMAT ","
        "\"handlers_failed\":%" G_GUINT64_FORMAT ","
        "\"handler_timeouts\":%" G_GUINT64_FORMAT ","
        "\"conditionals_evaluated\":%" G_GUINT64_FORMAT ","
        "\"interpolations_performed\":%" G_GUINT64_FORMAT ","
        "\"interpolation_errors\":%" G_GUINT64_FORMAT ","
        "\"retries_attempted\":%" G_GUINT64_FORMAT ","
        "\"retry_blocks_exhausted\":%" G_GUINT64_FORMAT ","
        "\"parallel_blocks_executed\":%" G_GUINT64_FORMAT ","
        "\"circuit_breaker_rejections\":%" G_GUINT64_FORMAT ","
        "\"guards_evaluated\":%" G_GUINT64_FORMAT ","
        "\"guards_filtered\":%" G_GUINT64_FORMAT ","
        "\"includes_resolved\":%" G_GUINT64_FORMAT ","
        "\"config_reloads\":%" G_GUINT64_FORMAT ","
        "\"handler_duration_total_us\":%" G_GUINT64_FORMAT
        "}",
        (gdouble)uptime_us / 1000000.0,
        stats->events_dispatched,
        stats->handlers_called,
        stats->handlers_succeeded,
        stats->handlers_failed,
        stats->handler_timeouts,
        stats->conditionals_evaluated,
        stats->interpolations_performed,
        stats->interpolation_errors,
        stats->retries_attempted,
        stats->retry_blocks_exhausted,
        stats->parallel_blocks_executed,
        stats->circuit_breaker_rejections,
        stats->guards_evaluated,
        stats->guards_filtered,
        stats->includes_resolved,
        stats->config_reloads,
        stats->handler_duration_total_us);

    {
        g_autofree gchar *result_str = g_string_free(result, FALSE);
        return jsonrpc_success(id_raw, result_str);
    }
}

static gchar *
handle_engine_reload(PodAdminServer *self, const gchar *id_raw)
{
    g_autoptr(GError) err = NULL;

    if (!pod_engine_reload_config(self->engine, &err)) {
        return jsonrpc_error(id_raw, -32000, err->message);
    }

    return jsonrpc_success(id_raw, "{\"status\":\"ok\"}");
}

/*
 * Stops the engine from an idle rather than from inside the request
 * handler, so the "stopping" reply is written before the loop it is
 * being written on goes away.
 *
 * A GSourceFunc rather than the (GSourceOnceFunc)pod_engine_stop cast
 * this used to be: the cast is a function-pointer type mismatch and the
 * one-shot form has no context-taking twin.
 */
static gboolean
admin_stop_engine_cb(gpointer user_data)
{
    pod_engine_stop(POD_ENGINE(user_data));

    return G_SOURCE_REMOVE;
}

static gchar *
handle_engine_stop(PodAdminServer *self, const gchar *id_raw)
{
    gchar   *response;
    GSource *stop_idle;

    /* Send the response before stopping */
    response = jsonrpc_success(id_raw, "{\"status\":\"stopping\"}");

    /*
     * Schedule stop on the engine's own context. g_idle_add_once()
     * attaches to the *global default* one however the thread-default is
     * set, so under an embedded engine `engine.stop` answered
     * "stopping" and stopped nothing: the idle sat on a loop nobody
     * runs. The engine knows its context, and this is the one call site
     * here that can ask -- so it does, rather than settling for the
     * thread-default.
     *
     * Nothing holds the source afterwards: it is a one-shot that must
     * outlive this function and has no cancel path, so the reference is
     * handed to the context the way g_idle_add() does.
     */
    stop_idle = pod_idle_source_attach(
        pod_engine_get_main_context(self->engine),
        admin_stop_engine_cb, self->engine);
    g_source_unref(stop_idle);

    return response;
}

static gchar *
handle_pods_list(PodAdminServer *self, const gchar *id_raw)
{
    GString *result;
    GPtrArray *pods;
    guint i;

    pods = pod_engine_get_pods(self->engine);

    result = g_string_sized_new(256);
    g_string_append_c(result, '[');

    if (pods != NULL) {
        for (i = 0; i < pods->len; i++) {
            PodPod *pod;
            const gchar *name;

            if (i > 0)
                g_string_append_c(result, ',');

            pod = g_ptr_array_index(pods, i);
            name = pod_pod_get_name(pod);
            json_append_escaped(result, name);
        }
    }

    g_string_append_c(result, ']');

    {
        g_autofree gchar *result_str = g_string_free(result, FALSE);
        return jsonrpc_success(id_raw, result_str);
    }
}

static gchar *
handle_stats_reset(PodAdminServer *self, const gchar *id_raw)
{
    pod_engine_reset_stats(self->engine);
    return jsonrpc_success(id_raw, "{\"status\":\"ok\"}");
}

/* ------------------------------------------------------------------ */
/* Internal: trace control handlers                                    */
/* ------------------------------------------------------------------ */

/*
 * ensure_tracer:
 *
 * Gets the current tracer from the engine, creating and attaching one
 * if none exists yet.
 *
 * Returns: (transfer none): the engine's PodTracer (never NULL)
 */
static PodTracer *
ensure_tracer(PodAdminServer *self)
{
    PodTracer *tracer;

    tracer = pod_engine_get_tracer(self->engine);
    if (tracer == NULL)
    {
        tracer = pod_tracer_new();
        pod_engine_set_tracer(self->engine, tracer);
        g_object_unref(tracer);
        tracer = pod_engine_get_tracer(self->engine);
    }

    return tracer;
}

/*
 * extract_json_string_param:
 *
 * Extracts a JSON string value for @key from the "params" object in
 * the JSON-RPC request line.  Returns a newly allocated string or NULL.
 */
static gchar *
extract_json_string_param(const gchar *line, const gchar *key)
{
    const gchar *params_start;
    gchar        search_key[128];
    const gchar *found;
    const gchar *val_start;
    const gchar *val_end;

    if (line == NULL || key == NULL)
        return NULL;

    params_start = strstr(line, "\"params\"");
    if (params_start == NULL)
        return NULL;

    g_snprintf(search_key, sizeof(search_key), "\"%s\"", key);
    found = strstr(params_start, search_key);
    if (found == NULL)
        return NULL;

    val_start = found + strlen(search_key);
    while (*val_start == ' ' || *val_start == ':' || *val_start == ' ')
        val_start++;

    if (*val_start != '"')
        return NULL;
    val_start++;

    val_end = strchr(val_start, '"');
    if (val_end == NULL)
        return NULL;

    return g_strndup(val_start, val_end - val_start);
}

static gchar *
handle_trace_enable(PodAdminServer *self, const gchar *id_raw,
                    const gchar *line)
{
    PodTracer     *tracer;
    gchar         *level_str;
    gchar         *format_str;
    gchar         *filter_str;
    PodTraceLevel  level;
    PodTraceFormat format;

    tracer     = ensure_tracer(self);
    level_str  = extract_json_string_param(line, "level");
    format_str = extract_json_string_param(line, "format");
    filter_str = extract_json_string_param(line, "filter");

    level  = level_str  ? pod_tracer_level_from_string(level_str)   : POD_TRACE_LEVEL_NORMAL;
    format = format_str ? pod_tracer_format_from_string(format_str) : pod_tracer_get_format(tracer);

    if (level == POD_TRACE_LEVEL_NONE)
        level = POD_TRACE_LEVEL_NORMAL;

    pod_tracer_set_level(tracer, level);
    pod_tracer_set_format(tracer, format);

    if (filter_str != NULL)
        pod_tracer_set_filter(tracer, filter_str);

    g_free(level_str);
    g_free(format_str);
    g_free(filter_str);

    return jsonrpc_success(id_raw, "{\"status\":\"tracing enabled\"}");
}

static gchar *
handle_trace_disable(PodAdminServer *self, const gchar *id_raw)
{
    PodTracer *tracer;

    tracer = pod_engine_get_tracer(self->engine);
    if (tracer != NULL)
        pod_tracer_set_level(tracer, POD_TRACE_LEVEL_NONE);

    return jsonrpc_success(id_raw, "{\"status\":\"tracing disabled\"}");
}

static gchar *
handle_trace_set_level(PodAdminServer *self, const gchar *id_raw,
                       const gchar *line)
{
    PodTracer     *tracer;
    gchar         *level_str;
    PodTraceLevel  level;

    tracer    = ensure_tracer(self);
    level_str = extract_json_string_param(line, "level");
    level     = pod_tracer_level_from_string(level_str);

    pod_tracer_set_level(tracer, level);
    g_free(level_str);

    return jsonrpc_success(id_raw, "{\"status\":\"ok\"}");
}

static gchar *
handle_trace_set_format(PodAdminServer *self, const gchar *id_raw,
                        const gchar *line)
{
    PodTracer      *tracer;
    gchar          *format_str;
    PodTraceFormat  format;

    tracer     = ensure_tracer(self);
    format_str = extract_json_string_param(line, "format");
    format     = pod_tracer_format_from_string(format_str);

    pod_tracer_set_format(tracer, format);
    g_free(format_str);

    return jsonrpc_success(id_raw, "{\"status\":\"ok\"}");
}

static gchar *
handle_trace_set_filter(PodAdminServer *self, const gchar *id_raw,
                        const gchar *line)
{
    PodTracer   *tracer;
    gchar       *filter;

    tracer = ensure_tracer(self);
    filter = extract_json_string_param(line, "filter");

    pod_tracer_set_filter(tracer, filter);
    g_free(filter);

    return jsonrpc_success(id_raw, "{\"status\":\"ok\"}");
}

static gchar *
handle_trace_status(PodAdminServer *self, const gchar *id_raw)
{
    PodTracer     *tracer;
    const gchar   *level_str;
    const gchar   *format_str;
    const gchar   *filter;
    GString       *result;

    tracer = pod_engine_get_tracer(self->engine);

    if (tracer == NULL)
    {
        return jsonrpc_success(id_raw,
                               "{\"enabled\":false,\"level\":\"none\"}");
    }

    switch (pod_tracer_get_level(tracer))
    {
    case POD_TRACE_LEVEL_NONE:       level_str = "none";       break;
    case POD_TRACE_LEVEL_NORMAL:     level_str = "normal";     break;
    case POD_TRACE_LEVEL_VERBOSE:    level_str = "verbose";    break;
    case POD_TRACE_LEVEL_SCOPE_DUMP: level_str = "scope-dump"; break;
    default:                         level_str = "unknown";    break;
    }

    switch (pod_tracer_get_format(tracer))
    {
    case POD_TRACE_FORMAT_PRETTY:  format_str = "pretty";  break;
    case POD_TRACE_FORMAT_JSON:    format_str = "json";    break;
    case POD_TRACE_FORMAT_COMPACT: format_str = "compact"; break;
    default:                       format_str = "pretty";  break;
    }

    filter = pod_tracer_get_filter(tracer);
    result = g_string_new(NULL);

    g_string_append_printf(result,
                           "{\"enabled\":%s,\"level\":\"%s\","
                           "\"format\":\"%s\",\"redact\":%s,"
                           "\"filter\":\"%s\","
                           "\"max_payload\":%" G_GSIZE_FORMAT "}",
                           pod_tracer_get_level(tracer) > POD_TRACE_LEVEL_NONE
                               ? "true" : "false",
                           level_str,
                           format_str,
                           pod_tracer_get_redact(tracer) ? "true" : "false",
                           filter ? filter : "",
                           pod_tracer_get_max_payload(tracer));

    {
        g_autofree gchar *result_str = g_string_free(result, FALSE);
        return jsonrpc_success(id_raw, result_str);
    }
}

/* ------------------------------------------------------------------ */
/* Internal: dispatch a single JSON-RPC request                        */
/* ------------------------------------------------------------------ */

static gchar *
dispatch_request(PodAdminServer *self, const gchar *line)
{
    g_autofree gchar *method = NULL;
    g_autofree gchar *id_raw = NULL;

    if (line == NULL || *line == '\0')
        return NULL;

    method = extract_json_string_field(line, "method");
    id_raw = extract_json_id(line);

    if (method == NULL) {
        return jsonrpc_error(id_raw, -32600,
                             "Invalid Request: missing method");
    }

    if (strcmp(method, "engine.status") == 0)
        return handle_engine_status(self, id_raw);
    if (strcmp(method, "engine.stats") == 0)
        return handle_engine_stats(self, id_raw);
    if (strcmp(method, "engine.reload") == 0)
        return handle_engine_reload(self, id_raw);
    if (strcmp(method, "engine.stop") == 0)
        return handle_engine_stop(self, id_raw);
    if (strcmp(method, "pods.list") == 0)
        return handle_pods_list(self, id_raw);
    if (strcmp(method, "stats.reset") == 0)
        return handle_stats_reset(self, id_raw);
    if (strcmp(method, "trace.enable") == 0)
        return handle_trace_enable(self, id_raw, line);
    if (strcmp(method, "trace.disable") == 0)
        return handle_trace_disable(self, id_raw);
    if (strcmp(method, "trace.set_level") == 0)
        return handle_trace_set_level(self, id_raw, line);
    if (strcmp(method, "trace.set_format") == 0)
        return handle_trace_set_format(self, id_raw, line);
    if (strcmp(method, "trace.set_filter") == 0)
        return handle_trace_set_filter(self, id_raw, line);
    if (strcmp(method, "trace.status") == 0)
        return handle_trace_status(self, id_raw);

    return jsonrpc_error(id_raw, -32601, "Method not found");
}

/* ------------------------------------------------------------------ */
/* Internal: connection handler                                        */
/* ------------------------------------------------------------------ */

static gboolean
on_incoming(GSocketService    *service,
            GSocketConnection *connection,
            GObject           *source_object,
            gpointer           user_data)
{
    PodAdminServer *self = POD_ADMIN_SERVER(user_data);
    GInputStream   *in;
    GOutputStream  *out;
    g_autoptr(GDataInputStream) data_in = NULL;

    (void)service;
    (void)source_object;

    in  = g_io_stream_get_input_stream(G_IO_STREAM(connection));
    out = g_io_stream_get_output_stream(G_IO_STREAM(connection));

    data_in = g_data_input_stream_new(in);
    g_data_input_stream_set_newline_type(data_in,
                                         G_DATA_STREAM_NEWLINE_TYPE_LF);

    /* Read newline-delimited JSON requests */
    for (;;) {
        g_autofree gchar *line = NULL;
        g_autofree gchar *response = NULL;
        gsize line_len;

        line = g_data_input_stream_read_line(data_in, &line_len,
                                             NULL, NULL);
        if (line == NULL)
            break;

        /* Skip empty lines */
        if (line_len == 0)
            continue;

        response = dispatch_request(self, line);
        if (response != NULL) {
            g_output_stream_write_all(out, response,
                                      strlen(response),
                                      NULL, NULL, NULL);
        }
    }

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* GObject lifecycle                                                   */
/* ------------------------------------------------------------------ */

static void
pod_admin_server_dispose(GObject *object)
{
    PodAdminServer *self = POD_ADMIN_SERVER(object);

    pod_admin_server_stop(self);

    G_OBJECT_CLASS(pod_admin_server_parent_class)->dispose(object);
}

static void
pod_admin_server_finalize(GObject *object)
{
    PodAdminServer *self = POD_ADMIN_SERVER(object);

    g_clear_pointer(&self->socket_path, g_free);

    G_OBJECT_CLASS(pod_admin_server_parent_class)->finalize(object);
}

static void
pod_admin_server_class_init(PodAdminServerClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS(klass);

    object_class->dispose  = pod_admin_server_dispose;
    object_class->finalize = pod_admin_server_finalize;
}

static void
pod_admin_server_init(PodAdminServer *self)
{
    self->engine         = NULL;
    self->socket_service = NULL;
    self->socket_path    = NULL;
    self->running        = FALSE;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

PodAdminServer *
pod_admin_server_new(PodEngine *engine)
{
    PodAdminServer *self;

    g_return_val_if_fail(engine != NULL, NULL);

    self = g_object_new(POD_TYPE_ADMIN_SERVER, NULL);
    self->engine = engine;

    return self;
}

gboolean
pod_admin_server_start(PodAdminServer  *self,
                       GError         **error)
{
    PodConfig *config;
    const gchar *sock_path;
    g_autoptr(GSocketAddress) address = NULL;

    g_return_val_if_fail(POD_IS_ADMIN_SERVER(self), FALSE);

    if (self->running)
        return TRUE;

    config = pod_engine_get_config(self->engine);
    sock_path = pod_config_get_admin_socket_path(config);

    /* Remove stale socket file if it exists */
    if (g_file_test(sock_path, G_FILE_TEST_EXISTS)) {
        if (g_unlink(sock_path) != 0) {
            g_set_error(error, POD_ERROR, POD_ERROR_ADMIN_SOCKET,
                        "Cannot remove stale socket: %s",
                        sock_path);
            return FALSE;
        }
    }

    address = g_unix_socket_address_new(sock_path);

    self->socket_service = g_socket_service_new();

    if (!g_socket_listener_add_address(
            G_SOCKET_LISTENER(self->socket_service),
            address,
            G_SOCKET_TYPE_STREAM,
            G_SOCKET_PROTOCOL_DEFAULT,
            NULL,   /* source_object */
            NULL,   /* effective_address */
            error))
    {
        g_clear_object(&self->socket_service);
        return FALSE;
    }

    g_signal_connect(self->socket_service, "incoming",
                     G_CALLBACK(on_incoming), self);

    g_socket_service_start(self->socket_service);
    self->socket_path = g_strdup(sock_path);
    self->running = TRUE;

    g_info("Admin server listening on %s", sock_path);

    return TRUE;
}

void
pod_admin_server_stop(PodAdminServer *self)
{
    g_return_if_fail(POD_IS_ADMIN_SERVER(self));

    if (!self->running)
        return;

    if (self->socket_service != NULL) {
        g_socket_service_stop(self->socket_service);
        g_socket_listener_close(
            G_SOCKET_LISTENER(self->socket_service));
        g_clear_object(&self->socket_service);
    }

    /* Clean up the socket file */
    if (self->socket_path != NULL) {
        g_unlink(self->socket_path);
        g_clear_pointer(&self->socket_path, g_free);
    }

    self->running = FALSE;
}
