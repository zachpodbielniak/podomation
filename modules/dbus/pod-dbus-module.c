/*
 * pod-dbus-module.c - D-Bus signal subscription event source module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>

#include <gio/gio.h>
#include <string.h>

#include "pod-dbus-module.h"

/**
 * SECTION:pod-dbus-module
 * @title: PodDbusModule
 * @short_description: D-Bus signal subscription event source
 *
 * #PodDbusModule is an event source that subscribes to D-Bus signals
 * on the session or system bus. When a matching signal arrives, it
 * fires an "on_signal" event with the signal details as event data.
 */

struct _PodDbusModule
{
    PodModule parent_instance;

    gchar            *bus_name;
    gchar            *object_path;
    gchar            *interface_name;
    gboolean          use_system_bus;

    GDBusConnection  *connection;
    guint             subscription_id;
};

static void pod_dbus_module_event_source_init(PodEventSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodDbusModule, pod_dbus_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_dbus_module_event_source_init))

enum
{
    PROP_0,
    PROP_BUS_NAME,
    PROP_OBJECT_PATH,
    PROP_INTERFACE_NAME,
    N_PROPERTIES
};

static GParamSpec *dbus_properties[N_PROPERTIES] = { NULL };

static const gchar *supported_events[] = { "on_signal", NULL };

/* --- D-Bus signal callback --- */

static void
pod_dbus_module_on_signal(GDBusConnection *connection,
                          const gchar     *sender_name,
                          const gchar     *object_path,
                          const gchar     *interface_name,
                          const gchar     *signal_name,
                          GVariant        *parameters,
                          gpointer         user_data)
{
    PodDbusModule *self = POD_DBUS_MODULE(user_data);
    GVariantBuilder builder;
    GVariant *event_data;
    gchar *params_str;

    (void)connection;

    params_str = g_variant_print(parameters, TRUE);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "sender",
        pod_variant_new_string_lossy(sender_name != NULL ? sender_name : ""));
    g_variant_builder_add(&builder, "{sv}", "signal_name",
        pod_variant_new_string_lossy(signal_name != NULL ? signal_name : ""));
    g_variant_builder_add(&builder, "{sv}", "interface",
        pod_variant_new_string_lossy(interface_name != NULL ? interface_name : ""));
    g_variant_builder_add(&builder, "{sv}", "object_path",
        pod_variant_new_string_lossy(object_path != NULL ? object_path : ""));
    g_variant_builder_add(&builder, "{sv}", "parameters",
        pod_variant_new_string_lossy(params_str != NULL ? params_str : ""));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

    g_signal_emit_by_name(self, "event-fired", "on_signal", event_data);

    g_variant_unref(event_data);
    g_free(params_str);
}

/* --- PodEventSource interface --- */

static gboolean
pod_dbus_module_start(PodEventSource  *source,
                      GMainContext    *context,
                      GError         **error)
{
    PodDbusModule *self = POD_DBUS_MODULE(source);
    GError *local_error = NULL;
    GBusType bus_type;

    (void)context;

    if (self->connection != NULL)
        return TRUE;

    bus_type = self->use_system_bus ? G_BUS_TYPE_SYSTEM : G_BUS_TYPE_SESSION;

    self->connection = g_bus_get_sync(bus_type, NULL, &local_error);
    if (self->connection == NULL)
    {
        g_propagate_error(error, local_error);
        return FALSE;
    }

    self->subscription_id = g_dbus_connection_signal_subscribe(
        self->connection,
        self->bus_name,
        self->interface_name,
        NULL,   /* member (signal name) — NULL means all signals */
        self->object_path,
        NULL,   /* arg0 — no filtering */
        G_DBUS_SIGNAL_FLAGS_NONE,
        pod_dbus_module_on_signal,
        self,
        NULL);  /* user_data_free_func */

    return TRUE;
}

static void
pod_dbus_module_stop(PodEventSource *source)
{
    PodDbusModule *self = POD_DBUS_MODULE(source);

    if (self->connection != NULL && self->subscription_id != 0)
    {
        g_dbus_connection_signal_unsubscribe(self->connection,
                                             self->subscription_id);
        self->subscription_id = 0;
    }

    g_clear_object(&self->connection);
}

static PodEventKind
pod_dbus_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_DBUS;
}

static const gchar *const *
pod_dbus_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static void
pod_dbus_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_dbus_module_start;
    iface->stop                 = pod_dbus_module_stop;
    iface->get_event_kind       = pod_dbus_module_get_event_kind;
    iface->get_supported_events = pod_dbus_module_get_supported_events;
}

