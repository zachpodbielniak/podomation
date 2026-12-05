/*
 * pod-public-ip-module.c - Public IP monitor event source module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <core/pod-http.h>

#include <libsoup/soup.h>
#include <string.h>

#include "pod-public-ip-module.h"

/**
 * SECTION:pod-public-ip-module
 * @title: PodPublicIpModule
 * @short_description: Public IP change detection event source
 *
 * #PodPublicIpModule periodically queries an external service for the
 * machine's public IP address using libsoup-3.0. It compares the
 * result against a configured expected IP and emits "OnSame" if they
 * match or "OnDifferent" if the IP has changed.
 */

#define DEFAULT_CHECK_URL       "https://api.ipify.org"
#define DEFAULT_INTERVAL_SECS   300

struct _PodPublicIpModule
{
    PodModule parent_instance;

    gchar       *expected_ip;
    gchar       *check_url;
    guint        interval_seconds;
    GSource *source;
    SoupSession *session;
};

static void pod_public_ip_module_event_source_init(PodEventSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodPublicIpModule, pod_public_ip_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_public_ip_module_event_source_init))

enum
{
    PROP_0,
    PROP_EXPECTED_IP,
    N_PROPERTIES
};

static GParamSpec *pip_properties[N_PROPERTIES] = { NULL };

static const gchar *supported_events[] = { "on_same", "on_different", NULL };

/* --- HTTP request completion callback --- */

static void
pod_public_ip_module_response_cb(GObject      *source_object,
                                 GAsyncResult *res,
                                 gpointer      user_data)
{
    PodPublicIpModule *self = POD_PUBLIC_IP_MODULE(user_data);
    SoupSession *session = SOUP_SESSION(source_object);
    GBytes *body;
    GError *error = NULL;
    const gchar *body_data;
    gsize body_len;
    gchar *current_ip;
    const gchar *event_name;
    GVariantBuilder builder;
    GVariant *event_data;

    body = pod_http_send_and_read_finish(session, res, &error);
    if (body == NULL)
    {
        g_warning("PublicIpModule: request failed: %s",
                  error != NULL ? error->message : "unknown error");
        g_clear_error(&error);
        return;
    }

    body_data = g_bytes_get_data(body, &body_len);
    current_ip = g_strndup(body_data, body_len);
    g_strstrip(current_ip);

    /* Compare against expected */
    if (g_strcmp0(current_ip, self->expected_ip) == 0)
        event_name = "on_same";
    else
        event_name = "on_different";

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "current_ip",
        pod_variant_new_string_lossy(current_ip));
    g_variant_builder_add(&builder, "{sv}", "expected_ip",
        pod_variant_new_string_lossy(self->expected_ip != NULL
                             ? self->expected_ip : ""));
    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

    g_signal_emit_by_name(self, "event-fired", event_name, event_data);

    g_variant_unref(event_data);
    g_free(current_ip);
    g_bytes_unref(body);
}

/* --- Periodic check callback --- */

static gboolean
pod_public_ip_module_check(gpointer user_data)
{
    PodPublicIpModule *self = POD_PUBLIC_IP_MODULE(user_data);
    SoupMessage *msg;

    if (self->session == NULL)
        self->session = soup_session_new();

    msg = pod_http_message_new("GET",
                           self->check_url != NULL ? self->check_url
                                                   : DEFAULT_CHECK_URL, POD_HTTP_NO_CREDENTIALS);
    if (msg == NULL)
    {
        g_warning("PublicIpModule: invalid check URL: %s",
                  self->check_url != NULL ? self->check_url : "(null)");
        return G_SOURCE_CONTINUE;
    }

    soup_session_send_and_read_async(self->session, msg,
                                     G_PRIORITY_DEFAULT,
                                     NULL,
                                     pod_public_ip_module_response_cb,
                                     self);
    g_object_unref(msg);

    return G_SOURCE_CONTINUE;
}

/* --- PodEventSource interface --- */

static gboolean
pod_public_ip_module_start(PodEventSource  *source,
                           GMainContext    *context,
                           GError         **error)
{
    PodPublicIpModule *self = POD_PUBLIC_IP_MODULE(source);

    (void)error;

    if (self->source != NULL)
        return TRUE;

    if (self->session == NULL)
        self->session = soup_session_new();

    /* Do an immediate check */
    pod_public_ip_module_check(self);

    /* Then schedule periodic checks */
    /*
     * The GSource is held, not its id. g_source_attach() returns an id
     * scoped to the context it attached to, and g_source_remove()
     * searches the default one -- so under an embedded engine the stop
     * path found nothing, the timer kept firing into a stopped module,
     * and whatever held the same small integer in the default context
     * was destroyed instead.
     */
    self->source = pod_timeout_source_attach_seconds(
        context, self->interval_seconds > 0
                                           ? self->interval_seconds
                                           : DEFAULT_INTERVAL_SECS,
        pod_public_ip_module_check, self);

    return TRUE;
}

static void
pod_public_ip_module_stop(PodEventSource *source)
{
    PodPublicIpModule *self = POD_PUBLIC_IP_MODULE(source);

    pod_source_clear(&self->source);
}

static PodEventKind
pod_public_ip_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_PUBLIC_IP_CHANGE;
}

static const gchar *const *
pod_public_ip_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static void
pod_public_ip_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_public_ip_module_start;
    iface->stop                 = pod_public_ip_module_stop;
    iface->get_event_kind       = pod_public_ip_module_get_event_kind;
    iface->get_supported_events = pod_public_ip_module_get_supported_events;
}

/* --- PodModule overrides --- */

static const gchar *
pod_public_ip_module_get_name(PodModule *module)
{
    (void)module;
    return "public_ip";
}

