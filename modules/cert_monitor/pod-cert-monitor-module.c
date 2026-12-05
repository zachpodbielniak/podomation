/*
 * pod-cert-monitor-module.c - TLS certificate expiry monitoring event source
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>

#include <gio/gio.h>
#include <string.h>

#include "pod-cert-monitor-module.h"

/**
 * SECTION:pod-cert-monitor-module
 * @title: PodCertMonitorModule
 * @short_description: TLS certificate expiry monitoring event source
 *
 * #PodCertMonitorModule periodically connects to a remote host via TLS,
 * inspects the peer certificate, and emits events based on whether the
 * certificate is expiring soon, still valid, or unreachable.
 */

#define DEFAULT_WARNING_DAYS          30
#define DEFAULT_CHECK_INTERVAL_SECS   86400

struct _PodCertMonitorModule
{
    PodModule parent_instance;

    gchar  *hostname;
    guint   port;
    guint   warning_days;
    guint   check_interval_seconds;
    GSource *source;
    GMainContext *context;   /* saved for rescheduling after first check */
};

static void pod_cert_monitor_module_event_source_init(PodEventSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodCertMonitorModule, pod_cert_monitor_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_cert_monitor_module_event_source_init))

enum
{
    PROP_0,
    PROP_HOSTNAME,
    PROP_PORT,
    N_PROPERTIES
};

static GParamSpec *cm_properties[N_PROPERTIES] = { NULL };

static const gchar *supported_events[] = { "on_expiring", "on_valid", "on_error", NULL };

/* --- Certificate check logic --- */

static gboolean
pod_cert_monitor_module_check(gpointer user_data)
{
    PodCertMonitorModule *self = POD_CERT_MONITOR_MODULE(user_data);
    GSocketClient        *socket_client = NULL;
    GSocketConnection    *conn = NULL;
    GIOStream            *tls_conn = NULL;
    GTlsCertificate      *cert = NULL;
    GError               *error = NULL;
    GVariantBuilder       builder;
    GVariant             *event_data;
    const gchar          *event_name;

    socket_client = g_socket_client_new();
    g_socket_client_set_tls(socket_client, TRUE);
    /* Disable validation — we want to see certs even if expired */
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    g_socket_client_set_tls_validation_flags(socket_client, 0);
    G_GNUC_END_IGNORE_DEPRECATIONS

    conn = g_socket_client_connect_to_host(socket_client,
                                            self->hostname,
                                            (guint16)self->port,
                                            NULL,
                                            &error);
    if (conn == NULL)
    {
        /* Fire on_error */
        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "hostname",
            pod_variant_new_string_lossy(self->hostname != NULL ? self->hostname : ""));
        g_variant_builder_add(&builder, "{sv}", "port",
            g_variant_new_uint32(self->port));
        g_variant_builder_add(&builder, "{sv}", "error",
            pod_variant_new_string_lossy(error != NULL ? error->message : "connection failed"));
        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

        g_signal_emit_by_name(self, "event-fired", "on_error", event_data);

        g_variant_unref(event_data);
        g_clear_error(&error);
        g_clear_object(&socket_client);
        return G_SOURCE_CONTINUE;
    }

    /* Get the TLS connection and certificate.
     * When GSocketClient has TLS enabled, the returned connection is a
     * GTcpWrapperConnection whose base_io_stream is the GTlsClientConnection. */
    if (G_IS_TCP_WRAPPER_CONNECTION(conn))
        tls_conn = g_tcp_wrapper_connection_get_base_io_stream(
                       G_TCP_WRAPPER_CONNECTION(conn));

    if (tls_conn != NULL && G_IS_TLS_CONNECTION(tls_conn))
        cert = g_tls_connection_get_peer_certificate(G_TLS_CONNECTION(tls_conn));

    if (cert == NULL)
    {
        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "hostname",
            pod_variant_new_string_lossy(self->hostname != NULL ? self->hostname : ""));
        g_variant_builder_add(&builder, "{sv}", "port",
            g_variant_new_uint32(self->port));
        g_variant_builder_add(&builder, "{sv}", "error",
            g_variant_new_string("could not retrieve peer certificate"));
        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

        g_signal_emit_by_name(self, "event-fired", "on_error", event_data);

        g_variant_unref(event_data);
        g_clear_object(&conn);
        g_clear_object(&socket_client);
        return G_SOURCE_CONTINUE;
    }

    /* Extract certificate details */
    {
        GDateTime   *not_after;
        GDateTime   *now;
        GTimeSpan    diff;
        gint32       days_remaining;
        gchar       *expiry_str = NULL;
        gchar       *issuer_str = NULL;
        gchar       *subject_str = NULL;

        not_after = g_tls_certificate_get_not_valid_after(cert);
        now = g_date_time_new_now_utc();

        if (not_after != NULL && now != NULL)
        {
            diff = g_date_time_difference(not_after, now);
            days_remaining = (gint32)(diff / G_TIME_SPAN_DAY);
        }
        else
        {
            days_remaining = -1;
        }

        if (not_after != NULL)
            expiry_str = g_date_time_format_iso8601(not_after);

        issuer_str = g_tls_certificate_get_issuer_name(cert);
        subject_str = g_tls_certificate_get_subject_name(cert);

        if (days_remaining >= 0 && (guint)days_remaining <= self->warning_days)
            event_name = "on_expiring";
        else
            event_name = "on_valid";

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "hostname",
            pod_variant_new_string_lossy(self->hostname != NULL ? self->hostname : ""));
        g_variant_builder_add(&builder, "{sv}", "port",
            g_variant_new_uint32(self->port));
        g_variant_builder_add(&builder, "{sv}", "days_remaining",
            g_variant_new_int32(days_remaining));
        g_variant_builder_add(&builder, "{sv}", "expiry_date",
            pod_variant_new_string_lossy(expiry_str != NULL ? expiry_str : ""));
        g_variant_builder_add(&builder, "{sv}", "issuer",
            pod_variant_new_string_lossy(issuer_str != NULL ? issuer_str : ""));
        g_variant_builder_add(&builder, "{sv}", "subject",
            pod_variant_new_string_lossy(subject_str != NULL ? subject_str : ""));
        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

        g_signal_emit_by_name(self, "event-fired", event_name, event_data);

        g_variant_unref(event_data);
        g_free(expiry_str);
        g_free(issuer_str);
        g_free(subject_str);
        g_clear_pointer(&not_after, g_date_time_unref);
        g_clear_pointer(&now, g_date_time_unref);
    }

    /* GIOStream::dispose() closes the stream automatically on unref;
     * calling g_io_stream_close() before g_object_unref() would trigger
     * a double-close through GLib's TLS backend and corrupt ref counts. */
    g_clear_object(&conn);
    g_clear_object(&socket_client);

    return G_SOURCE_CONTINUE;
}

