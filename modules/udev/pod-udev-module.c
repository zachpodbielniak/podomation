/*
 * pod-udev-module.c - Udev module GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file contains only type registration, GObject overrides, and
 * PodModule overrides. The PodEventSource implementation is in
 * pod-udev-source.c and the PodEventHandler implementation is in
 * pod-udev-handler.c.
 */

#include <podomation.h>

#include "pod-udev-private.h"

G_DEFINE_FINAL_TYPE_WITH_CODE(PodUdevModule, pod_udev_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_udev_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_udev_module_event_handler_init))

enum
{
    PROP_0,
    PROP_SUBSYSTEM,
    PROP_DEVTYPE,
    N_PROPERTIES
};

static GParamSpec *udev_properties[N_PROPERTIES] = { NULL };

/* --- Constructor parameter introspection --- */

static const PodConstructorParamInfo udev_constructor_params[] = {
    {
        "subsystem",
        "string",
        "Udev subsystem to monitor (e.g. \"block\", \"net\", \"usb\", \"input\"). "
        "When set, only events from this subsystem are received.",
        TRUE
    },
    {
        "devtype",
        "string",
        "Optional device type filter within the subsystem (e.g. \"disk\", "
        "\"partition\" for block subsystem). Omit to receive all device types.",
        FALSE
    }
};

static const PodConstructorParamInfo *
pod_udev_module_get_constructor_params(PodModule *self,
                                       guint     *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(udev_constructor_params);
    return udev_constructor_params;
}

/* --- PodModule overrides --- */

static const gchar *
pod_udev_module_get_name(PodModule *module)
{
    (void)module;
    return "udev";
}

static const gchar *
pod_udev_module_get_description(PodModule *module)
{
    (void)module;
    return "Linux udev device event source and device query handler";
}

static const gchar *
pod_udev_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  udev:\n"
        "    enabled: true\n";
}

