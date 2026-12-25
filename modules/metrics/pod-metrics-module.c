/*
 * pod-metrics-module.c - StatsD/Prometheus metrics emission handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Accumulates counter, gauge, and histogram metrics in memory and
 * flushes them to a StatsD or Prometheus endpoint on "push".
 */

#include <podomation.h>
#include <core/pod-http.h>

#include <libsoup/soup.h>
#include <string.h>

#include "pod-metrics-module.h"

/* ------------------------------------------------------------------ */
/* Metric types                                                       */
/* ------------------------------------------------------------------ */

typedef enum
{
    METRIC_TYPE_COUNTER,
    METRIC_TYPE_GAUGE,
    METRIC_TYPE_HISTOGRAM
} MetricType;

typedef struct
{
    gchar      *name;
    MetricType  type;
    gdouble     value;
    gchar      *tags;
} MetricEntry;

static MetricEntry *
metric_entry_new(const gchar *name,
                  MetricType   type,
                  gdouble      value)
{
    MetricEntry *entry = g_new0(MetricEntry, 1);
    entry->name  = g_strdup(name);
    entry->type  = type;
    entry->value = value;
    entry->tags  = NULL;
    return entry;
}

static void
metric_entry_free(gpointer data)
{
    MetricEntry *entry = data;
    if (entry == NULL)
        return;
    g_free(entry->name);
    g_free(entry->tags);
    g_free(entry);
}

/* ------------------------------------------------------------------ */
/* PodMetricsModule instance                                          */
/* ------------------------------------------------------------------ */

struct _PodMetricsModule
{
    PodModule parent_instance;

    gchar      *endpoint;
    gchar      *protocol;    /* "statsd" or "prometheus" */
    guint       flush_interval_seconds;

    GHashTable *metrics;     /* name -> MetricEntry */
};

/* Forward declaration for interface init */
static void pod_metrics_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodMetricsModule, pod_metrics_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_metrics_module_event_handler_init))

/* Supported handler names */
static const gchar *const supported_handlers[] = {
    "counter", "gauge", "histogram", "push", NULL
};

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

static MetricEntry *
ensure_metric(PodMetricsModule *self,
              const gchar      *name,
              MetricType        type)
{
    MetricEntry *entry;

    entry = g_hash_table_lookup(self->metrics, name);
    if (entry == NULL)
    {
        entry = metric_entry_new(name, type, 0.0);
        g_hash_table_insert(self->metrics, g_strdup(name), entry);
    }
    return entry;
}

static gboolean
push_statsd(PodMetricsModule *self,
             guint            *metric_count)
{
    GSocket       *sock = NULL;
    GSocketAddress *addr = NULL;
    GError         *error = NULL;
    GString        *payload;
    GHashTableIter  iter;
    gpointer        key, value;
    gchar          *host = NULL;
    guint16         port = 8125;
    gchar         **parts;

    /* Parse endpoint as host:port */
    parts = g_strsplit(self->endpoint, ":", 2);
    if (parts[0] != NULL)
        host = g_strdup(parts[0]);
    if (parts[1] != NULL)
        port = (guint16)g_ascii_strtoull(parts[1], NULL, 10);
    g_strfreev(parts);

    if (host == NULL)
        host = g_strdup("127.0.0.1");

    payload = g_string_new(NULL);
    *metric_count = 0;

    g_hash_table_iter_init(&iter, self->metrics);
    while (g_hash_table_iter_next(&iter, &key, &value))
    {
        MetricEntry      *entry = value;
        g_autofree gchar *number = NULL;
        const gchar *suffix;

        switch (entry->type)
        {
        case METRIC_TYPE_COUNTER:
            suffix = "c";
            break;
        case METRIC_TYPE_GAUGE:
            suffix = "g";
            break;
        case METRIC_TYPE_HISTOGRAM:
            suffix = "ms";
            break;
        default:
            suffix = "c";
            break;
        }

        number = pod_double_to_string(entry->value);
        g_string_append_printf(payload, "%s:%s|%s\n",
                               entry->name, number, suffix);
        (*metric_count)++;
    }

    if (payload->len == 0)
    {
        g_string_free(payload, TRUE);
        g_free(host);
        return TRUE;
    }

    /* Create UDP socket */
    sock = g_socket_new(G_SOCKET_FAMILY_IPV4,
                         G_SOCKET_TYPE_DATAGRAM,
                         G_SOCKET_PROTOCOL_UDP,
                         &error);
    if (sock == NULL)
    {
        g_warning("MetricsModule: failed to create UDP socket: %s",
                  error->message);
        g_error_free(error);
        g_string_free(payload, TRUE);
        g_free(host);
        return FALSE;
    }

    {
        GInetAddress *inet_addr = g_inet_address_new_from_string(host);
        if (inet_addr == NULL)
        {
            GResolver *resolver = g_resolver_get_default();
            GList *addrs = g_resolver_lookup_by_name(resolver, host, NULL, &error);
            if (addrs != NULL)
            {
                inet_addr = G_INET_ADDRESS(g_object_ref(addrs->data));
                g_resolver_free_addresses(addrs);
            }
            g_object_unref(resolver);
        }

        if (inet_addr == NULL)
        {
            g_warning("MetricsModule: cannot resolve host '%s'", host);
            g_clear_error(&error);
            g_object_unref(sock);
            g_string_free(payload, TRUE);
            g_free(host);
            return FALSE;
        }

        addr = G_SOCKET_ADDRESS(
            g_inet_socket_address_new(inet_addr, port));
        g_object_unref(inet_addr);
    }

    g_socket_send_to(sock, addr,
                      payload->str, payload->len,
                      NULL, &error);

    if (error != NULL)
    {
        g_warning("MetricsModule: UDP send failed: %s", error->message);
        g_error_free(error);
    }

    g_object_unref(addr);
    g_object_unref(sock);
    g_string_free(payload, TRUE);
    g_free(host);

    return TRUE;
}

