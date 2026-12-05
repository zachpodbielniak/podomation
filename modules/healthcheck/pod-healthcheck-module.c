/*
 * pod-healthcheck-module.c - Smart health check with state machine event source
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Periodically polls a URL and emits state-transition events based on
 * a HEALTHY -> DEGRADED -> UNHEALTHY state machine. Transitions back
 * to HEALTHY via RECOVERED after consecutive successes.
 */

#include <podomation.h>
#include <core/pod-http.h>

#include <libsoup/soup.h>
#include <string.h>

#include "pod-healthcheck-module.h"

/* ------------------------------------------------------------------ */
/* Health states                                                      */
/* ------------------------------------------------------------------ */

typedef enum
{
    HEALTH_STATE_HEALTHY,
    HEALTH_STATE_DEGRADED,
    HEALTH_STATE_UNHEALTHY
} HealthState;

static const gchar *
health_state_to_string(HealthState state)
{
    switch (state)
    {
    case HEALTH_STATE_HEALTHY:
        return "healthy";
    case HEALTH_STATE_DEGRADED:
        return "degraded";
    case HEALTH_STATE_UNHEALTHY:
        return "unhealthy";
    default:
        return "unknown";
    }
}

/* ------------------------------------------------------------------ */
/* PodHealthcheckModule instance                                      */
/* ------------------------------------------------------------------ */

struct _PodHealthcheckModule
{
    PodModule parent_instance;

    gchar        *url;
    guint         interval_seconds;
    guint         timeout_seconds;
    guint         consecutive_failures_threshold;

    HealthState   current_state;
    guint         consecutive_failures;
    guint         consecutive_successes;

    GSource *source;
    SoupSession  *session;
};

static void pod_healthcheck_module_event_source_init(PodEventSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodHealthcheckModule, pod_healthcheck_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_healthcheck_module_event_source_init))

enum
{
    PROP_0,
    PROP_URL,
    PROP_INTERVAL_SECONDS,
    N_PROPERTIES
};

static GParamSpec *hc_properties[N_PROPERTIES] = { NULL };

static const gchar *supported_events[] = {
    "on_healthy", "on_degraded", "on_unhealthy", "on_recovered", NULL
};

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

static GVariant *
build_health_event_data(PodHealthcheckModule *self,
                         guint                 status_code,
                         guint                 response_time_ms,
                         const gchar          *error_msg)
{
    GVariantBuilder builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "url",
                          pod_variant_new_string_lossy(self->url != NULL ? self->url : ""));
    g_variant_builder_add(&builder, "{sv}", "status_code",
                          g_variant_new_uint32(status_code));
    g_variant_builder_add(&builder, "{sv}", "state",
                          pod_variant_new_string_lossy(
                              health_state_to_string(self->current_state)));
    g_variant_builder_add(&builder, "{sv}", "consecutive_failures",
                          g_variant_new_uint32(self->consecutive_failures));
    g_variant_builder_add(&builder, "{sv}", "consecutive_successes",
                          g_variant_new_uint32(self->consecutive_successes));
    g_variant_builder_add(&builder, "{sv}", "response_time_ms",
                          g_variant_new_uint32(response_time_ms));

    if (error_msg != NULL)
    {
        g_variant_builder_add(&builder, "{sv}", "error",
                              pod_variant_new_string_lossy(error_msg));
    }

    return g_variant_builder_end(&builder);
}

static void
check_success(PodHealthcheckModule *self,
               guint                 status_code,
               guint                 response_time_ms)
{
    GVariant *event_data;

    self->consecutive_failures = 0;
    self->consecutive_successes++;

    if (self->current_state == HEALTH_STATE_UNHEALTHY ||
        self->current_state == HEALTH_STATE_DEGRADED)
    {
        if (self->consecutive_successes >= 2)
        {
            self->current_state = HEALTH_STATE_HEALTHY;
            event_data = g_variant_ref_sink(
                build_health_event_data(self, status_code,
                                        response_time_ms, NULL));
            g_signal_emit_by_name(self, "event-fired", "on_recovered",
                                  event_data);
            g_variant_unref(event_data);
            return;
        }
    }

    if (self->current_state == HEALTH_STATE_HEALTHY)
    {
        event_data = g_variant_ref_sink(
            build_health_event_data(self, status_code,
                                    response_time_ms, NULL));
        g_signal_emit_by_name(self, "event-fired", "on_healthy", event_data);
        g_variant_unref(event_data);
    }
}

