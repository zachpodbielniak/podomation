/*
 * pod-dns-monitor-module.c - DNS record change detection event source
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>

#include <gio/gio.h>
#include <string.h>

#include "pod-dns-monitor-module.h"

/**
 * SECTION:pod-dns-monitor-module
 * @title: PodDnsMonitorModule
 * @short_description: DNS record change detection event source
 *
 * #PodDnsMonitorModule periodically resolves a hostname using GResolver
 * and compares the result against the previously observed value. It emits
 * "on_changed" when the records differ or "on_same" when they match.
 */

#define DEFAULT_CHECK_INTERVAL_SECS   300

struct _PodDnsMonitorModule
{
    PodModule parent_instance;

    gchar  *hostname;
    gchar  *record_type;
    gchar  *last_result;
    guint   check_interval_seconds;
    GSource *source;
};

static void pod_dns_monitor_module_event_source_init(PodEventSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodDnsMonitorModule, pod_dns_monitor_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_dns_monitor_module_event_source_init))

enum
{
    PROP_0,
    PROP_HOSTNAME,
    PROP_RECORD_TYPE,
    N_PROPERTIES
};

static GParamSpec *dm_properties[N_PROPERTIES] = { NULL };

static const gchar *supported_events[] = { "on_changed", "on_same", NULL };

/* --- Helper: sort and join address list --- */

static gint
compare_strings(gconstpointer a, gconstpointer b)
{
    return g_strcmp0(*(const gchar **)a, *(const gchar **)b);
}

static gchar *
build_sorted_result(GList *addresses)
{
    GPtrArray *arr;
    GList     *l;
    gchar     *result;

    arr = g_ptr_array_new();
    for (l = addresses; l != NULL; l = l->next)
    {
        GInetAddress *addr = G_INET_ADDRESS(l->data);
        g_ptr_array_add(arr, g_inet_address_to_string(addr));
    }

    g_ptr_array_sort(arr, compare_strings);

    if (arr->len == 0)
    {
        g_ptr_array_free(arr, TRUE);
        return g_strdup("");
    }

    /* Join with comma */
    {
        GString *s = g_string_new(NULL);
        guint i;

        for (i = 0; i < arr->len; i++)
        {
            if (i > 0)
                g_string_append_c(s, ',');
            g_string_append(s, g_ptr_array_index(arr, i));
        }

        /* Free the individual strings */
        for (i = 0; i < arr->len; i++)
            g_free(g_ptr_array_index(arr, i));
        g_ptr_array_free(arr, TRUE);

        result = g_string_free(s, FALSE);
    }

    return result;
}

static gchar *
build_sorted_records_result(GList *records, const gchar *record_type)
{
    GPtrArray *arr;
    GList     *l;
    gchar     *result;

    arr = g_ptr_array_new();

    for (l = records; l != NULL; l = l->next)
    {
        GVariant *record = l->data;
        gchar *str = g_variant_print(record, FALSE);
        g_ptr_array_add(arr, str);
    }

    g_ptr_array_sort(arr, compare_strings);

    if (arr->len == 0)
    {
        g_ptr_array_free(arr, TRUE);
        return g_strdup("");
    }

    {
        GString *s = g_string_new(NULL);
        guint i;

        for (i = 0; i < arr->len; i++)
        {
            if (i > 0)
                g_string_append_c(s, ',');
            g_string_append(s, g_ptr_array_index(arr, i));
        }

        for (i = 0; i < arr->len; i++)
            g_free(g_ptr_array_index(arr, i));
        g_ptr_array_free(arr, TRUE);

        result = g_string_free(s, FALSE);
    }

    return result;
}

/* --- DNS check logic --- */