static gboolean
push_prometheus(PodMetricsModule *self,
                 guint            *metric_count)
{
    SoupSession    *session;
    SoupMessage    *msg;
    GString        *payload;
    GHashTableIter  iter;
    gpointer        key, value;
    GBytes         *request_body;
    GBytes         *response;
    GError         *error = NULL;
    gboolean        success;

    payload = g_string_new(NULL);
    *metric_count = 0;

    g_hash_table_iter_init(&iter, self->metrics);
    while (g_hash_table_iter_next(&iter, &key, &value))
    {
        MetricEntry      *entry = value;
        g_autofree gchar *number = NULL;
        const gchar *type_str;

        switch (entry->type)
        {
        case METRIC_TYPE_COUNTER:
            type_str = "counter";
            break;
        case METRIC_TYPE_GAUGE:
            type_str = "gauge";
            break;
        case METRIC_TYPE_HISTOGRAM:
            type_str = "histogram";
            break;
        default:
            type_str = "untyped";
            break;
        }

        g_string_append_printf(payload, "# TYPE %s %s\n",
                               entry->name, type_str);
        number = pod_double_to_string(entry->value);
        g_string_append_printf(payload, "%s %s\n",
                               entry->name, number);
        (*metric_count)++;
    }

    if (payload->len == 0)
    {
        g_string_free(payload, TRUE);
        return TRUE;
    }

    session = soup_session_new();
    msg = pod_http_message_new("POST", self->endpoint, POD_HTTP_NO_CREDENTIALS);

    if (msg == NULL)
    {
        g_warning("MetricsModule: invalid endpoint URL '%s'", self->endpoint);
        g_object_unref(session);
        g_string_free(payload, TRUE);
        return FALSE;
    }

    request_body = g_bytes_new_take(g_string_free(payload, FALSE),
                                     0 /* recalculated below */);
    /* g_bytes_new_take took ownership of the string data, but we need
     * to get the actual length */
    g_bytes_unref(request_body);

    /* Rebuild properly */
    payload = g_string_new(NULL);
    *metric_count = 0;

    g_hash_table_iter_init(&iter, self->metrics);
    while (g_hash_table_iter_next(&iter, &key, &value))
    {
        MetricEntry      *entry = value;
        g_autofree gchar *number = NULL;
        const gchar *type_str;

        switch (entry->type)
        {
        case METRIC_TYPE_COUNTER:
            type_str = "counter";
            break;
        case METRIC_TYPE_GAUGE:
            type_str = "gauge";
            break;
        case METRIC_TYPE_HISTOGRAM:
            type_str = "histogram";
            break;
        default:
            type_str = "untyped";
            break;
        }

        g_string_append_printf(payload, "# TYPE %s %s\n",
                               entry->name, type_str);
        number = pod_double_to_string(entry->value);
        g_string_append_printf(payload, "%s %s\n",
                               entry->name, number);
        (*metric_count)++;
    }

    {
        gsize   len = payload->len;
        gchar  *data = g_string_free(payload, FALSE);

        request_body = g_bytes_new_take(data, len);
    }

    soup_message_set_request_body_from_bytes(
        msg, "text/plain; version=0.0.4; charset=utf-8", request_body);
    g_bytes_unref(request_body);

    response = pod_http_send_and_read(session, msg, NULL, &error);

    success = (response != NULL &&
               soup_message_get_status(msg) >= 200 &&
               soup_message_get_status(msg) < 300);

    if (!success && error != NULL)
    {
        g_warning("MetricsModule: push failed: %s", error->message);
        g_error_free(error);
    }

    if (response != NULL)
        g_bytes_unref(response);
    g_object_unref(msg);
    g_object_unref(session);

    return success;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_metrics_module_handle_event(PodEventHandler  *handler,
                                 const gchar      *event_name,
                                 GVariant         *event_data,
                                 GVariant         *params,
                                 GVariant        **result)
{
    PodMetricsModule *self = POD_METRICS_MODULE(handler);

    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (g_strcmp0(event_name, "counter") == 0)
    {
        const gchar *metric_name = NULL;
        gdouble      increment   = 1.0;
        MetricEntry *entry;

        if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
        {
            gsize n = g_variant_n_children(params);
            if (n >= 1)
            {
                GVariant *v0 = g_variant_get_child_value(params, 0);
                if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
                    metric_name = g_variant_get_string(v0, NULL);
                g_variant_unref(v0);
            }
            if (n >= 2)
            {
                GVariant *v1 = g_variant_get_child_value(params, 1);
                if (g_variant_is_of_type(v1, G_VARIANT_TYPE_DOUBLE))
                    increment = g_variant_get_double(v1);
                g_variant_unref(v1);
            }
        }

        if (metric_name == NULL)
        {
            g_warning("MetricsModule: counter requires metric_name");
            if (result != NULL)
                *result = NULL;
            return FALSE;
        }

        entry = ensure_metric(self, metric_name, METRIC_TYPE_COUNTER);
        entry->value += increment;

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "metric",
                                  pod_variant_new_string_lossy(metric_name));
            g_variant_builder_add(&rb, "{sv}", "type",
                                  g_variant_new_string("counter"));
            g_variant_builder_add(&rb, "{sv}", "value",
                                  g_variant_new_double(entry->value));
            *result = g_variant_builder_end(&rb);
        }
        return TRUE;
    }
    else if (g_strcmp0(event_name, "gauge") == 0)
    {
        const gchar *metric_name = NULL;
        gdouble      value       = 0.0;
        MetricEntry *entry;

        if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
        {
            gsize n = g_variant_n_children(params);
            if (n >= 2)
            {
                GVariant *v0 = g_variant_get_child_value(params, 0);
                GVariant *v1 = g_variant_get_child_value(params, 1);

                if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
                    metric_name = g_variant_get_string(v0, NULL);
                if (g_variant_is_of_type(v1, G_VARIANT_TYPE_DOUBLE))
                    value = g_variant_get_double(v1);

                g_variant_unref(v0);
                g_variant_unref(v1);
            }
        }

        if (metric_name == NULL)
        {
            g_warning("MetricsModule: gauge requires (metric_name, value)");
            if (result != NULL)
                *result = NULL;
            return FALSE;
        }

        entry = ensure_metric(self, metric_name, METRIC_TYPE_GAUGE);
        entry->value = value;

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "metric",
                                  pod_variant_new_string_lossy(metric_name));
            g_variant_builder_add(&rb, "{sv}", "type",
                                  g_variant_new_string("gauge"));
            g_variant_builder_add(&rb, "{sv}", "value",
                                  g_variant_new_double(entry->value));
            *result = g_variant_builder_end(&rb);
        }
        return TRUE;
    }
    else if (g_strcmp0(event_name, "histogram") == 0)
    {
        const gchar *metric_name = NULL;
        gdouble      value       = 0.0;
        MetricEntry *entry;

        if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
        {
            gsize n = g_variant_n_children(params);
            if (n >= 2)
            {
                GVariant *v0 = g_variant_get_child_value(params, 0);
                GVariant *v1 = g_variant_get_child_value(params, 1);

                if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
                    metric_name = g_variant_get_string(v0, NULL);
                if (g_variant_is_of_type(v1, G_VARIANT_TYPE_DOUBLE))
                    value = g_variant_get_double(v1);

                g_variant_unref(v0);
                g_variant_unref(v1);
            }
        }

        if (metric_name == NULL)
        {
            g_warning("MetricsModule: histogram requires (metric_name, value)");
            if (result != NULL)
                *result = NULL;
            return FALSE;
        }

        entry = ensure_metric(self, metric_name, METRIC_TYPE_HISTOGRAM);
        entry->value = value;

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "metric",
                                  pod_variant_new_string_lossy(metric_name));
            g_variant_builder_add(&rb, "{sv}", "type",
                                  g_variant_new_string("histogram"));
            g_variant_builder_add(&rb, "{sv}", "value",
                                  g_variant_new_double(entry->value));
            *result = g_variant_builder_end(&rb);
        }
        return TRUE;
    }
    else if (g_strcmp0(event_name, "push") == 0)
    {
        guint    metric_count = 0;
        gboolean success;

        if (self->endpoint == NULL)
        {
            g_warning("MetricsModule: endpoint not configured");
            if (result != NULL)
            {
                GVariantBuilder rb;

                g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&rb, "{sv}", "pushed",
                                      g_variant_new_boolean(FALSE));
                g_variant_builder_add(&rb, "{sv}", "metric_count",
                                      g_variant_new_uint32(0));
                *result = g_variant_builder_end(&rb);
            }
            return FALSE;
        }

        if (g_strcmp0(self->protocol, "statsd") == 0)
            success = push_statsd(self, &metric_count);
        else
            success = push_prometheus(self, &metric_count);

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "pushed",
                                  g_variant_new_boolean(success));
            g_variant_builder_add(&rb, "{sv}", "metric_count",
                                  g_variant_new_uint32(metric_count));
            *result = g_variant_builder_end(&rb);
        }
        return success;
    }

    g_warning("MetricsModule: unsupported event '%s'", event_name);
    if (result != NULL)
        *result = NULL;
    return FALSE;
}