/* --- PodEventSource interface --- */

/*
 * pod_cert_monitor_module_first_check:
 *
 * Fires once (after a 1-second delay) to perform the initial certificate
 * check, then reschedules itself as a periodic timer at the configured
 * interval.  Returns %G_SOURCE_REMOVE so the one-shot source is destroyed.
 */
static gboolean
pod_cert_monitor_module_first_check(gpointer user_data)
{
    PodCertMonitorModule *self = POD_CERT_MONITOR_MODULE(user_data);

    /* Run the first check */
    pod_cert_monitor_module_check(self);

    /*
     * Drop our hold on the one-shot before taking the periodic one.
     * Returning G_SOURCE_REMOVE below destroys it either way; this
     * releases the reference pod_timeout_source_attach_seconds() left
     * with us, and it is safe from inside the source's own callback
     * because the context holds its own reference for the dispatch.
     */
    pod_source_clear(&self->source);

    /*
     * The GSource is held, not its id. g_source_attach() returns an id
     * scoped to the context it attached to, and g_source_remove()
     * searches the default one -- so under an embedded engine the stop
     * path found nothing and the check kept running against a stopped
     * module.
     */
    self->source = pod_timeout_source_attach_seconds(
        self->context,
        self->check_interval_seconds > 0 ? self->check_interval_seconds
                                         : DEFAULT_CHECK_INTERVAL_SECS,
        pod_cert_monitor_module_check, self);

    return G_SOURCE_REMOVE;
}

static gboolean
pod_cert_monitor_module_start(PodEventSource  *source,
                               GMainContext    *context,
                               GError         **error)
{
    PodCertMonitorModule *self = POD_CERT_MONITOR_MODULE(source);

    (void)error;

    if (self->source != NULL)
        return TRUE;

    self->context = context;

    /* Schedule the first check after 1 second so it runs inside the main
     * loop rather than blocking startup. */
    self->source = pod_timeout_source_attach_seconds(
        context, 1, pod_cert_monitor_module_first_check, self);

    return TRUE;
}

static void
pod_cert_monitor_module_stop(PodEventSource *source)
{
    PodCertMonitorModule *self = POD_CERT_MONITOR_MODULE(source);

    pod_source_clear(&self->source);
}

static PodEventKind
pod_cert_monitor_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CERT_EXPIRY;
}