static gboolean
pod_dns_monitor_module_check(gpointer user_data)
{
    PodDnsMonitorModule *self = POD_DNS_MONITOR_MODULE(user_data);
    GResolver           *resolver;
    GError              *error = NULL;
    gchar               *current_result = NULL;
    const gchar         *event_name;
    GVariantBuilder      builder;
    GVariant            *event_data;

    resolver = g_resolver_get_default();

    if (g_strcmp0(self->record_type, "A") == 0 ||
        g_strcmp0(self->record_type, "AAAA") == 0 ||
        self->record_type == NULL)
    {
        /* Use lookup_by_name for A/AAAA records */
        GList *addresses;

        addresses = g_resolver_lookup_by_name(resolver,
                                               self->hostname,
                                               NULL,
                                               &error);
        if (addresses == NULL)
        {
            current_result = g_strdup_printf("error: %s",
                error != NULL ? error->message : "unknown");
            g_clear_error(&error);
        }
        else
        {
            current_result = build_sorted_result(addresses);
            g_resolver_free_addresses(addresses);
        }
    }
    else
    {
        /* Use lookup_records for MX, SRV, TXT, NS, SOA */
        GList              *records;
        GResolverRecordType rtype;

        if (g_strcmp0(self->record_type, "MX") == 0)
            rtype = G_RESOLVER_RECORD_MX;
        else if (g_strcmp0(self->record_type, "SRV") == 0)
            rtype = G_RESOLVER_RECORD_SRV;
        else if (g_strcmp0(self->record_type, "TXT") == 0)
            rtype = G_RESOLVER_RECORD_TXT;
        else if (g_strcmp0(self->record_type, "NS") == 0)
            rtype = G_RESOLVER_RECORD_NS;
        else if (g_strcmp0(self->record_type, "SOA") == 0)
            rtype = G_RESOLVER_RECORD_SOA;
        else
        {
            /* Fallback: treat as A record */
            GList *addresses;

            addresses = g_resolver_lookup_by_name(resolver,
                                                   self->hostname,
                                                   NULL,
                                                   &error);
            if (addresses == NULL)
            {
                current_result = g_strdup_printf("error: %s",
                    error != NULL ? error->message : "unknown");
                g_clear_error(&error);
            }
            else
            {
                current_result = build_sorted_result(addresses);
                g_resolver_free_addresses(addresses);
            }

            goto emit;
        }

        records = g_resolver_lookup_records(resolver,
                                             self->hostname,
                                             rtype,
                                             NULL,
                                             &error);
        if (records == NULL)
        {
            current_result = g_strdup_printf("error: %s",
                error != NULL ? error->message : "unknown");
            g_clear_error(&error);
        }
        else
        {
            current_result = build_sorted_records_result(records,
                                                          self->record_type);
            g_list_free_full(records, (GDestroyNotify)g_variant_unref);
        }
    }

emit:
    /* Compare with last known result */
    if (g_strcmp0(current_result, self->last_result) != 0)
        event_name = "on_changed";
    else
        event_name = "on_same";

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "hostname",
        pod_variant_new_string_lossy(self->hostname != NULL ? self->hostname : ""));
    g_variant_builder_add(&builder, "{sv}", "record_type",
        pod_variant_new_string_lossy(self->record_type != NULL ? self->record_type : "A"));
    g_variant_builder_add(&builder, "{sv}", "current",
        pod_variant_new_string_lossy(current_result != NULL ? current_result : ""));
    g_variant_builder_add(&builder, "{sv}", "previous",
        pod_variant_new_string_lossy(self->last_result != NULL ? self->last_result : ""));
    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

    g_signal_emit_by_name(self, "event-fired", event_name, event_data);

    g_variant_unref(event_data);

    /* Update stored value */
    g_free(self->last_result);
    self->last_result = current_result;

    g_object_unref(resolver);

    return G_SOURCE_CONTINUE;
}

/* --- PodEventSource interface --- */

static gboolean
pod_dns_monitor_module_start(PodEventSource  *source,
                              GMainContext    *context,
                              GError         **error)
{
    PodDnsMonitorModule *self = POD_DNS_MONITOR_MODULE(source);

    (void)error;

    if (self->source != NULL)
        return TRUE;

    /* Do an immediate check */
    pod_dns_monitor_module_check(self);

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
        context, self->check_interval_seconds > 0
                                           ? self->check_interval_seconds
                                           : DEFAULT_CHECK_INTERVAL_SECS,
        pod_dns_monitor_module_check, self);

    return TRUE;
}

static void
pod_dns_monitor_module_stop(PodEventSource *source)
{
    PodDnsMonitorModule *self = POD_DNS_MONITOR_MODULE(source);

    pod_source_clear(&self->source);
}

static PodEventKind
pod_dns_monitor_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_DNS_CHANGE;
}

static const gchar *const *
pod_dns_monitor_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static void
pod_dns_monitor_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_dns_monitor_module_start;
    iface->stop                 = pod_dns_monitor_module_stop;
    iface->get_event_kind       = pod_dns_monitor_module_get_event_kind;
    iface->get_supported_events = pod_dns_monitor_module_get_supported_events;
}

