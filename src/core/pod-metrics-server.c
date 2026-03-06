/*
 * pod-metrics-server.c - Prometheus metrics HTTP endpoint
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <string.h>

#include <glib.h>
#include <gio/gio.h>

#include "pod-metrics-server.h"
#include "pod-engine-stats.h"
#include "config/pod-config.h"
#include "pod-error.h"

/**
 * SECTION:pod-metrics-server
 * @title: PodMetricsServer
 * @short_description: Prometheus exposition format metrics endpoint
 *
 * #PodMetricsServer provides a minimal HTTP server that responds
 * to `GET /metrics` with engine statistics formatted as Prometheus
 * text exposition.  It uses #GSocketService from GIO — no external
 * HTTP library dependency is needed.
 *
 * Non-metrics requests receive a 404 response.
 */

struct _PodMetricsServer
{
    GObject               parent_instance;

    PodConfig            *config;        /* weak ref, owned by engine */
    const PodEngineStats *stats;         /* weak ref, owned by engine */
    GSocketService       *socket_service;
    gboolean              running;
};

G_DEFINE_FINAL_TYPE(PodMetricsServer, pod_metrics_server, G_TYPE_OBJECT)

/* ------------------------------------------------------------------ */
/* Internal: format stats as Prometheus text exposition                */
/* ------------------------------------------------------------------ */

/**
 * pod_metrics_format_prometheus:
 * @stats: the engine stats snapshot
 *
 * Formats all PodEngineStats fields as Prometheus text exposition.
 * Each counter gets a # HELP and # TYPE line followed by the value.
 *
 * Returns: (transfer full): a newly allocated string.  Free with
 *   g_free().
 */