static const gchar *const *
pod_cert_monitor_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static void
pod_cert_monitor_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_cert_monitor_module_start;
    iface->stop                 = pod_cert_monitor_module_stop;
    iface->get_event_kind       = pod_cert_monitor_module_get_event_kind;
    iface->get_supported_events = pod_cert_monitor_module_get_supported_events;
}

/* --- PodModule overrides --- */

static const gchar *
pod_cert_monitor_module_get_name(PodModule *module)
{
    (void)module;
    return "cert_monitor";
}

static const gchar *
pod_cert_monitor_module_get_description(PodModule *module)
{
    (void)module;
    return "TLS certificate expiry monitoring event source";
}

static const gchar *
pod_cert_monitor_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  cert_monitor:\n"
        "    enabled: true\n"
        "    warning_days: 30\n"
        "    check_interval_seconds: 86400\n";
}

static const gchar *
pod_cert_monitor_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  cert_monitor:\n"
        "    enabled: true\n"
        "    warning_days: 30            # Fire on_expiring when <= this many days remain\n"
        "    check_interval_seconds: 86400   # Seconds between checks (default: 1 day)\n"
        "\n"
        "  DSL:\n"
        "    cert_monitor->config(hostname: \"example.com\", port: 443);\n"
        "    cert_monitor->config_from_file(\"/etc/podomation/cert_monitor.yaml\");\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new(hostname[, port])   Monitor TLS certificate on a remote host\n"
        "    hostname (string): Hostname or IP address to monitor\n"
        "    port (integer, optional): TLS port to connect on. Default: 443\n"
        "\n"
        "EVENTS (source)\n"
        "  on_expiring        Certificate expires within warning_days\n"
        "    Data: hostname (string), port (uint32), days_remaining (int32),\n"
        "          expiry_date (string), issuer (string), subject (string)\n"
        "\n"
        "  on_valid            Certificate is valid and not expiring soon\n"
        "    Data: hostname (string), port (uint32), days_remaining (int32),\n"
        "          expiry_date (string), issuer (string), subject (string)\n"
        "\n"
        "  on_error            Could not connect or retrieve certificate\n"
        "    Data: hostname (string), port (uint32), error (string)\n"
        "\n"
        "EXAMPLES\n"
        "  # Monitor production web server certificate\n"
        "  pod web_cert = cert_monitor->new(\"example.com\", 443);\n"
        "  web_cert->on_expiring => log->write_warn(\"CERT EXPIRING: {event->hostname} expires in {event->days_remaining} days\");\n"
        "  web_cert->on_expiring => webhook->post(\"https://hooks.example.com/cert-alerts\");\n"
        "  web_cert->on_valid => log->write_info(\"cert ok: {event->hostname} - {event->days_remaining} days remaining\");\n"
        "  web_cert->on_error => log->write_error(\"cert check failed: {event->hostname}:{event->port} - {event->error}\");\n"
        "\n"
        "  # Monitor mail server certificate (SMTPS on port 465)\n"
        "  pod mail_cert = cert_monitor->new(\"mail.example.com\", 465);\n"
        "  mail_cert->on_expiring => webhook->post(\"https://hooks.example.com/cert-alerts\");\n"
        "  mail_cert->on_error => log->write_error(\"mail cert unreachable: {event->error}\");\n"
        "\n"
        "NOTES\n"
        "  - Constructor args: hostname (string), port (uint, default 443).\n"
        "  - TLS validation is disabled so expired/self-signed certs can\n"
        "    still be inspected.\n"
        "  - First check runs after a 1-second delay (not blocking startup),\n"
        "    then repeats at check_interval_seconds.\n"
        "  - days_remaining is -1 if the expiry date could not be determined.\n";
}

static gboolean
pod_cert_monitor_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_cert_monitor_module_deactivate(PodModule *module)
{
    pod_cert_monitor_module_stop(POD_EVENT_SOURCE(module));
}

static void
pod_cert_monitor_module_configure_impl(PodModule *module,
                                       gpointer   config)
{
    PodCertMonitorModule *self;
    PodConfig            *cfg;
    PodCertMonitorConfig *cc;

    if (config == NULL)
        return;

    self = POD_CERT_MONITOR_MODULE(module);
    cfg  = POD_CONFIG(config);
    cc   = &cfg->modules.cert_monitor;

    if (cc->warning_days > 0)
        self->warning_days = cc->warning_days;

    if (cc->check_interval_seconds > 0)
        self->check_interval_seconds = cc->check_interval_seconds;
}