static const gchar *const *
pod_metrics_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_metrics_module_get_handler_params(PodEventHandler *self,
                                      const gchar     *handler_name,
                                      guint           *n_params)
{
	static const PodHandlerParamInfo counter_params[] = {
		{ "metric_name", "string", "Name of the counter metric", TRUE },
		{ "increment", "number", "Increment value (default 1.0)", FALSE }
	};
	static const PodHandlerParamInfo gauge_params[] = {
		{ "metric_name", "string", "Name of the gauge metric", TRUE },
		{ "value", "number", "Gauge value to set", TRUE }
	};
	static const PodHandlerParamInfo histogram_params[] = {
		{ "metric_name", "string", "Name of the histogram metric", TRUE },
		{ "value", "number", "Observation value to record", TRUE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "counter") == 0)
	{
		*n_params = G_N_ELEMENTS(counter_params);
		return counter_params;
	}
	else if (g_strcmp0(handler_name, "gauge") == 0)
	{
		*n_params = G_N_ELEMENTS(gauge_params);
		return gauge_params;
	}
	else if (g_strcmp0(handler_name, "histogram") == 0)
	{
		*n_params = G_N_ELEMENTS(histogram_params);
		return histogram_params;
	}

	*n_params = 0;
	return NULL;
}

static void
pod_metrics_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_metrics_module_handle_event;
    iface->get_supported_handlers = pod_metrics_module_get_supported_handlers;
    iface->get_handler_params     = pod_metrics_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_metrics_module_get_name(PodModule *module)
{
    (void)module;
    return "metrics";
}

