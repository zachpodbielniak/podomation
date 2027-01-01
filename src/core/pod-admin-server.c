/*
 * pod-admin-server.c - Admin API server (JSON-RPC 2.0 over Unix socket)
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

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
#include "pod-util.h"

#include <json-glib/json-glib.h>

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
    gint              lock_fd;        /* flock on <socket_path>.lock, or -1 */
    GMainContext     *context;        /* the engine's, captured at start */
    gboolean          running;        /* read and written on the engine's thread */
};

/*
 * The most one request line may hold. A line was read with
 * g_data_input_stream_read_line(), which grows until a newline comes.
 */
#define ADMIN_MAX_LINE_BYTES   (64 * 1024)

/* How long a connection may sit without sending a whole request. */
#define ADMIN_IDLE_TIMEOUT_S   (30)

/* How long a request waits for the engine's loop to run it. */
#define ADMIN_DISPATCH_TIMEOUT_MS (10000)

/* Connections served at once, each on a thread of its own. */
#define ADMIN_MAX_THREADS      (4)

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
/* Internal: request parsing                                           */
/* ------------------------------------------------------------------ */

/*
 * Requests used to be picked apart with strstr(): "method" was found
 * wherever the text "method" first appeared -- inside params, say -- and
 * the id was copied out raw and echoed into the reply, so an id holding
 * a quote broke the reply's JSON (VENTURE #897). A request is parsed
 * now, and the id that goes back is one json-glib wrote.
 */

/* A params string, or NULL when absent or not a string. */
static gchar *
params_string(JsonObject  *params,
              const gchar *key)
{
    JsonNode *node;

    if (params == NULL || !json_object_has_member(params, key))
        return NULL;

    node = json_object_get_member(params, key);
    if (!JSON_NODE_HOLDS_VALUE(node) ||
        json_node_get_value_type(node) != G_TYPE_STRING)
        return NULL;

    return g_strdup(json_node_get_string(node));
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
        "\"handler_duration_total_us\":%" G_GUINT64_FORMAT ","
        "\"events_dropped\":%" G_GUINT64_FORMAT ","
        "\"pipes_ended\":%" G_GUINT64_FORMAT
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
        stats->handler_duration_total_us,
        stats->events_dropped,
        pod_engine_get_ended_pipe_count(self->engine));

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

static gchar *
handle_trace_enable(PodAdminServer *self, const gchar *id_raw,
                    JsonObject *params)
{
    PodTracer     *tracer;
    gchar         *level_str;
    gchar         *format_str;
    gchar         *filter_str;
    PodTraceLevel  level;
    PodTraceFormat format;

    tracer     = ensure_tracer(self);
    level_str  = params_string(params, "level");
    format_str = params_string(params, "format");
    filter_str = params_string(params, "filter");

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
                       JsonObject *params)
{
    PodTracer     *tracer;
    gchar         *level_str;
    PodTraceLevel  level;

    tracer    = ensure_tracer(self);
    level_str = params_string(params, "level");
    level     = pod_tracer_level_from_string(level_str);

    pod_tracer_set_level(tracer, level);
    g_free(level_str);

    return jsonrpc_success(id_raw, "{\"status\":\"ok\"}");
}

static gchar *
handle_trace_set_format(PodAdminServer *self, const gchar *id_raw,
                        JsonObject *params)
{
    PodTracer      *tracer;
    gchar          *format_str;
    PodTraceFormat  format;

    tracer     = ensure_tracer(self);
    format_str = params_string(params, "format");
    format     = pod_tracer_format_from_string(format_str);

    pod_tracer_set_format(tracer, format);
    g_free(format_str);

    return jsonrpc_success(id_raw, "{\"status\":\"ok\"}");
}