static const gchar *
pod_udev_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  udev:\n"
        "    enabled: true\n"
        "\n"
        "  DSL:\n"
        "    udev->new(\"block\");              # monitor block devices\n"
        "    udev->new(\"block\", \"disk\");       # monitor block disks only\n"
        "    udev->new(\"net\");                # monitor network interfaces\n"
        "    udev->new(\"usb\");                # monitor USB devices\n"
        "\n"
        "  The subsystem is required and set per-pod via the constructor.\n"
        "  The optional devtype narrows the filter within the subsystem.\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new(subsystem[, devtype])\n"
        "    subsystem (string, required): udev subsystem to monitor\n"
        "    devtype (string, optional): device type filter\n"
        "\n"
        "  One pod per subsystem -- each monitors its own:\n"
        "    pod disks = udev->new(\"block\", \"disk\");\n"
        "    pod nics  = udev->new(\"net\");\n"
        "\n"
        "EVENTS (source)\n"
        "  on_add              Device added to the system\n"
        "  on_remove           Device removed from the system\n"
        "  on_change           Device property or state changed\n"
        "  on_bind             Driver bound to a device\n"
        "  on_unbind           Driver unbound from a device\n"
        "  on_move             Device node moved or renamed\n"
        "  on_online           Network interface came online\n"
        "  on_offline          Network interface went offline\n"
        "\n"
        "  All events carry the same data fields:\n"
        "    action (string)      - udev action string\n"
        "    subsystem (string)   - device subsystem\n"
        "    devtype (string)     - device type\n"
        "    devnode (string)     - device node path (e.g. /dev/sda)\n"
        "    devpath (string)     - kernel device path\n"
        "    syspath (string)     - full sysfs path\n"
        "    driver (string)      - kernel driver name\n"
        "    id_fs_type (string)  - filesystem type\n"
        "    id_fs_uuid (string)  - filesystem UUID\n"
        "    id_fs_label (string) - filesystem label\n"
        "    id_serial (string)   - device serial number\n"
        "    id_model (string)    - device model\n"
        "    id_vendor (string)   - device vendor\n"
        "\n"
        "HANDLERS\n"
        "  trigger               Write \"change\" to a device's uevent file\n"
        "    Params: devpath (string, required)\n"
        "    Result: triggered (bool), error (string)\n"
        "\n"
        "  get_property          Read a single udev property from a device\n"
        "    Params: devpath (string, required), property (string, required)\n"
        "    Result: value (string), found (bool)\n"
        "\n"
        "  get_device_info       Read all properties from a device\n"
        "    Params: devpath (string, required)\n"
        "    Result: subsystem, devtype, devnode, devpath, syspath,\n"
        "            driver (strings), properties (dict of all props)\n"
        "\n"
        "  list_devices          Enumerate devices matching filters\n"
        "    Params: subsystem (string, optional), devtype (string, optional)\n"
        "    Result: devices (array of device dicts), count (uint32)\n"
        "\n"
        "  wait_for_device       Block until a matching device appears\n"
        "    Params: subsystem (string, required), property (string, required),\n"
        "            value (string, required), timeout_ms (uint32, optional)\n"
        "    Result: found (bool), devpath (string), devnode (string),\n"
        "            error (string)\n"
        "\n"
        "EXAMPLES\n"
        "  # Alert when a USB storage device is plugged in\n"
        "  pod usb_watch = udev->new(\"block\", \"disk\");\n"
        "  usb_watch->on_add\n"
        "    => log->write_info(\"disk added: {devnode} ({id_model})\");\n"
        "\n"
        "  # Auto-mount USB drives\n"
        "  pod usb_mount = udev->new(\"block\", \"partition\");\n"
        "  usb_mount->on_add\n"
        "    => process->execute(\"udisksctl\", \"mount\", \"-b\", \"{devnode}\");\n"
        "  usb_mount->on_remove\n"
        "    => log->write_warning(\"partition removed: {devnode}\");\n"
        "\n"
        "  # Monitor network interface state changes\n"
        "  pod net_watch = udev->new(\"net\");\n"
        "  net_watch->on_online\n"
        "    => log->write_info(\"interface online: {devnode}\");\n"
        "  net_watch->on_offline\n"
        "    => gotify->send_message(\"network down\", \"priority: 8\");\n"
        "\n"
        "  # Query device info on demand\n"
        "  pod disk_info = timer->new(60000);\n"
        "  res info := disk_info->on_tick\n"
        "    => udev->list_devices(subsystem: \"block\", devtype: \"disk\");\n"
        "\n"
        "  # Wait for a specific USB device before proceeding\n"
        "  res dev := startup->on_start\n"
        "    => udev->wait_for_device(subsystem: \"usb\",\n"
        "         property: \"ID_SERIAL\", value: \"MyDevice_1234\",\n"
        "         timeout_ms: 10000);\n"
        "\n"
        "NOTES\n"
        "  - Uses libudev's netlink monitor for zero-polling event delivery.\n"
        "  - The subsystem filter is applied at the kernel level via\n"
        "    udev_monitor_filter_add_match_subsystem_devtype().\n"
        "  - on_online/on_offline are synthetic events derived from \"change\"\n"
        "    events on the \"net\" subsystem by reading the operstate sysattr.\n"
        "  - The trigger handler requires write access to /sys/.../uevent\n"
        "    (typically requires root or appropriate capabilities).\n"
        "  - wait_for_device first scans existing devices, then monitors\n"
        "    for new arrivals. Defaults to 30s timeout if none specified.\n";
}

static gboolean
pod_udev_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_udev_module_deactivate(PodModule *module)
{
    PodEventSourceInterface *iface;

    iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(module));
    if (iface->stop != NULL)
        iface->stop(POD_EVENT_SOURCE(module));
}

static void
pod_udev_module_configure_impl(PodModule *module,
                                gpointer   config)
{
    (void)module;
    (void)config;
}

/* --- GObject overrides --- */