static PodModule *
pod_cert_monitor_module_create_instance(PodModule   *self,
                                        const gchar *constructor_name,
                                        GPtrArray   *constructor_args)
{
    const gchar *hostname = "localhost";
    guint        port     = 443;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
    {
        hostname = g_ptr_array_index(constructor_args, 0);

        if (constructor_args->len > 1)
        {
            const gchar *arg = g_ptr_array_index(constructor_args, 1);
            guint64 val = g_ascii_strtoull(arg, NULL, 10);

            if (val > 0 && val <= 65535)
                port = (guint)val;
        }
    }

    return POD_MODULE(pod_cert_monitor_module_new(hostname, port));
}

/* --- Constructor parameter introspection --- */

static const PodConstructorParamInfo cert_monitor_constructor_params[] = {
    {
        "hostname",
        "string",
        "Hostname or IP address to monitor.",
        TRUE  /* required */
    },
    {
        "port",
        "integer",
        "TLS port to connect on. Default: 443.",
        FALSE  /* optional */
    }
};

static const PodConstructorParamInfo *
pod_cert_monitor_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(cert_monitor_constructor_params);
    return cert_monitor_constructor_params;
}

/* --- GObject overrides --- */

static void
pod_cert_monitor_module_get_property(GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
    PodCertMonitorModule *self = POD_CERT_MONITOR_MODULE(object);

    switch (prop_id)
    {
    case PROP_HOSTNAME:
        g_value_set_string(value, self->hostname);
        break;
    case PROP_PORT:
        g_value_set_uint(value, self->port);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_cert_monitor_module_set_property(GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
    PodCertMonitorModule *self = POD_CERT_MONITOR_MODULE(object);

    switch (prop_id)
    {
    case PROP_HOSTNAME:
        g_free(self->hostname);
        self->hostname = g_value_dup_string(value);
        break;
    case PROP_PORT:
        self->port = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_cert_monitor_module_dispose(GObject *object)
{
    PodCertMonitorModule *self = POD_CERT_MONITOR_MODULE(object);

    pod_source_clear(&self->source);

    G_OBJECT_CLASS(pod_cert_monitor_module_parent_class)->dispose(object);
}

static void
pod_cert_monitor_module_finalize(GObject *object)
{
    PodCertMonitorModule *self = POD_CERT_MONITOR_MODULE(object);

    g_free(self->hostname);

    G_OBJECT_CLASS(pod_cert_monitor_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_cert_monitor_module_class_init(PodCertMonitorModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_cert_monitor_module_get_property;
    object_class->set_property = pod_cert_monitor_module_set_property;
    object_class->dispose      = pod_cert_monitor_module_dispose;
    object_class->finalize     = pod_cert_monitor_module_finalize;

    module_class->get_name           = pod_cert_monitor_module_get_name;
    module_class->get_description    = pod_cert_monitor_module_get_description;
    module_class->get_config_example = pod_cert_monitor_module_get_config_example;
    module_class->get_help           = pod_cert_monitor_module_get_help;
    module_class->activate           = pod_cert_monitor_module_activate;
    module_class->deactivate      = pod_cert_monitor_module_deactivate;
    module_class->configure       = pod_cert_monitor_module_configure_impl;
    module_class->create_instance        = pod_cert_monitor_module_create_instance;
    module_class->get_constructor_params = pod_cert_monitor_module_get_constructor_params;

    /**
     * PodCertMonitorModule:hostname:
     *
     * The hostname to monitor for certificate expiry.
     */
    cm_properties[PROP_HOSTNAME] =
        g_param_spec_string("hostname",
                            "Hostname",
                            "Hostname to monitor",
                            NULL,
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);

    /**
     * PodCertMonitorModule:port:
     *
     * The TLS port to connect to.
     */
    cm_properties[PROP_PORT] =
        g_param_spec_uint("port",
                          "Port",
                          "TLS port to connect to",
                          1, 65535, 443,
                          G_PARAM_READWRITE |
                          G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      cm_properties);
}

static void
pod_cert_monitor_module_init(PodCertMonitorModule *self)
{
    self->hostname               = NULL;
    self->port                   = 443;
    self->warning_days           = DEFAULT_WARNING_DAYS;
    self->check_interval_seconds = DEFAULT_CHECK_INTERVAL_SECS;
    self->source                 = NULL;
}

/* --- Public API --- */

PodCertMonitorModule *
pod_cert_monitor_module_new(const gchar *hostname, guint port)
{
    return g_object_new(POD_TYPE_CERT_MONITOR_MODULE,
                        "hostname", hostname,
                        "port", port,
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
    return POD_TYPE_CERT_MONITOR_MODULE;
}