static gchar *
handle_trace_set_filter(PodAdminServer *self, const gchar *id_raw,
                        JsonObject *params)
{
    PodTracer   *tracer;
    gchar       *filter;

    tracer = ensure_tracer(self);
    filter = params_string(params, "filter");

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
    g_autoptr(JsonParser) parser = NULL;
    g_autofree gchar     *id_raw = NULL;
    JsonNode             *root;
    JsonObject           *request;
    JsonObject           *params = NULL;
    JsonNode             *node;
    const gchar          *method = NULL;

    if (line == NULL || *line == '\0')
        return NULL;

    parser = json_parser_new();
    if (!json_parser_load_from_data(parser, line, -1, NULL) ||
        (root = json_parser_get_root(parser)) == NULL ||
        !JSON_NODE_HOLDS_OBJECT(root) ||
        (request = json_node_get_object(root)) == NULL)
        return jsonrpc_error(NULL, -32700, "Parse error");

    /* The id is echoed only as a string, a number or null, re-encoded. */
    if (json_object_has_member(request, "id"))
    {
        node = json_object_get_member(request, "id");
        if (JSON_NODE_HOLDS_NULL(node) ||
            (JSON_NODE_HOLDS_VALUE(node) &&
             (json_node_get_value_type(node) == G_TYPE_STRING ||
              json_node_get_value_type(node) == G_TYPE_INT64 ||
              json_node_get_value_type(node) == G_TYPE_DOUBLE)))
            id_raw = json_to_string(node, FALSE);
        else
            return jsonrpc_error(NULL, -32600,
                                 "Invalid Request: bad id");
    }

    if (json_object_has_member(request, "method"))
    {
        node = json_object_get_member(request, "method");
        if (JSON_NODE_HOLDS_VALUE(node) &&
            json_node_get_value_type(node) == G_TYPE_STRING)
            method = json_node_get_string(node);
    }

    if (method == NULL) {
        return jsonrpc_error(id_raw, -32600,
                             "Invalid Request: missing method");
    }

    if (json_object_has_member(request, "params"))
    {
        node = json_object_get_member(request, "params");
        if (JSON_NODE_HOLDS_OBJECT(node))
            params = json_node_get_object(node);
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
        return handle_trace_enable(self, id_raw, params);
    if (strcmp(method, "trace.disable") == 0)
        return handle_trace_disable(self, id_raw);
    if (strcmp(method, "trace.set_level") == 0)
        return handle_trace_set_level(self, id_raw, params);
    if (strcmp(method, "trace.set_format") == 0)
        return handle_trace_set_format(self, id_raw, params);
    if (strcmp(method, "trace.set_filter") == 0)
        return handle_trace_set_filter(self, id_raw, params);
    if (strcmp(method, "trace.status") == 0)
        return handle_trace_status(self, id_raw);

    return jsonrpc_error(id_raw, -32601, "Method not found");
}

/* ------------------------------------------------------------------ */
/* Internal: connection handler                                        */
/* ------------------------------------------------------------------ */

/*
 * A request handed to the engine's thread. The server is referenced so
 * a request that outlives a stop() still has one to answer from.
 */
typedef struct
{
    PodAdminServer *server;
    gchar          *line;
} AdminCall;

static void
admin_call_free(gpointer data)
{
    AdminCall *call = data;

    g_object_unref(call->server);
    g_free(call->line);
    g_free(call);
}

static gpointer
admin_call_run(gpointer data)
{
    AdminCall *call = data;

    /*
     * On the engine's thread, as stop() is, so this is not a race: a
     * connection thread still reading after stop() -- the engine may be
     * gone by then -- gets a refusal, never a call into it.
     */
    if (!call->server->running)
        return jsonrpc_error(NULL, -32000, "The admin server has stopped");

    return dispatch_request(call->server, call->line);
}

/*
 * Reads one line of at most ADMIN_MAX_LINE_BYTES into @line from
 * @pending and @in. Returns FALSE at the end of the connection, on an
 * error or timeout, or on a line over the bound -- which ends the
 * connection rather than being buffered without limit.
 */
static gboolean
admin_read_line(GInputStream *in,
                GString      *pending,
                GString      *line)
{
    gchar buf[4096];

    for (;;)
    {
        const gchar *nl = memchr(pending->str, '\n', pending->len);
        gssize       n;

        if (nl != NULL)
        {
            gsize len = (gsize)(nl - pending->str);

            if (len > ADMIN_MAX_LINE_BYTES)
                return FALSE;
            g_string_assign(line, "");
            g_string_append_len(line, pending->str, (gssize)len);
            g_string_erase(pending, 0, (gssize)len + 1);
            if (line->len > 0 && line->str[line->len - 1] == '\r')
                g_string_truncate(line, line->len - 1);
            return TRUE;
        }

        if (pending->len > ADMIN_MAX_LINE_BYTES)
            return FALSE;

        n = g_input_stream_read(in, buf, sizeof(buf), NULL, NULL);
        if (n <= 0)
            return FALSE;
        g_string_append_len(pending, buf, n);
    }
}

/*
 * One connection, on a GThreadedSocketService worker thread.
 *
 * This ran on the engine's main loop and read with a blocking
 * g_data_input_stream_read_line() until EOF: one client that connected
 * and said nothing -- or a JSON-RPC client keeping its connection open
 * between requests -- froze every pod (VENTURE #897). The blocking read
 * is on a thread of its own now, bounded in size and in idle time, and
 * each request is run on the engine's own context, which is the only
 * thread engine state may be touched from.
 */
static gboolean
on_run(GThreadedSocketService *service,
       GSocketConnection      *connection,
       GObject                *source_object,
       gpointer                user_data)
{
    PodAdminServer   *self = POD_ADMIN_SERVER(user_data);
    GInputStream     *in;
    GOutputStream    *out;
    GMainContext     *context;
    g_autoptr(GString) pending = g_string_new(NULL);
    g_autoptr(GString) line = g_string_new(NULL);

    (void)service;
    (void)source_object;

    g_socket_set_timeout(g_socket_connection_get_socket(connection),
                         ADMIN_IDLE_TIMEOUT_S);

    in  = g_io_stream_get_input_stream(G_IO_STREAM(connection));
    out = g_io_stream_get_output_stream(G_IO_STREAM(connection));
    context = self->context;

    while (admin_read_line(in, pending, line))
    {
        AdminCall *call;
        gchar     *response;

        if (line->len == 0)
            continue;

        call = g_new0(AdminCall, 1);
        call->server = g_object_ref(self);
        call->line   = g_strdup(line->str);

        response = pod_context_call_sync(context, admin_call_run, call,
                                         admin_call_free, g_free,
                                         ADMIN_DISPATCH_TIMEOUT_MS);
        if (response == NULL)
            response = jsonrpc_error(NULL, -32000,
                                     "The engine did not answer in time");

        if (!g_output_stream_write_all(out, response, strlen(response),
                                       NULL, NULL, NULL))
        {
            g_free(response);
            break;
        }
        g_free(response);
    }

    return TRUE;
}

static void
admin_server_closure_unref(gpointer  data,
                           GClosure *closure)
{
    (void)closure;
    g_object_unref(data);
}

/* ------------------------------------------------------------------ */
/* Internal: where the socket lives, and who owns it                   */
/* ------------------------------------------------------------------ */

/*
 * pod_admin_server_default_socket_path:
 *
 * The admin socket's default: `podomation/admin.sock` under the user's
 * runtime directory (`$XDG_RUNTIME_DIR`), which only that user can
 * enter. It was `/tmp/podomation-admin.sock`, shared by every user and
 * every engine on the machine.
 *
 * Returns: (transfer full): the path
 */
gchar *
pod_admin_server_default_socket_path(void)
{
    return g_build_filename(g_get_user_runtime_dir(), "podomation",
                            "admin.sock", NULL);
}

/*
 * Takes `<path>.lock` with flock(). start() used to g_unlink() whatever
 * was at the socket path before binding -- including a running engine's
 * live socket, which that engine then lost. A socket is removed only by
 * the engine holding its lock; a second engine on the same path is
 * refused instead.
 */
static gint
admin_take_lock(const gchar  *sock_path,
                GError      **error)
{
    g_autofree gchar *lock_path = g_strconcat(sock_path, ".lock", NULL);
    gint              fd;

    fd = open(lock_path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0)
    {
        gint saved = errno;

        g_set_error(error, POD_ERROR, POD_ERROR_ADMIN_SOCKET,
                    "Cannot open admin lock %s: %s", lock_path,
                    g_strerror(saved));
        return -1;
    }

    if (flock(fd, LOCK_EX | LOCK_NB) != 0)
    {
        gint saved = errno;

        close(fd);
        if (saved == EWOULDBLOCK)
            g_set_error(error, POD_ERROR, POD_ERROR_ADMIN_SOCKET,
                        "Another engine is serving the admin socket %s",
                        sock_path);
        else
            g_set_error(error, POD_ERROR, POD_ERROR_ADMIN_SOCKET,
                        "Cannot lock %s: %s", lock_path,
                        g_strerror(saved));
        return -1;
    }

    return fd;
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
    g_clear_pointer(&self->context, g_main_context_unref);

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
    self->lock_fd        = -1;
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
    g_autofree gchar *default_path = NULL;
    g_autofree gchar *dir = NULL;
    g_autoptr(GSocketAddress) address = NULL;
    GMainContext *context;
    gboolean      ok;

    g_return_val_if_fail(POD_IS_ADMIN_SERVER(self), FALSE);

    if (self->running)
        return TRUE;

    config = pod_engine_get_config(self->engine);
    sock_path = pod_config_get_admin_socket_path(config);
    if (sock_path == NULL || sock_path[0] == '\0')
    {
        default_path = pod_admin_server_default_socket_path();
        sock_path = default_path;
    }

    /* The directory is created private; an existing one is left as is. */
    dir = g_path_get_dirname(sock_path);
    if (g_mkdir_with_parents(dir, 0700) != 0)
    {
        gint saved = errno;

        g_set_error(error, POD_ERROR, POD_ERROR_ADMIN_SOCKET,
                    "Cannot create %s: %s", dir, g_strerror(saved));
        return FALSE;
    }

    self->lock_fd = admin_take_lock(sock_path, error);
    if (self->lock_fd < 0)
        return FALSE;

    /* Ours now: whatever is at the path was left by a dead engine. */
    g_unlink(sock_path);

    address = g_unix_socket_address_new(sock_path);

    self->socket_service = g_threaded_socket_service_new(ADMIN_MAX_THREADS);

    /* Accept on the engine's context, not on whatever is thread-default. */
    context = pod_engine_get_main_context(self->engine);
    g_clear_pointer(&self->context, g_main_context_unref);
    self->context = g_main_context_ref(context);
    g_main_context_push_thread_default(context);
    ok = g_socket_listener_add_address(
            G_SOCKET_LISTENER(self->socket_service),
            address,
            G_SOCKET_TYPE_STREAM,
            G_SOCKET_PROTOCOL_DEFAULT,
            NULL,   /* source_object */
            NULL,   /* effective_address */
            error);
    if (ok)
    {
        /*
         * The handler holds a reference: a connection thread can still
         * be reading after stop(), and the service it runs under lives
         * until that thread returns.
         */
        g_signal_connect_data(self->socket_service, "run",
                              G_CALLBACK(on_run), g_object_ref(self),
                              admin_server_closure_unref, 0);
        g_socket_service_start(self->socket_service);
    }
    g_main_context_pop_thread_default(context);

    if (!ok)
    {
        g_clear_object(&self->socket_service);
        close(self->lock_fd);
        self->lock_fd = -1;
        return FALSE;
    }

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

    /* Remove the socket while still holding the lock, then let it go. */
    if (self->socket_path != NULL) {
        g_unlink(self->socket_path);
        g_clear_pointer(&self->socket_path, g_free);
    }

    if (self->lock_fd >= 0) {
        close(self->lock_fd);
        self->lock_fd = -1;
    }

    self->running = FALSE;
}