static const gchar *
pod_metrics_module_get_description(PodModule *module)
{
    (void)module;
    return "StatsD/Prometheus metrics emission handler";
}

static const gchar *
pod_metrics_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  metrics:\n"
        "    enabled: false\n"
        "    endpoint: \"\"\n"
        "    protocol: \"statsd\"\n"
        "    flush_interval_seconds: 10\n";
}

static const gchar *
pod_metrics_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  metrics:\n"
        "    enabled: false\n"
        "    endpoint: \"\"              # StatsD host:port or Prometheus pushgateway URL\n"
        "    protocol: \"statsd\"        # \"statsd\" or \"prometheus\"\n"
        "    flush_interval_seconds: 10  # Auto-flush interval (used externally)\n"
        "\n"
        "HANDLERS\n"
        "  counter      Increment a counter metric\n"
        "    Params: metric_name (string, required), increment (double, optional, default 1.0)\n"
        "    Returns: {metric (string), type (string), value (double)}\n"
        "\n"
        "  gauge        Set a gauge metric to an absolute value\n"
        "    Params: metric_name (string, required), value (double, required)\n"
        "    Returns: {metric (string), type (string), value (double)}\n"
        "\n"
        "  histogram    Record a histogram observation\n"
        "    Params: metric_name (string, required), value (double, required)\n"
        "    Returns: {metric (string), type (string), value (double)}\n"
        "\n"
        "  push         Flush all accumulated metrics to the configured endpoint\n"
        "    Params: (none)\n"
        "    Returns: {pushed (bool), metric_count (uint32)}\n"
        "\n"
        "EXAMPLES\n"
        "  # Count file deployments\n"
        "  pod deploy_watch = inotify_event->new(\"/var/www/html\");\n"
        "  deploy_watch->on_create => metrics->counter(\"deploys_total\");\n"
        "\n"
        "  # Track API health check response times\n"
        "  pod api_health = healthcheck->new(\"https://api.example.com/health\", 30);\n"
        "  api_health->on_healthy => metrics->histogram(\"api_response_ms\", \"{response_time_ms}\");\n"
        "  api_health->on_healthy => metrics->gauge(\"api_status\", 1);\n"
        "  api_health->on_unhealthy => metrics->gauge(\"api_status\", 0);\n"
        "  api_health->on_unhealthy => metrics->counter(\"api_failures_total\");\n"
        "\n"
        "  # Push metrics to StatsD every minute\n"
        "  pod flush_timer = cron_event->new(\"*/1 * * * *\");\n"
        "  res push_result := flush_timer->on_tick => metrics->push();\n"
        "  flush_timer->on_tick => log->write_info(\"metrics pushed: {push_result->metric_count} metrics\");\n"
        "\n"
        "NOTES\n"
        "  - Metrics accumulate in memory until push is called.\n"
        "  - StatsD uses UDP; Prometheus uses HTTP POST to the pushgateway.\n"
        "  - Remaining metrics are auto-flushed on module deactivation.\n";
}