/* --- PodModule overrides --- */

static const gchar *
pod_dns_monitor_module_get_name(PodModule *module)
{
    (void)module;
    return "dns_monitor";
}

static const gchar *
pod_dns_monitor_module_get_description(PodModule *module)
{
    (void)module;
    return "DNS record change detection event source";
}

static const gchar *
pod_dns_monitor_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  dns_monitor:\n"
        "    enabled: true\n"
        "    dns_server: \"\"\n"
        "    check_interval_seconds: 300\n";
}

static const gchar *
pod_dns_monitor_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  dns_monitor:\n"
        "    enabled: true\n"
        "    dns_server: \"\"                  # (reserved, uses system resolver)\n"
        "    check_interval_seconds: 300      # Seconds between DNS lookups\n"
        "\n"
        "  DSL:\n"
        "    dns_monitor->config(hostname: \"example.com\", record_type: \"A\");\n"
        "    dns_monitor->config_from_file(\"/etc/podomation/dns_monitor.yaml\");\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new(hostname[, record_type])   Monitor DNS records for a hostname\n"
        "    hostname (string): Hostname to monitor for DNS record changes\n"
        "    record_type (string, optional): DNS record type (A, AAAA, MX, SRV, TXT, NS, SOA). Default: \"A\"\n"
        "\n"
        "EVENTS (source)\n"
        "  on_changed         DNS records differ from previous check\n"
        "    Data: hostname (string), record_type (string),\n"
        "          current (string), previous (string)\n"
        "\n"
        "  on_same            DNS records match the previous check\n"
        "    Data: hostname (string), record_type (string),\n"
        "          current (string), previous (string)\n"
        "\n"
        "EXAMPLES\n"
        "  # Watch for A record changes on a production domain\n"
        "  pod web_dns = dns_monitor->new(\"example.com\", \"A\");\n"
        "  web_dns->on_changed => log->write_warn(\"DNS CHANGED: {hostname} was {previous}, now {current}\");\n"
        "  web_dns->on_changed => webhook->post(\"https://hooks.example.com/dns-alerts\");\n"
        "  web_dns->on_same => log->write_info(\"dns stable: {hostname} = {current}\");\n"
        "\n"
        "  # Watch MX records for the mail domain\n"
        "  pod mx_dns = dns_monitor->new(\"example.com\", \"MX\");\n"
        "  mx_dns->on_changed => log->write_warn(\"MX CHANGED: {hostname} was {previous}, now {current}\");\n"
        "\n"
        "  # Watch nameserver delegation\n"
        "  pod ns_dns = dns_monitor->new(\"example.com\", \"NS\");\n"
        "  ns_dns->on_changed => log->write_error(\"NS DELEGATION CHANGED: {hostname} - {current}\");\n"
        "\n"
        "NOTES\n"
        "  - Constructor args: hostname (string), record_type (string,\n"
        "    default \"A\"). Supported types: A, AAAA, MX, SRV, TXT, NS, SOA.\n"
        "  - Uses GResolver (system resolver); the dns_server config field\n"
        "    is reserved for future custom resolver support.\n"
        "  - Addresses are sorted and comma-joined for stable comparison.\n"
        "  - First check fires immediately on start, then periodically.\n"
        "  - on_changed fires on the very first check (previous is empty).\n";
}

static gboolean
pod_dns_monitor_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_dns_monitor_module_deactivate(PodModule *module)
{
    pod_dns_monitor_module_stop(POD_EVENT_SOURCE(module));
}

static void
pod_dns_monitor_module_configure_impl(PodModule *module,
                                      gpointer   config)
{
    PodDnsMonitorModule *self;
    PodConfig           *cfg;
    PodDnsMonitorConfig *dc;

    if (config == NULL)
        return;

    self = POD_DNS_MONITOR_MODULE(module);
    cfg  = POD_CONFIG(config);
    dc   = &cfg->modules.dns_monitor;

    if (dc->check_interval_seconds > 0)
        self->check_interval_seconds = dc->check_interval_seconds;
}

static PodModule *
pod_dns_monitor_module_create_instance(PodModule   *self,
                                       const gchar *constructor_name,
                                       GPtrArray   *constructor_args)
{
    const gchar *hostname    = "localhost";
    const gchar *record_type = "A";

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
    {
        hostname = g_ptr_array_index(constructor_args, 0);

        if (constructor_args->len > 1)
            record_type = g_ptr_array_index(constructor_args, 1);
    }

    return POD_MODULE(pod_dns_monitor_module_new(hostname, record_type));
}