/* --- PodModule overrides --- */

static const gchar *
pod_dbus_module_get_name(PodModule *module)
{
    (void)module;
    return "dbus";
}

static const gchar *
pod_dbus_module_get_description(PodModule *module)
{
    (void)module;
    return "D-Bus signal subscription event source";
}

static const gchar *
pod_dbus_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  dbus:\n"
        "    enabled: true\n"
        "    use_system_bus: false\n";
}

static const gchar *
pod_dbus_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  dbus:\n"
        "    enabled: true\n"
        "    use_system_bus: false    # true = system bus, false = session bus\n"
        "\n"
        "  DSL:\n"
        "    dbus->config(bus_name: \"org.freedesktop.NetworkManager\", interface_name: \"org.freedesktop.NetworkManager\", object_path: \"/org/freedesktop/NetworkManager\");\n"
        "    dbus->config_from_file(\"/etc/podomation/dbus.yaml\");\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new(bus_name, object_path, interface_name)   Subscribe to D-Bus signals\n"
        "    bus_name (string): D-Bus well-known name (e.g. \"org.freedesktop.NetworkManager\")\n"
        "    object_path (string): D-Bus object path (e.g. \"/org/freedesktop/NetworkManager\")\n"
        "    interface_name (string): D-Bus interface name to subscribe to\n"
        "\n"
        "EVENTS (source)\n"
        "  on_signal          D-Bus signal received matching the subscription\n"
        "    Data: sender (string), signal_name (string),\n"
        "          interface (string), object_path (string),\n"
        "          parameters (string, GVariant printed form)\n"
        "\n"
        "EXAMPLES\n"
        "  # Watch NetworkManager for connectivity changes\n"
        "  pod nm_watch = dbus_event->new(\n"
        "    \"org.freedesktop.NetworkManager\",\n"
        "    \"/org/freedesktop/NetworkManager\",\n"
        "    \"org.freedesktop.NetworkManager\"\n"
        "  );\n"
        "  nm_watch->on_signal => log->write_info(\"NetworkManager signal: {signal_name}\");\n"
        "\n"
        "  # Watch UDisks2 for drive hotplug events\n"
        "  pod udisks = dbus_event->new(\n"
        "    \"org.freedesktop.UDisks2\",\n"
        "    \"/org/freedesktop/UDisks2\",\n"
        "    \"org.freedesktop.DBus.ObjectManager\"\n"
        "  );\n"
        "  udisks->on_signal => log->write_info(\"UDisks2 event: {signal_name}\");\n"
        "\n"
        "NOTES\n"
        "  - Constructor takes 3 args: bus_name, object_path, interface_name.\n"
        "  - Subscribes to ALL signals on the given interface (no per-signal\n"
        "    filtering). Filter by signal_name in your handler if needed.\n"
        "  - The use_system_bus config option controls which bus to connect\n"
        "    to; the default is the session bus.\n"
        "  - Parameters are serialized to a string via g_variant_print().\n";
}

static gboolean
pod_dbus_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_dbus_module_deactivate(PodModule *module)
{
    pod_dbus_module_stop(POD_EVENT_SOURCE(module));
}

static void
pod_dbus_module_configure_impl(PodModule *module,
                               gpointer   config)
{
    PodConfig     *cfg;
    PodDbusConfig *dc;

    if (config == NULL)
        return;

    cfg = POD_CONFIG(config);
    dc  = &cfg->modules.dbus;

    POD_DBUS_MODULE(module)->use_system_bus = dc->use_system_bus;
}

static PodModule *
pod_dbus_module_create_instance(PodModule   *self,
                                const gchar *constructor_name,
                                GPtrArray   *constructor_args)
{
    PodModule *instance;

    (void)constructor_name;

    /* The module's configuration first, this pod's arguments on top. */
    instance = pod_module_new_instance(self);
    pod_module_apply_constructor_arg(instance, "bus-name",
                                     constructor_args, 0);
    pod_module_apply_constructor_arg(instance, "object-path",
                                     constructor_args, 1);
    pod_module_apply_constructor_arg(instance, "interface-name",
                                     constructor_args, 2);

    return instance;
}

/* --- Constructor parameter introspection --- */

static const PodConstructorParamInfo dbus_constructor_params[] = {
    {
        "bus_name",
        "string",
        "D-Bus well-known name (e.g. \"org.freedesktop.NetworkManager\").",
        TRUE  /* required */
    },
    {
        "object_path",
        "string",
        "D-Bus object path (e.g. \"/org/freedesktop/NetworkManager\").",
        TRUE  /* required */
    },
    {
        "interface_name",
        "string",
        "D-Bus interface name to subscribe to.",
        TRUE  /* required */
    }
};