static gchar *
pod_metrics_format_prometheus(const PodEngineStats *stats)
{
    GString *buf;
    gint64 uptime_us;

    buf = g_string_sized_new(2048);

    /* uptime in seconds (float) */
    uptime_us = g_get_monotonic_time() - stats->start_time_us;

    g_string_append(buf,
        "# HELP podomation_uptime_seconds "
        "Engine uptime in seconds.\n"
        "# TYPE podomation_uptime_seconds gauge\n");
    g_string_append_printf(buf,
        "podomation_uptime_seconds %.3f\n",
        (gdouble)uptime_us / 1000000.0);

    g_string_append(buf,
        "# HELP podomation_events_dispatched_total "
        "Total events dispatched.\n"
        "# TYPE podomation_events_dispatched_total counter\n");
    g_string_append_printf(buf,
        "podomation_events_dispatched_total %" G_GUINT64_FORMAT "\n",
        stats->events_dispatched);

    g_string_append(buf,
        "# HELP podomation_handlers_called_total "
        "Total handlers invoked.\n"
        "# TYPE podomation_handlers_called_total counter\n");
    g_string_append_printf(buf,
        "podomation_handlers_called_total %" G_GUINT64_FORMAT "\n",
        stats->handlers_called);

    g_string_append(buf,
        "# HELP podomation_handlers_succeeded_total "
        "Handlers that completed successfully.\n"
        "# TYPE podomation_handlers_succeeded_total counter\n");
    g_string_append_printf(buf,
        "podomation_handlers_succeeded_total %" G_GUINT64_FORMAT "\n",
        stats->handlers_succeeded);

    g_string_append(buf,
        "# HELP podomation_handlers_failed_total "
        "Handlers that failed.\n"
        "# TYPE podomation_handlers_failed_total counter\n");
    g_string_append_printf(buf,
        "podomation_handlers_failed_total %" G_GUINT64_FORMAT "\n",
        stats->handlers_failed);

    g_string_append(buf,
        "# HELP podomation_handler_timeouts_total "
        "Handlers that timed out.\n"
        "# TYPE podomation_handler_timeouts_total counter\n");
    g_string_append_printf(buf,
        "podomation_handler_timeouts_total %" G_GUINT64_FORMAT "\n",
        stats->handler_timeouts);

    g_string_append(buf,
        "# HELP podomation_conditionals_evaluated_total "
        "DSL conditionals evaluated.\n"
        "# TYPE podomation_conditionals_evaluated_total counter\n");
    g_string_append_printf(buf,
        "podomation_conditionals_evaluated_total %" G_GUINT64_FORMAT "\n",
        stats->conditionals_evaluated);

    g_string_append(buf,
        "# HELP podomation_interpolations_performed_total "
        "Interpolation operations performed.\n"
        "# TYPE podomation_interpolations_performed_total counter\n");
    g_string_append_printf(buf,
        "podomation_interpolations_performed_total %" G_GUINT64_FORMAT "\n",
        stats->interpolations_performed);

    g_string_append(buf,
        "# HELP podomation_interpolation_errors_total "
        "Interpolation errors.\n"
        "# TYPE podomation_interpolation_errors_total counter\n");
    g_string_append_printf(buf,
        "podomation_interpolation_errors_total %" G_GUINT64_FORMAT "\n",
        stats->interpolation_errors);

    g_string_append(buf,
        "# HELP podomation_retries_attempted_total "
        "Retry attempts.\n"
        "# TYPE podomation_retries_attempted_total counter\n");
    g_string_append_printf(buf,
        "podomation_retries_attempted_total %" G_GUINT64_FORMAT "\n",
        stats->retries_attempted);

    g_string_append(buf,
        "# HELP podomation_retry_blocks_exhausted_total "
        "Retry blocks that exhausted all attempts.\n"
        "# TYPE podomation_retry_blocks_exhausted_total counter\n");
    g_string_append_printf(buf,
        "podomation_retry_blocks_exhausted_total %" G_GUINT64_FORMAT "\n",
        stats->retry_blocks_exhausted);

    g_string_append(buf,
        "# HELP podomation_parallel_blocks_executed_total "
        "Parallel blocks executed.\n"
        "# TYPE podomation_parallel_blocks_executed_total counter\n");
    g_string_append_printf(buf,
        "podomation_parallel_blocks_executed_total %" G_GUINT64_FORMAT "\n",
        stats->parallel_blocks_executed);

    g_string_append(buf,
        "# HELP podomation_circuit_breaker_rejections_total "
        "Circuit breaker rejections.\n"
        "# TYPE podomation_circuit_breaker_rejections_total counter\n");
    g_string_append_printf(buf,
        "podomation_circuit_breaker_rejections_total %" G_GUINT64_FORMAT "\n",
        stats->circuit_breaker_rejections);

    g_string_append(buf,
        "# HELP podomation_guards_evaluated_total "
        "Guard conditions evaluated.\n"
        "# TYPE podomation_guards_evaluated_total counter\n");
    g_string_append_printf(buf,
        "podomation_guards_evaluated_total %" G_GUINT64_FORMAT "\n",
        stats->guards_evaluated);

    g_string_append(buf,
        "# HELP podomation_guards_filtered_total "
        "Events filtered by guards.\n"
        "# TYPE podomation_guards_filtered_total counter\n");
    g_string_append_printf(buf,
        "podomation_guards_filtered_total %" G_GUINT64_FORMAT "\n",
        stats->guards_filtered);

    g_string_append(buf,
        "# HELP podomation_includes_resolved_total "
        "Include directives resolved.\n"
        "# TYPE podomation_includes_resolved_total counter\n");
    g_string_append_printf(buf,
        "podomation_includes_resolved_total %" G_GUINT64_FORMAT "\n",
        stats->includes_resolved);

    g_string_append(buf,
        "# HELP podomation_config_reloads_total "
        "Configuration reloads.\n"
        "# TYPE podomation_config_reloads_total counter\n");
    g_string_append_printf(buf,
        "podomation_config_reloads_total %" G_GUINT64_FORMAT "\n",
        stats->config_reloads);

    g_string_append(buf,
        "# HELP podomation_handler_duration_total_microseconds "
        "Total handler execution time in microseconds.\n"
        "# TYPE podomation_handler_duration_total_microseconds counter\n");
    g_string_append_printf(buf,
        "podomation_handler_duration_total_microseconds "
        "%" G_GUINT64_FORMAT "\n",
        stats->handler_duration_total_us);

    g_string_append(buf,
        "# HELP podomation_pipe_chains_executed_total "
        "Pipe chains executed.\n"
        "# TYPE podomation_pipe_chains_executed_total counter\n");
    g_string_append_printf(buf,
        "podomation_pipe_chains_executed_total %" G_GUINT64_FORMAT "\n",
        stats->pipe_chains_executed);

    return g_string_free(buf, FALSE);
}

/* ------------------------------------------------------------------ */
/* Internal: HTTP request handling                                     */
/* ------------------------------------------------------------------ */

/**
 * send_response:
 *
 * Writes a complete HTTP/1.1 response to the output stream.
 */
static void
send_response(GOutputStream *out,
              guint          status_code,
              const gchar   *status_text,
              const gchar   *content_type,
              const gchar   *body)
{
    g_autofree gchar *response = NULL;
    gsize body_len;

    body_len = (body != NULL) ? strlen(body) : 0;

    response = g_strdup_printf(
        "HTTP/1.1 %u %s\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %" G_GSIZE_FORMAT "\r\n"
        "Connection: close\r\n"
        "\r\n"
        "%s",
        status_code, status_text,
        content_type,
        body_len,
        body != NULL ? body : "");

    g_output_stream_write_all(out, response, strlen(response),
                              NULL, NULL, NULL);
}

/**
 * handle_incoming:
 *
 * GSocketService "incoming" signal handler.  Reads the HTTP request
 * line, serves /metrics, and returns 404 for everything else.
 */