static const gchar *
pod_public_ip_module_get_description(PodModule *module)
{
    (void)module;
    return "Public IP change detection event source";
}

static const gchar *
pod_public_ip_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  public_ip:\n"
        "    enabled: true\n"
        "    check_url: \"https://api.ipify.org\"\n"
        "    interval_seconds: 300\n";
}

static const gchar *
pod_public_ip_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  public_ip:\n"
        "    enabled: true\n"
        "    check_url: \"https://api.ipify.org\"    # URL that returns plain-text IP\n"
        "    interval_seconds: 300                   # Seconds between checks\n"
        "\n"
        "  DSL:\n"
        "    public_ip->config(expected_ip: \"203.0.113.42\");\n"
        "    public_ip->config_from_file(\"/etc/podomation/public_ip.yaml\");\n"
        "\n"
        "  Uses libsoup to query an external service for the machine's public IP.\n"
        "  Performs an immediate check on start, then periodic checks.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_same            Public IP matches the expected IP\n"
        "    Data: current_ip (string), expected_ip (string)\n"
        "\n"
        "  on_different       Public IP differs from the expected IP\n"
        "    Data: current_ip (string), expected_ip (string)\n"
        "\n"
        "EXAMPLES\n"
        "  # Alert when public IP changes and log the result\n"
        "  pod ip_watch = public_ip_event->new();\n"
        "  res mail := ip_watch->on_different => email->send(\"admin@example.com\", \"alerts@example.com\", \"IP changed\", \"Your public IP has changed.\");\n"
        "  ip_watch->on_different => log->write_warning(\"IP change email sent={mail->success}\");\n"
        "\n"
        "  # Log when IP is stable\n"
        "  ip_watch->on_same => log->write_debug(\"public IP unchanged\");\n"
        "\n"
        "NOTES\n"
        "  - Constructor arg sets the expected IP address to compare against.\n"
        "  - The check_url must return a plain-text IP (no JSON).\n"
        "  - Default check_url is https://api.ipify.org.\n"
        "  - Default interval is 300 seconds (5 minutes).\n"
        "  - on_same fires on every check where the IPs match, not just\n"
        "    on transitions.\n";
}

static gboolean
pod_public_ip_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_public_ip_module_deactivate(PodModule *module)
{
    pod_public_ip_module_stop(POD_EVENT_SOURCE(module));
}

static void
pod_public_ip_module_configure_impl(PodModule *module,
                                    gpointer   config)
{
    PodPublicIpModule  *self;
    PodConfig          *cfg;
    PodPublicIpConfig  *pc;

    if (config == NULL)
        return;

    self = POD_PUBLIC_IP_MODULE(module);
    cfg  = POD_CONFIG(config);
    pc   = &cfg->modules.public_ip;

    if (pc->check_url != NULL)
    {
        g_free(self->check_url);
        self->check_url = g_strdup(pc->check_url);
    }

    if (pc->interval_seconds > 0)
        self->interval_seconds = pc->interval_seconds;
}

/* --- GObject overrides --- */

static void
pod_public_ip_module_get_property(GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
    PodPublicIpModule *self = POD_PUBLIC_IP_MODULE(object);

    switch (prop_id)
    {
    case PROP_EXPECTED_IP:
        g_value_set_string(value, self->expected_ip);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_public_ip_module_set_property(GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
    PodPublicIpModule *self = POD_PUBLIC_IP_MODULE(object);

    switch (prop_id)
    {
    case PROP_EXPECTED_IP:
        g_free(self->expected_ip);
        self->expected_ip = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_public_ip_module_dispose(GObject *object)
{
    PodPublicIpModule *self = POD_PUBLIC_IP_MODULE(object);

    pod_source_clear(&self->source);

    g_clear_object(&self->session);

    G_OBJECT_CLASS(pod_public_ip_module_parent_class)->dispose(object);
}

static void
pod_public_ip_module_finalize(GObject *object)
{
    PodPublicIpModule *self = POD_PUBLIC_IP_MODULE(object);

    g_free(self->expected_ip);
    g_free(self->check_url);

    G_OBJECT_CLASS(pod_public_ip_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_public_ip_module_class_init(PodPublicIpModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_public_ip_module_get_property;
    object_class->set_property = pod_public_ip_module_set_property;
    object_class->dispose      = pod_public_ip_module_dispose;
    object_class->finalize     = pod_public_ip_module_finalize;

    module_class->get_name           = pod_public_ip_module_get_name;
    module_class->get_description    = pod_public_ip_module_get_description;
    module_class->get_config_example = pod_public_ip_module_get_config_example;
    module_class->get_help           = pod_public_ip_module_get_help;
    module_class->activate           = pod_public_ip_module_activate;
    module_class->deactivate      = pod_public_ip_module_deactivate;
    module_class->configure       = pod_public_ip_module_configure_impl;

    /**
     * PodPublicIpModule:expected-ip:
     *
     * The expected public IP address to compare against.
     */
    pip_properties[PROP_EXPECTED_IP] =
        g_param_spec_string("expected-ip",
                            "Expected IP",
                            "Expected public IP address",
                            NULL,
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      pip_properties);
}

static void
pod_public_ip_module_init(PodPublicIpModule *self)
{
    self->expected_ip      = NULL;
    self->check_url        = g_strdup(DEFAULT_CHECK_URL);
    self->interval_seconds = DEFAULT_INTERVAL_SECS;
    self->source        = NULL;
    self->session          = NULL;
}

/* --- Public API --- */

PodPublicIpModule *
pod_public_ip_module_new(const gchar *expected_ip)
{
    return g_object_new(POD_TYPE_PUBLIC_IP_MODULE,
                        "expected-ip", expected_ip,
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
    return POD_TYPE_PUBLIC_IP_MODULE;
}