static const PodConstructorParamInfo *
pod_dbus_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(dbus_constructor_params);
    return dbus_constructor_params;
}

/* --- GObject overrides --- */

static void
pod_dbus_module_get_property(GObject    *object,
                             guint       prop_id,
                             GValue     *value,
                             GParamSpec *pspec)
{
    PodDbusModule *self = POD_DBUS_MODULE(object);

    switch (prop_id)
    {
    case PROP_BUS_NAME:
        g_value_set_string(value, self->bus_name);
        break;
    case PROP_OBJECT_PATH:
        g_value_set_string(value, self->object_path);
        break;
    case PROP_INTERFACE_NAME:
        g_value_set_string(value, self->interface_name);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_dbus_module_set_property(GObject      *object,
                             guint         prop_id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
    PodDbusModule *self = POD_DBUS_MODULE(object);

    switch (prop_id)
    {
    case PROP_BUS_NAME:
        g_free(self->bus_name);
        self->bus_name = g_value_dup_string(value);
        break;
    case PROP_OBJECT_PATH:
        g_free(self->object_path);
        self->object_path = g_value_dup_string(value);
        break;
    case PROP_INTERFACE_NAME:
        g_free(self->interface_name);
        self->interface_name = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_dbus_module_dispose(GObject *object)
{
    PodDbusModule *self = POD_DBUS_MODULE(object);

    pod_dbus_module_stop(POD_EVENT_SOURCE(self));

    G_OBJECT_CLASS(pod_dbus_module_parent_class)->dispose(object);
}

static void
pod_dbus_module_finalize(GObject *object)
{
    PodDbusModule *self = POD_DBUS_MODULE(object);

    g_free(self->bus_name);
    g_free(self->object_path);
    g_free(self->interface_name);

    G_OBJECT_CLASS(pod_dbus_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_dbus_module_class_init(PodDbusModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_dbus_module_get_property;
    object_class->set_property = pod_dbus_module_set_property;
    object_class->dispose      = pod_dbus_module_dispose;
    object_class->finalize     = pod_dbus_module_finalize;

    module_class->get_name           = pod_dbus_module_get_name;
    module_class->get_description    = pod_dbus_module_get_description;
    module_class->get_config_example = pod_dbus_module_get_config_example;
    module_class->get_help           = pod_dbus_module_get_help;
    module_class->activate           = pod_dbus_module_activate;
    module_class->deactivate      = pod_dbus_module_deactivate;
    module_class->configure       = pod_dbus_module_configure_impl;
    module_class->create_instance        = pod_dbus_module_create_instance;
    module_class->get_constructor_params = pod_dbus_module_get_constructor_params;

    /**
     * PodDbusModule:bus-name:
     *
     * The well-known D-Bus bus name to subscribe to.
     */
    dbus_properties[PROP_BUS_NAME] =
        g_param_spec_string("bus-name",
                            "Bus Name",
                            "D-Bus well-known bus name",
                            NULL,
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT |
                            G_PARAM_STATIC_STRINGS);

    /**
     * PodDbusModule:object-path:
     *
     * The D-Bus object path to filter signals on.
     */
    dbus_properties[PROP_OBJECT_PATH] =
        g_param_spec_string("object-path",
                            "Object Path",
                            "D-Bus object path",
                            NULL,
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT |
                            G_PARAM_STATIC_STRINGS);

    /**
     * PodDbusModule:interface-name:
     *
     * The D-Bus interface name to filter signals from.
     */
    dbus_properties[PROP_INTERFACE_NAME] =
        g_param_spec_string("interface-name",
                            "Interface Name",
                            "D-Bus interface name",
                            NULL,
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT |
                            G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      dbus_properties);
}

static void
pod_dbus_module_init(PodDbusModule *self)
{
    self->bus_name        = NULL;
    self->object_path     = NULL;
    self->interface_name  = NULL;
    self->use_system_bus  = FALSE;
    self->connection      = NULL;
    self->subscription_id = 0;
}

/* --- Public API --- */

PodDbusModule *
pod_dbus_module_new(const gchar *bus_name,
                    const gchar *object_path,
                    const gchar *interface_name)
{
    return g_object_new(POD_TYPE_DBUS_MODULE,
                        "bus-name", bus_name,
                        "object-path", object_path,
                        "interface-name", interface_name,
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
    return POD_TYPE_DBUS_MODULE;
}