static void
check_failure(PodHealthcheckModule *self,
               guint                 status_code,
               guint                 response_time_ms,
               const gchar          *error_msg)
{
    GVariant *event_data;

    self->consecutive_successes = 0;
    self->consecutive_failures++;

    if (self->consecutive_failures == 1 &&
        self->current_state == HEALTH_STATE_HEALTHY)
    {
        self->current_state = HEALTH_STATE_DEGRADED;
        event_data = g_variant_ref_sink(
            build_health_event_data(self, status_code,
                                    response_time_ms, error_msg));
        g_signal_emit_by_name(self, "event-fired", "on_degraded", event_data);
        g_variant_unref(event_data);
    }
    else if (self->consecutive_failures >= self->consecutive_failures_threshold)
    {
        if (self->current_state != HEALTH_STATE_UNHEALTHY)
        {
            self->current_state = HEALTH_STATE_UNHEALTHY;
            event_data = g_variant_ref_sink(
                build_health_event_data(self, status_code,
                                        response_time_ms, error_msg));
            g_signal_emit_by_name(self, "event-fired", "on_unhealthy",
                                  event_data);
            g_variant_unref(event_data);
        }
    }
}

static gboolean
pod_healthcheck_module_tick(gpointer user_data)
{
    PodHealthcheckModule *self = POD_HEALTHCHECK_MODULE(user_data);
    SoupMessage          *msg;
    GBytes               *body;
    GError               *error = NULL;
    gint64                start_time;
    gint64                end_time;
    guint                 response_time_ms;
    guint                 status_code;

    if (self->url == NULL || self->url[0] == '\0')
        return G_SOURCE_CONTINUE;

    msg = pod_http_message_new("GET", self->url, POD_HTTP_NO_CREDENTIALS);
    if (msg == NULL)
    {
        check_failure(self, 0, 0, "invalid URL");
        return G_SOURCE_CONTINUE;
    }

    start_time = g_get_monotonic_time();

    body = pod_http_send_and_read(self->session, msg, NULL, &error);

    end_time = g_get_monotonic_time();
    response_time_ms = (guint)((end_time - start_time) / 1000);

    if (body == NULL || error != NULL)
    {
        status_code = (body != NULL) ? soup_message_get_status(msg) : 0;
        check_failure(self, status_code, response_time_ms,
                       error != NULL ? error->message : "connection failed");
        g_clear_error(&error);
    }
    else
    {
        status_code = soup_message_get_status(msg);

        if (status_code >= 200 && status_code < 300)
            check_success(self, status_code, response_time_ms);
        else
            check_failure(self, status_code, response_time_ms, NULL);
    }

    if (body != NULL)
        g_bytes_unref(body);
    g_object_unref(msg);

    return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_healthcheck_module_start(PodEventSource  *source,
                              GMainContext    *context,
                              GError         **error)
{
    PodHealthcheckModule *self = POD_HEALTHCHECK_MODULE(source);

    (void)error;

    if (self->source != NULL)
        return TRUE;

    if (self->session == NULL)
        self->session = soup_session_new();

    /*
     * The GSource is held, not its id. g_source_attach() returns an id
     * scoped to the context it attached to, and g_source_remove()
     * searches the default one -- so under an embedded engine the stop
     * path found nothing, the timer kept firing into a stopped module,
     * and whatever held the same small integer in the default context
     * was destroyed instead.
     */
    self->source = pod_timeout_source_attach_seconds(
        context, self->interval_seconds,
        pod_healthcheck_module_tick, self);

    return TRUE;
}

static void
pod_healthcheck_module_stop(PodEventSource *source)
{
    PodHealthcheckModule *self = POD_HEALTHCHECK_MODULE(source);

    pod_source_clear(&self->source);

    g_clear_object(&self->session);
}

static PodEventKind
pod_healthcheck_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_HEALTH_STATE;
}

static const gchar *const *
pod_healthcheck_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static void
pod_healthcheck_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_healthcheck_module_start;
    iface->stop                 = pod_healthcheck_module_stop;
    iface->get_event_kind       = pod_healthcheck_module_get_event_kind;
    iface->get_supported_events = pod_healthcheck_module_get_supported_events;
}

/* ------------------------------------------------------------------ */
/* PodModule overrides                                                */
/* ------------------------------------------------------------------ */

static const gchar *
pod_healthcheck_module_get_name(PodModule *module)
{
    (void)module;
    return "healthcheck";
}

static const gchar *
pod_healthcheck_module_get_description(PodModule *module)
{
    (void)module;
    return "Smart health check with state machine event source";
}

static const gchar *
pod_healthcheck_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  healthcheck:\n"
        "    enabled: true\n"
        "    default_interval_seconds: 30\n"
        "    default_timeout_seconds: 10\n"
        "    consecutive_failures: 3\n";
}