static gboolean
pod_metrics_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_metrics_module_deactivate(PodModule *module)
{
    PodMetricsModule *self = POD_METRICS_MODULE(module);
    guint count = 0;

    /* Flush metrics on deactivation */
    if (self->endpoint != NULL &&
        g_hash_table_size(self->metrics) > 0)
    {
        if (g_strcmp0(self->protocol, "statsd") == 0)
            push_statsd(self, &count);
        else
            push_prometheus(self, &count);
    }
}

static void
pod_metrics_module_configure_impl(PodModule *module,
                                   gpointer   config)
{
    PodMetricsModule *self;
    PodConfig        *cfg;
    PodMetricsConfig *mc;

    if (config == NULL)
        return;

    self = POD_METRICS_MODULE(module);
    cfg  = POD_CONFIG(config);
    mc   = &cfg->modules.metrics;

    if (mc->endpoint != NULL)
    {
        g_free(self->endpoint);
        self->endpoint = g_strdup(mc->endpoint);
    }

    if (mc->protocol != NULL)
    {
        g_free(self->protocol);
        self->protocol = g_strdup(mc->protocol);
    }

    if (mc->flush_interval_seconds > 0)
        self->flush_interval_seconds = mc->flush_interval_seconds;
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

static void
pod_metrics_module_finalize(GObject *object)
{
    PodMetricsModule *self = POD_METRICS_MODULE(object);

    g_free(self->endpoint);
    g_free(self->protocol);

    if (self->metrics != NULL)
        g_hash_table_unref(self->metrics);

    G_OBJECT_CLASS(pod_metrics_module_parent_class)->finalize(object);
}

static void
pod_metrics_module_class_init(PodMetricsModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->finalize = pod_metrics_module_finalize;

    module_class->get_name        = pod_metrics_module_get_name;
    module_class->get_description    = pod_metrics_module_get_description;
    module_class->get_config_example = pod_metrics_module_get_config_example;
    module_class->get_help           = pod_metrics_module_get_help;
    module_class->activate           = pod_metrics_module_activate;
    module_class->deactivate      = pod_metrics_module_deactivate;
    module_class->configure       = pod_metrics_module_configure_impl;
}

static void
pod_metrics_module_init(PodMetricsModule *self)
{
    self->endpoint               = NULL;
    self->protocol               = g_strdup("statsd");
    self->flush_interval_seconds = 60;
    self->metrics                = g_hash_table_new_full(g_str_hash,
                                                          g_str_equal,
                                                          g_free,
                                                          metric_entry_free);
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
    return POD_TYPE_METRICS_MODULE;
}