static gboolean
handle_incoming(GSocketService    *service,
                GSocketConnection *connection,
                GObject           *source_object,
                gpointer           user_data)
{
    PodMetricsServer *self = POD_METRICS_SERVER(user_data);
    GInputStream     *in;
    GOutputStream    *out;
    g_autoptr(GDataInputStream) data_in = NULL;
    g_autofree gchar *request_line = NULL;
    gsize             line_len;

    (void)service;
    (void)source_object;

    in  = g_io_stream_get_input_stream(G_IO_STREAM(connection));
    out = g_io_stream_get_output_stream(G_IO_STREAM(connection));

    data_in = g_data_input_stream_new(in);
    g_data_input_stream_set_newline_type(data_in,
                                         G_DATA_STREAM_NEWLINE_TYPE_CR_LF);

    /* Read the HTTP request line (e.g. "GET /metrics HTTP/1.1") */
    request_line = g_data_input_stream_read_line(data_in, &line_len,
                                                 NULL, NULL);
    if (request_line == NULL) {
        send_response(out, 400, "Bad Request",
                      "text/plain", "Bad Request\n");
        return TRUE;
    }

    /* Drain remaining headers — we don't need them */
    for (;;) {
        g_autofree gchar *header = NULL;
        gsize hdr_len;

        header = g_data_input_stream_read_line(data_in, &hdr_len,
                                               NULL, NULL);
        if (header == NULL || hdr_len == 0)
            break;
    }

    /* Only serve GET /metrics */
    if (g_str_has_prefix(request_line, "GET /metrics")) {
        g_autofree gchar *body = NULL;

        body = pod_metrics_format_prometheus(self->stats);
        send_response(out, 200, "OK",
                      "text/plain; version=0.0.4; charset=utf-8",
                      body);
    } else {
        send_response(out, 404, "Not Found",
                      "text/plain", "Not Found\n");
    }

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* GObject lifecycle                                                   */
/* ------------------------------------------------------------------ */

static void
pod_metrics_server_dispose(GObject *object)
{
    PodMetricsServer *self = POD_METRICS_SERVER(object);

    pod_metrics_server_stop(self);

    G_OBJECT_CLASS(pod_metrics_server_parent_class)->dispose(object);
}

static void
pod_metrics_server_class_init(PodMetricsServerClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS(klass);

    object_class->dispose = pod_metrics_server_dispose;
}

static void
pod_metrics_server_init(PodMetricsServer *self)
{
    self->config         = NULL;
    self->stats          = NULL;
    self->socket_service = NULL;
    self->running        = FALSE;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

PodMetricsServer *
pod_metrics_server_new(PodConfig            *config,
                       const PodEngineStats *stats)
{
    PodMetricsServer *self;

    g_return_val_if_fail(config != NULL, NULL);
    g_return_val_if_fail(stats != NULL, NULL);

    self = g_object_new(POD_TYPE_METRICS_SERVER, NULL);
    self->config = config;
    self->stats  = stats;

    return self;
}

gboolean
pod_metrics_server_start(PodMetricsServer  *self,
                         GError           **error)
{
    g_autoptr(GSocketAddress) address = NULL;
    g_autoptr(GInetAddress)   inet_addr = NULL;
    const gchar *bind_addr;
    guint16      port;

    g_return_val_if_fail(POD_IS_METRICS_SERVER(self), FALSE);

    if (self->running)
        return TRUE;

    bind_addr = pod_config_get_metrics_bind_address(self->config);
    port      = pod_config_get_metrics_port(self->config);

    inet_addr = g_inet_address_new_from_string(bind_addr);
    if (inet_addr == NULL) {
        g_set_error(error, POD_ERROR, POD_ERROR_CONFIG_INVALID,
                    "Invalid metrics bind address: %s", bind_addr);
        return FALSE;
    }

    address = g_inet_socket_address_new(inet_addr, port);

    self->socket_service = g_socket_service_new();

    if (!g_socket_listener_add_address(
            G_SOCKET_LISTENER(self->socket_service),
            address,
            G_SOCKET_TYPE_STREAM,
            G_SOCKET_PROTOCOL_TCP,
            NULL,   /* source_object */
            NULL,   /* effective_address */
            error))
    {
        g_clear_object(&self->socket_service);
        return FALSE;
    }

    g_signal_connect(self->socket_service, "incoming",
                     G_CALLBACK(handle_incoming), self);

    g_socket_service_start(self->socket_service);
    self->running = TRUE;

    g_info("Metrics server listening on %s:%u", bind_addr, port);

    return TRUE;
}

void
pod_metrics_server_stop(PodMetricsServer *self)
{
    g_return_if_fail(POD_IS_METRICS_SERVER(self));

    if (!self->running)
        return;

    if (self->socket_service != NULL) {
        g_socket_service_stop(self->socket_service);
        g_socket_listener_close(
            G_SOCKET_LISTENER(self->socket_service));
        g_clear_object(&self->socket_service);
    }

    self->running = FALSE;
}