static const gchar *
pod_healthcheck_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  healthcheck:\n"
        "    enabled: true\n"
        "    default_interval_seconds: 30    # Seconds between checks\n"
        "    default_timeout_seconds: 10     # HTTP request timeout\n"
        "    consecutive_failures: 3         # Failures before UNHEALTHY state\n"
        "\n"
        "  DSL:\n"
        "    healthcheck->config(url: \"https://api.example.com/health\", interval_seconds: 30);\n"
        "    healthcheck->config_from_file(\"/etc/podomation/healthcheck.yaml\");\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([url[, interval_seconds]])   Create a health-check poller\n"
        "    url (string, optional): URL to poll for health status\n"
        "    interval_seconds (integer, optional): Polling interval in seconds. Default: 30\n"
        "\n"
        "EVENTS (source)\n"
        "  on_healthy         HTTP 2xx received while in HEALTHY state\n"
        "    Data: url (string), status_code (uint32), state (string),\n"
        "          consecutive_failures (uint32), consecutive_successes (uint32),\n"
        "          response_time_ms (uint32)\n"
        "\n"
        "  on_degraded        First failure from HEALTHY state\n"
        "    Data: (same as on_healthy) + error (string, optional)\n"
        "\n"
        "  on_unhealthy       consecutive_failures >= threshold\n"
        "    Data: (same as on_healthy) + error (string, optional)\n"
        "\n"
        "  on_recovered       Returned to HEALTHY after >= 2 consecutive successes\n"
        "    Data: (same as on_healthy)\n"
        "\n"
        "  State machine: HEALTHY -> DEGRADED (1 failure) -> UNHEALTHY (N failures)\n"
        "                 UNHEALTHY/DEGRADED -> RECOVERED -> HEALTHY (2 successes)\n"
        "\n"
        "EXAMPLES\n"
        "  # Check the main API every 30 seconds\n"
        "  pod api_health = healthcheck->new(\"https://api.example.com/health\", 30);\n"
        "  api_health->on_degraded => log->write_warn(\"API degraded: {url} status={status_code}\");\n"
        "  api_health->on_unhealthy => log->write_error(\"API DOWN: {url} - {consecutive_failures} failures\");\n"
        "  api_health->on_unhealthy => webhook->post(\"https://hooks.example.com/pagerduty\");\n"
        "  api_health->on_recovered => log->write_info(\"API recovered: {url}\");\n"
        "\n"
        "  # Check the database proxy every 60 seconds\n"
        "  pod db_health = healthcheck->new(\"http://localhost:6432/health\", 60);\n"
        "  db_health->on_unhealthy => log->write_error(\"DB proxy down: {url} rt={response_time_ms}ms\");\n"
        "  db_health->on_recovered => log->write_info(\"DB proxy recovered: {url}\");\n"
        "\n"
        "NOTES\n"
        "  - Constructor args: url (string), interval_seconds (uint, default 30).\n"
        "  - Uses libsoup synchronous HTTP GET (runs on main loop timer).\n"
        "  - HTTP 2xx = success, anything else = failure.\n"
        "  - on_healthy fires on EVERY successful check while healthy,\n"
        "    not just on state transitions.\n";
}

static gboolean
pod_healthcheck_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_healthcheck_module_deactivate(PodModule *module)
{
    pod_healthcheck_module_stop(POD_EVENT_SOURCE(module));
}

static void
pod_healthcheck_module_configure_impl(PodModule *module,
                                       gpointer   config)
{
    PodHealthcheckModule *self;
    PodConfig            *cfg;
    PodHealthcheckConfig *hc;

    if (config == NULL)
        return;

    self = POD_HEALTHCHECK_MODULE(module);
    cfg  = POD_CONFIG(config);
    hc   = &cfg->modules.healthcheck;

    if (hc->default_interval_seconds > 0)
        self->interval_seconds = hc->default_interval_seconds;

    if (hc->default_timeout_seconds > 0)
        self->timeout_seconds = hc->default_timeout_seconds;

    if (hc->consecutive_failures > 0)
        self->consecutive_failures_threshold = hc->consecutive_failures;
}

static PodModule *
pod_healthcheck_module_create_instance(PodModule   *self,
                                        const gchar *constructor_name,
                                        GPtrArray   *constructor_args)
{
    const gchar *url = NULL;
    guint        interval_seconds = 30;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL)
    {
        if (constructor_args->len > 0)
            url = g_ptr_array_index(constructor_args, 0);

        if (constructor_args->len > 1)
        {
            const gchar *arg = g_ptr_array_index(constructor_args, 1);
            guint64 val = g_ascii_strtoull(arg, NULL, 10);
            if (val > 0 && val <= G_MAXUINT)
                interval_seconds = (guint)val;
        }
    }

    return POD_MODULE(pod_healthcheck_module_new(url, interval_seconds));
}