static void
pod_udev_module_get_property(GObject    *object,
                             guint       prop_id,
                             GValue     *value,
                             GParamSpec *pspec)
{
    PodUdevModule *self = POD_UDEV_MODULE(object);

    switch (prop_id)
    {
    case PROP_SUBSYSTEM:
        g_value_set_string(value, self->subsystem);
        break;
    case PROP_DEVTYPE:
        g_value_set_string(value, self->devtype);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_udev_module_set_property(GObject      *object,
                             guint         prop_id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
    PodUdevModule *self = POD_UDEV_MODULE(object);

    switch (prop_id)
    {
    case PROP_SUBSYSTEM:
        g_free(self->subsystem);
        self->subsystem = g_value_dup_string(value);
        break;
    case PROP_DEVTYPE:
        g_free(self->devtype);
        self->devtype = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_udev_module_dispose(GObject *object)
{
    PodUdevModule *self = POD_UDEV_MODULE(object);

    if (self->running)
    {
        PodEventSourceInterface *iface;

        iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }

    G_OBJECT_CLASS(pod_udev_module_parent_class)->dispose(object);
}

static void
pod_udev_module_finalize(GObject *object)
{
    PodUdevModule *self = POD_UDEV_MODULE(object);

    g_free(self->subsystem);
    g_free(self->devtype);

    G_OBJECT_CLASS(pod_udev_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

/* --- Constructor instance creation --- */

/*
 * udev already declared constructor parameters, so kwargs were mapped to
 * positional arguments and then discarded by the base class default --
 * every udev pod monitored whatever the module-level config said.
 */
static PodModule *
pod_udev_module_create_instance(PodModule   *self,
                                const gchar *constructor_name,
                                GPtrArray   *constructor_args)
{
    const gchar *subsystem = NULL;
    const gchar *devtype   = NULL;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
    {
        const gchar *arg = g_ptr_array_index(constructor_args, 0);

        if (arg != NULL && arg[0] != '\0')
            subsystem = arg;
    }

    if (constructor_args != NULL && constructor_args->len > 1)
    {
        const gchar *arg = g_ptr_array_index(constructor_args, 1);

        if (arg != NULL && arg[0] != '\0')
            devtype = arg;
    }

    if (subsystem == NULL)
        g_warning("udev: pod created with no subsystem; "
                  "use udev->new(\"block\")");

    return POD_MODULE(pod_udev_module_new(subsystem, devtype));
}

static void
pod_udev_module_class_init(PodUdevModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_udev_module_get_property;
    object_class->set_property = pod_udev_module_set_property;
    object_class->dispose      = pod_udev_module_dispose;
    object_class->finalize     = pod_udev_module_finalize;

    module_class->get_name               = pod_udev_module_get_name;
    module_class->get_description        = pod_udev_module_get_description;
    module_class->get_config_example     = pod_udev_module_get_config_example;
    module_class->get_help               = pod_udev_module_get_help;
    module_class->activate               = pod_udev_module_activate;
    module_class->deactivate             = pod_udev_module_deactivate;
    module_class->configure              = pod_udev_module_configure_impl;
    module_class->create_instance        = pod_udev_module_create_instance;
    module_class->get_constructor_params = pod_udev_module_get_constructor_params;

    /**
     * PodUdevModule:subsystem:
     *
     * The udev subsystem to monitor (e.g. "block", "net", "usb").
     */
    udev_properties[PROP_SUBSYSTEM] =
        g_param_spec_string("subsystem",
                            "Subsystem",
                            "Udev subsystem to monitor",
                            NULL,
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);

    /**
     * PodUdevModule:devtype:
     *
     * Optional device type filter within the subsystem
     * (e.g. "disk", "partition" for block subsystem).
     */
    udev_properties[PROP_DEVTYPE] =
        g_param_spec_string("devtype",
                            "Device Type",
                            "Optional device type filter",
                            NULL,
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      udev_properties);
}

static void
pod_udev_module_init(PodUdevModule *self)
{
    self->subsystem = NULL;
    self->devtype   = NULL;
    self->udev      = NULL;
    self->monitor   = NULL;
    self->channel   = NULL;
    self->watch_source = NULL;
    self->running   = FALSE;
}

/* --- Public API --- */

PodUdevModule *
pod_udev_module_new(const gchar *subsystem,
                    const gchar *devtype)
{
    return g_object_new(POD_TYPE_UDEV_MODULE,
                        "subsystem", subsystem,
                        "devtype", devtype,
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
    return POD_TYPE_UDEV_MODULE;
}