/* --- Constructor parameter introspection --- */

static const PodConstructorParamInfo dns_monitor_constructor_params[] = {
    {
        "hostname",
        "string",
        "Hostname to monitor for DNS record changes.",
        TRUE  /* required */
    },
    {
        "record_type",
        "string",
        "DNS record type to query (A, AAAA, MX, SRV, TXT, NS, SOA). Default: \"A\".",
        FALSE  /* optional */
    }
};

static const PodConstructorParamInfo *
pod_dns_monitor_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(dns_monitor_constructor_params);
    return dns_monitor_constructor_params;
}

/* --- GObject overrides --- */

static void
pod_dns_monitor_module_get_property(GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
    PodDnsMonitorModule *self = POD_DNS_MONITOR_MODULE(object);

    switch (prop_id)
    {
    case PROP_HOSTNAME:
        g_value_set_string(value, self->hostname);
        break;
    case PROP_RECORD_TYPE:
        g_value_set_string(value, self->record_type);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_dns_monitor_module_set_property(GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
    PodDnsMonitorModule *self = POD_DNS_MONITOR_MODULE(object);

    switch (prop_id)
    {
    case PROP_HOSTNAME:
        g_free(self->hostname);
        self->hostname = g_value_dup_string(value);
        break;
    case PROP_RECORD_TYPE:
        g_free(self->record_type);
        self->record_type = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_dns_monitor_module_dispose(GObject *object)
{
    PodDnsMonitorModule *self = POD_DNS_MONITOR_MODULE(object);

    pod_source_clear(&self->source);

    G_OBJECT_CLASS(pod_dns_monitor_module_parent_class)->dispose(object);
}

static void
pod_dns_monitor_module_finalize(GObject *object)
{
    PodDnsMonitorModule *self = POD_DNS_MONITOR_MODULE(object);

    g_free(self->hostname);
    g_free(self->record_type);
    g_free(self->last_result);

    G_OBJECT_CLASS(pod_dns_monitor_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_dns_monitor_module_class_init(PodDnsMonitorModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_dns_monitor_module_get_property;
    object_class->set_property = pod_dns_monitor_module_set_property;
    object_class->dispose      = pod_dns_monitor_module_dispose;
    object_class->finalize     = pod_dns_monitor_module_finalize;

    module_class->get_name           = pod_dns_monitor_module_get_name;
    module_class->get_description    = pod_dns_monitor_module_get_description;
    module_class->get_config_example = pod_dns_monitor_module_get_config_example;
    module_class->get_help           = pod_dns_monitor_module_get_help;
    module_class->activate           = pod_dns_monitor_module_activate;
    module_class->deactivate      = pod_dns_monitor_module_deactivate;
    module_class->configure       = pod_dns_monitor_module_configure_impl;
    module_class->create_instance        = pod_dns_monitor_module_create_instance;
    module_class->get_constructor_params = pod_dns_monitor_module_get_constructor_params;

    /**
     * PodDnsMonitorModule:hostname:
     *
     * The hostname to monitor for DNS changes.
     */
    dm_properties[PROP_HOSTNAME] =
        g_param_spec_string("hostname",
                            "Hostname",
                            "Hostname to monitor",
                            NULL,
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);

    /**
     * PodDnsMonitorModule:record-type:
     *
     * The DNS record type to query (e.g. "A", "AAAA", "MX", "SRV").
     */
    dm_properties[PROP_RECORD_TYPE] =
        g_param_spec_string("record-type",
                            "Record Type",
                            "DNS record type to query",
                            "A",
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      dm_properties);
}

static void
pod_dns_monitor_module_init(PodDnsMonitorModule *self)
{
    self->hostname               = NULL;
    self->record_type            = g_strdup("A");
    self->last_result            = NULL;
    self->check_interval_seconds = DEFAULT_CHECK_INTERVAL_SECS;
    self->source              = NULL;
}

/* --- Public API --- */

PodDnsMonitorModule *
pod_dns_monitor_module_new(const gchar *hostname,
                            const gchar *record_type)
{
    return g_object_new(POD_TYPE_DNS_MONITOR_MODULE,
                        "hostname", hostname,
                        "record-type", record_type,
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
    return POD_TYPE_DNS_MONITOR_MODULE;
}