/* ------------------------------------------------------------------ */
/* Constructor parameter introspection                                */
/* ------------------------------------------------------------------ */

static const PodConstructorParamInfo healthcheck_constructor_params[] = {
    {
        "url",
        "string",
        "URL to poll for health status.",
        FALSE  /* optional */
    },
    {
        "interval_seconds",
        "integer",
        "Polling interval in seconds. Default: 30.",
        FALSE  /* optional */
    }
};

static const PodConstructorParamInfo *
pod_healthcheck_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(healthcheck_constructor_params);
    return healthcheck_constructor_params;
}

/* ------------------------------------------------------------------ */
/* GObject overrides                                                  */
/* ------------------------------------------------------------------ */

static void
pod_healthcheck_module_get_property(GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
    PodHealthcheckModule *self = POD_HEALTHCHECK_MODULE(object);

    switch (prop_id)
    {
    case PROP_URL:
        g_value_set_string(value, self->url);
        break;
    case PROP_INTERVAL_SECONDS:
        g_value_set_uint(value, self->interval_seconds);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_healthcheck_module_set_property(GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
    PodHealthcheckModule *self = POD_HEALTHCHECK_MODULE(object);

    switch (prop_id)
    {
    case PROP_URL:
        g_free(self->url);
        self->url = g_value_dup_string(value);
        break;
    case PROP_INTERVAL_SECONDS:
        self->interval_seconds = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_healthcheck_module_dispose(GObject *object)
{
    PodHealthcheckModule *self = POD_HEALTHCHECK_MODULE(object);

    pod_source_clear(&self->source);

    g_clear_object(&self->session);

    G_OBJECT_CLASS(pod_healthcheck_module_parent_class)->dispose(object);
}

static void
pod_healthcheck_module_finalize(GObject *object)
{
    PodHealthcheckModule *self = POD_HEALTHCHECK_MODULE(object);

    g_free(self->url);

    G_OBJECT_CLASS(pod_healthcheck_module_parent_class)->finalize(object);
}

/* ------------------------------------------------------------------ */
/* Class and instance init                                            */
/* ------------------------------------------------------------------ */

static void
pod_healthcheck_module_class_init(PodHealthcheckModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_healthcheck_module_get_property;
    object_class->set_property = pod_healthcheck_module_set_property;
    object_class->dispose      = pod_healthcheck_module_dispose;
    object_class->finalize     = pod_healthcheck_module_finalize;

    module_class->get_name           = pod_healthcheck_module_get_name;
    module_class->get_description    = pod_healthcheck_module_get_description;
    module_class->get_config_example = pod_healthcheck_module_get_config_example;
    module_class->get_help           = pod_healthcheck_module_get_help;
    module_class->activate           = pod_healthcheck_module_activate;
    module_class->deactivate      = pod_healthcheck_module_deactivate;
    module_class->configure       = pod_healthcheck_module_configure_impl;
    module_class->create_instance        = pod_healthcheck_module_create_instance;
    module_class->get_constructor_params = pod_healthcheck_module_get_constructor_params;

    /**
     * PodHealthcheckModule:url:
     *
     * The URL to health-check via HTTP GET.
     */
    hc_properties[PROP_URL] =
        g_param_spec_string("url",
                            "URL",
                            "URL to health-check",
                            NULL,
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);

    /**
     * PodHealthcheckModule:interval-seconds:
     *
     * The interval in seconds between health checks.
     */
    hc_properties[PROP_INTERVAL_SECONDS] =
        g_param_spec_uint("interval-seconds",
                          "Interval",
                          "Health check interval in seconds",
                          1, G_MAXUINT, 30,
                          G_PARAM_READWRITE |
                          G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      hc_properties);
}

static void
pod_healthcheck_module_init(PodHealthcheckModule *self)
{
    self->url                             = NULL;
    self->interval_seconds                = 30;
    self->timeout_seconds                 = 10;
    self->consecutive_failures_threshold  = 3;
    self->current_state                   = HEALTH_STATE_HEALTHY;
    self->consecutive_failures            = 0;
    self->consecutive_successes           = 0;
    self->source                       = NULL;
    self->session                         = NULL;
}

/* ------------------------------------------------------------------ */
/* Public API                                                         */
/* ------------------------------------------------------------------ */

PodHealthcheckModule *
pod_healthcheck_module_new(const gchar *url,
                            guint        interval_seconds)
{
    return g_object_new(POD_TYPE_HEALTHCHECK_MODULE,
                        "url", url,
                        "interval-seconds", interval_seconds,
                        NULL);
}

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_HEALTHCHECK_MODULE;
}
