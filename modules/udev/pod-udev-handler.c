/*
 * pod-udev-handler.c - Udev PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Handles device queries and actions: "trigger", "get_property",
 * "get_device_info", "list_devices", "wait_for_device".
 */

#include <podomation.h>

#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <sys/select.h>
#include <libudev.h>

#include "pod-udev-private.h"

static const gchar *handler_events[] = {
    "trigger", "get_property", "get_device_info",
    "list_devices", "wait_for_device",
    NULL
};

/* --- Parameter info arrays for each handler --- */

static const PodHandlerParamInfo trigger_params[] = {
    { "devpath", "string", "Kernel device path (e.g. /devices/pci0000:00/...)", TRUE }
};

static const PodHandlerParamInfo get_property_params[] = {
    { "devpath",  "string", "Kernel device path", TRUE },
    { "property", "string", "Udev property name to retrieve (e.g. ID_SERIAL)", TRUE }
};

static const PodHandlerParamInfo get_device_info_params[] = {
    { "devpath", "string", "Kernel device path", TRUE }
};

static const PodHandlerParamInfo list_devices_params[] = {
    { "subsystem", "string", "Filter by subsystem (e.g. block, net, usb)", FALSE },
    { "devtype",   "string", "Filter by device type (e.g. disk, partition)", FALSE }
};

static const PodHandlerParamInfo wait_for_device_params[] = {
    { "subsystem",  "string", "Subsystem to monitor (e.g. block, net)", TRUE },
    { "property",   "string", "Property name to match (e.g. ID_SERIAL)", TRUE },
    { "value",      "string", "Property value to match", TRUE },
    { "timeout_ms", "uint32", "Timeout in milliseconds (0 = no timeout)", FALSE }
};

/* --- Return field info arrays --- */

static const PodHandlerReturnInfo trigger_return_fields[] = {
    { "triggered", "boolean", "Whether the trigger write succeeded" },
    { "error",     "string",  "Error message if trigger failed" }
};

static const PodHandlerReturnInfo get_property_return_fields[] = {
    { "value", "string",  "Property value" },
    { "found", "boolean", "Whether the property was found" }
};

static const PodHandlerReturnInfo get_device_info_return_fields[] = {
    { "subsystem", "string", "Device subsystem" },
    { "devtype",   "string", "Device type" },
    { "devnode",   "string", "Device node path" },
    { "devpath",   "string", "Kernel device path" },
    { "syspath",   "string", "Full sysfs path" },
    { "driver",    "string", "Kernel driver name" },
    { "properties", "dict",  "All udev properties as key-value pairs" }
};

static const PodHandlerReturnInfo list_devices_return_fields[] = {
    { "devices", "array", "Array of device info dicts" },
    { "count",   "uint32", "Number of devices found" }
};

static const PodHandlerReturnInfo wait_for_device_return_fields[] = {
    { "found",   "boolean", "Whether a matching device was found" },
    { "devpath", "string",  "Kernel device path of matched device" },
    { "devnode", "string",  "Device node path of matched device" },
    { "error",   "string",  "Error message if wait failed or timed out" }
};

/*
 * A handler's arguments arrive as a positional tuple from the DSL --
 * both call forms build one -- and as an a{sv} from a C caller. These
 * read only the a{sv}, so every udev handler written in DSL was refused
 * for a devpath that had been supplied, and the refusal named the
 * argument rather than the marshalling.
 *
 * pod_params_lookup_* reads both and takes the position from this
 * module's own get_handler_params(), so a parameter cannot be added to
 * one marshalling and not the other.
 */

/* --- Helper: extract string param from variant --- */

static const gchar *
get_string_param(PodEventHandler *handler,
                 const gchar     *event_name,
                 GVariant        *params,
                 const gchar     *key)
{
    return pod_params_lookup_string(handler, event_name, params, key);
}

/* --- Helper: extract uint32 param from variant --- */

static guint32
get_uint32_param(PodEventHandler *handler,
                 const gchar     *event_name,
                 GVariant        *params,
                 const gchar     *key,
                 guint32          default_val)
{
    return (guint32)pod_params_lookup_int64(handler, event_name, params,
                                            key, (gint64)default_val);
}

/* --- Handler: trigger --- */

static gboolean
handle_trigger(PodEventHandler  *handler,
               const gchar      *event_name,
               GVariant         *params,
               GVariant        **result)
{
    const gchar    *devpath;
    gchar          *uevent_path;
    FILE           *fp;
    GVariantBuilder rb;

    devpath = get_string_param(handler, event_name, params, "devpath");
    if (devpath == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "triggered",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string("missing required parameter: devpath"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    uevent_path = g_strdup_printf("/sys%s/uevent", devpath);
    fp = fopen(uevent_path, "w");

    if (fp == NULL)
    {
        if (result != NULL)
        {
            gchar *errmsg;

            errmsg = g_strdup_printf("failed to open %s: %s",
                                     uevent_path, g_strerror(errno));
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "triggered",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  pod_variant_new_string_lossy(errmsg));
            *result = g_variant_builder_end(&rb);
            g_free(errmsg);
        }
        g_free(uevent_path);
        return FALSE;
    }

    fprintf(fp, "change");
    fclose(fp);
    g_free(uevent_path);

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "triggered",
                              g_variant_new_boolean(TRUE));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

/* --- Handler: get_property --- */

static gboolean
handle_get_property(PodEventHandler  *handler,
                    const gchar      *event_name,
                    GVariant         *params,
                    GVariant        **result)
{
    const gchar        *devpath;
    const gchar        *property;
    struct udev        *udev;
    struct udev_device *dev;
    const gchar        *value;
    GVariantBuilder     rb;
    gchar              *syspath;

    devpath  = get_string_param(handler, event_name, params, "devpath");
    property = get_string_param(handler, event_name, params, "property");

    if (devpath == NULL || property == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "value",
                                  g_variant_new_string(""));
            g_variant_builder_add(&rb, "{sv}", "found",
                                  g_variant_new_boolean(FALSE));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    udev = udev_new();
    if (udev == NULL)
        return FALSE;

    syspath = g_strdup_printf("/sys%s", devpath);
    dev = udev_device_new_from_syspath(udev, syspath);
    g_free(syspath);
    if (dev == NULL)
    {
        /* Try with the path as-is (it might already be a syspath) */
        dev = udev_device_new_from_syspath(udev, devpath);
    }

    if (dev == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "value",
                                  g_variant_new_string(""));
            g_variant_builder_add(&rb, "{sv}", "found",
                                  g_variant_new_boolean(FALSE));
            *result = g_variant_builder_end(&rb);
        }
        udev_unref(udev);
        return FALSE;
    }

    value = udev_device_get_property_value(dev, property);

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "value",
                              pod_variant_new_string_lossy(udev_safe_str(value)));
        g_variant_builder_add(&rb, "{sv}", "found",
                              g_variant_new_boolean(value != NULL));
        *result = g_variant_builder_end(&rb);
    }

    udev_device_unref(dev);
    udev_unref(udev);
    return TRUE;
}

/* --- Handler: get_device_info --- */

static gboolean
handle_get_device_info(PodEventHandler  *handler,
                       const gchar      *event_name,
                       GVariant         *params,
                       GVariant        **result)
{
    const gchar               *devpath;
    struct udev               *udev;
    struct udev_device        *dev;
    struct udev_list_entry    *props;
    struct udev_list_entry    *entry;
    GVariantBuilder            rb;
    GVariantBuilder            props_builder;
    gchar                     *syspath;

    devpath = get_string_param(handler, event_name, params, "devpath");
    if (devpath == NULL)
        return FALSE;

    udev = udev_new();
    if (udev == NULL)
        return FALSE;

    syspath = g_strdup_printf("/sys%s", devpath);
    dev = udev_device_new_from_syspath(udev, syspath);
    if (dev == NULL)
    {
        /* Try with devpath as-is */
        dev = udev_device_new_from_syspath(udev, devpath);
    }
    g_free(syspath);

    if (dev == NULL)
    {
        udev_unref(udev);
        return FALSE;
    }

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "subsystem",
                              pod_variant_new_string_lossy(udev_safe_str(
                                  udev_device_get_subsystem(dev))));
        g_variant_builder_add(&rb, "{sv}", "devtype",
                              pod_variant_new_string_lossy(udev_safe_str(
                                  udev_device_get_devtype(dev))));
        g_variant_builder_add(&rb, "{sv}", "devnode",
                              pod_variant_new_string_lossy(udev_safe_str(
                                  udev_device_get_devnode(dev))));
        g_variant_builder_add(&rb, "{sv}", "devpath",
                              pod_variant_new_string_lossy(udev_safe_str(
                                  udev_device_get_devpath(dev))));
        g_variant_builder_add(&rb, "{sv}", "syspath",
                              pod_variant_new_string_lossy(udev_safe_str(
                                  udev_device_get_syspath(dev))));
        g_variant_builder_add(&rb, "{sv}", "driver",
                              pod_variant_new_string_lossy(udev_safe_str(
                                  udev_device_get_driver(dev))));

        /* Build properties dict */
        g_variant_builder_init(&props_builder, G_VARIANT_TYPE("a{ss}"));
        props = udev_device_get_properties_list_entry(dev);
        udev_list_entry_foreach(entry, props)
        {
            g_variant_builder_add(&props_builder, "{@s@s}",
                                  pod_variant_new_string_lossy(udev_list_entry_get_name(entry)),
                                  pod_variant_new_string_lossy(udev_safe_str(
                                      udev_list_entry_get_value(entry))));
        }
        g_variant_builder_add(&rb, "{sv}", "properties",
                              g_variant_builder_end(&props_builder));

        *result = g_variant_builder_end(&rb);
    }

    udev_device_unref(dev);
    udev_unref(udev);
    return TRUE;
}

/* --- Handler: list_devices --- */

static gboolean
handle_list_devices(PodEventHandler  *handler,
                    const gchar      *event_name,
                    GVariant         *params,
                    GVariant        **result)
{
    const gchar               *subsystem;
    const gchar               *devtype;
    struct udev               *udev;
    struct udev_enumerate     *enumerate;
    struct udev_list_entry    *devices;
    struct udev_list_entry    *entry;
    GVariantBuilder            rb;
    GVariantBuilder            arr;
    guint32                    count;

    subsystem = get_string_param(handler, event_name, params, "subsystem");
    devtype   = get_string_param(handler, event_name, params, "devtype");

    udev = udev_new();
    if (udev == NULL)
        return FALSE;

    enumerate = udev_enumerate_new(udev);
    if (enumerate == NULL)
    {
        udev_unref(udev);
        return FALSE;
    }

    if (subsystem != NULL && subsystem[0] != '\0')
        udev_enumerate_add_match_subsystem(enumerate, subsystem);

    udev_enumerate_scan_devices(enumerate);
    devices = udev_enumerate_get_list_entry(enumerate);

    count = 0;

    if (result != NULL)
    {
        g_variant_builder_init(&arr, G_VARIANT_TYPE("aa{sv}"));

        udev_list_entry_foreach(entry, devices)
        {
            const gchar        *path;
            struct udev_device *dev;
            const gchar        *dev_devtype;
            GVariantBuilder     dev_builder;

            path = udev_list_entry_get_name(entry);
            dev  = udev_device_new_from_syspath(udev, path);
            if (dev == NULL)
                continue;

            /* Apply devtype filter if specified */
            if (devtype != NULL && devtype[0] != '\0')
            {
                dev_devtype = udev_device_get_devtype(dev);
                if (g_strcmp0(dev_devtype, devtype) != 0)
                {
                    udev_device_unref(dev);
                    continue;
                }
            }

            g_variant_builder_init(&dev_builder, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&dev_builder, "{sv}", "subsystem",
                pod_variant_new_string_lossy(udev_safe_str(udev_device_get_subsystem(dev))));
            g_variant_builder_add(&dev_builder, "{sv}", "devtype",
                pod_variant_new_string_lossy(udev_safe_str(udev_device_get_devtype(dev))));
            g_variant_builder_add(&dev_builder, "{sv}", "devnode",
                pod_variant_new_string_lossy(udev_safe_str(udev_device_get_devnode(dev))));
            g_variant_builder_add(&dev_builder, "{sv}", "devpath",
                pod_variant_new_string_lossy(udev_safe_str(udev_device_get_devpath(dev))));
            g_variant_builder_add(&dev_builder, "{sv}", "syspath",
                pod_variant_new_string_lossy(udev_safe_str(udev_device_get_syspath(dev))));
            g_variant_builder_add(&dev_builder, "{sv}", "driver",
                pod_variant_new_string_lossy(udev_safe_str(udev_device_get_driver(dev))));

            g_variant_builder_add(&arr, "a{sv}",
                                  &dev_builder);

            udev_device_unref(dev);
            count++;
        }

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "devices",
                              g_variant_builder_end(&arr));
        g_variant_builder_add(&rb, "{sv}", "count",
                              g_variant_new_uint32(count));
        *result = g_variant_builder_end(&rb);
    }
    else
    {
        /* Even without result, still iterate to validate */
        udev_list_entry_foreach(entry, devices)
        {
            count++;
        }
    }

    udev_enumerate_unref(enumerate);
    udev_unref(udev);
    return TRUE;
}

/* --- Handler: wait_for_device --- */

static gboolean
handle_wait_for_device(PodEventHandler  *handler,
                       const gchar      *event_name,
                       GVariant         *params,
                       GVariant        **result)
{
    const gchar            *subsystem;
    const gchar            *property;
    const gchar            *value;
    guint32                 timeout_ms;
    struct udev            *udev;
    struct udev_monitor    *mon;
    struct udev_device     *dev;
    int                     fd;
    GVariantBuilder         rb;
    gboolean                found;
    gint64                  start_time;
    gint64                  elapsed;

    subsystem  = get_string_param(handler, event_name, params, "subsystem");
    property   = get_string_param(handler, event_name, params, "property");
    value      = get_string_param(handler, event_name, params, "value");
    timeout_ms = get_uint32_param(handler, event_name, params, "timeout_ms", 0);

    if (subsystem == NULL || property == NULL || value == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "found",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "devpath",
                                  g_variant_new_string(""));
            g_variant_builder_add(&rb, "{sv}", "devnode",
                                  g_variant_new_string(""));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string("missing required parameters"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    /* First, check if a matching device already exists */
    udev = udev_new();
    if (udev == NULL)
        return FALSE;

    {
        struct udev_enumerate  *enumerate;
        struct udev_list_entry *devices;
        struct udev_list_entry *entry;

        enumerate = udev_enumerate_new(udev);
        udev_enumerate_add_match_subsystem(enumerate, subsystem);
        udev_enumerate_scan_devices(enumerate);
        devices = udev_enumerate_get_list_entry(enumerate);

        found = FALSE;
        udev_list_entry_foreach(entry, devices)
        {
            const gchar        *path;
            const gchar        *prop_val;

            path = udev_list_entry_get_name(entry);
            dev  = udev_device_new_from_syspath(udev, path);
            if (dev == NULL)
                continue;

            prop_val = udev_device_get_property_value(dev, property);
            if (g_strcmp0(prop_val, value) == 0)
            {
                if (result != NULL)
                {
                    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
                    g_variant_builder_add(&rb, "{sv}", "found",
                                          g_variant_new_boolean(TRUE));
                    g_variant_builder_add(&rb, "{sv}", "devpath",
                                          pod_variant_new_string_lossy(udev_safe_str(
                                              udev_device_get_devpath(dev))));
                    g_variant_builder_add(&rb, "{sv}", "devnode",
                                          pod_variant_new_string_lossy(udev_safe_str(
                                              udev_device_get_devnode(dev))));
                    g_variant_builder_add(&rb, "{sv}", "error",
                                          g_variant_new_string(""));
                    *result = g_variant_builder_end(&rb);
                }
                udev_device_unref(dev);
                udev_enumerate_unref(enumerate);
                udev_unref(udev);
                return TRUE;
            }
            udev_device_unref(dev);
        }
        udev_enumerate_unref(enumerate);
    }

    /* Device not found yet; monitor for new devices */
    mon = udev_monitor_new_from_netlink(udev, "udev");
    if (mon == NULL)
    {
        udev_unref(udev);
        return FALSE;
    }

    udev_monitor_filter_add_match_subsystem_devtype(mon, subsystem, NULL);
    udev_monitor_enable_receiving(mon);
    fd = udev_monitor_get_fd(mon);

    found = FALSE;
    start_time = g_get_monotonic_time();

    while (!found)
    {
        fd_set fds;
        struct timeval tv;
        int ret;
        gint64 remaining_us;

        /* Check timeout */
        if (timeout_ms > 0)
        {
            elapsed = (g_get_monotonic_time() - start_time) / 1000;
            if (elapsed >= (gint64)timeout_ms)
                break;
            remaining_us = ((gint64)timeout_ms - elapsed) * 1000;
        }
        else
        {
            /* Default timeout: 30 seconds to prevent infinite blocking */
            remaining_us = 30 * G_USEC_PER_SEC;
        }

        FD_ZERO(&fds);
        FD_SET(fd, &fds);
        tv.tv_sec  = remaining_us / G_USEC_PER_SEC;
        tv.tv_usec = remaining_us % G_USEC_PER_SEC;

        ret = select(fd + 1, &fds, NULL, NULL, &tv);
        if (ret <= 0)
            break;

        dev = udev_monitor_receive_device(mon);
        if (dev != NULL)
        {
            const gchar *prop_val;

            prop_val = udev_device_get_property_value(dev, property);
            if (g_strcmp0(prop_val, value) == 0)
            {
                found = TRUE;
                if (result != NULL)
                {
                    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
                    g_variant_builder_add(&rb, "{sv}", "found",
                                          g_variant_new_boolean(TRUE));
                    g_variant_builder_add(&rb, "{sv}", "devpath",
                                          pod_variant_new_string_lossy(udev_safe_str(
                                              udev_device_get_devpath(dev))));
                    g_variant_builder_add(&rb, "{sv}", "devnode",
                                          pod_variant_new_string_lossy(udev_safe_str(
                                              udev_device_get_devnode(dev))));
                    g_variant_builder_add(&rb, "{sv}", "error",
                                          g_variant_new_string(""));
                    *result = g_variant_builder_end(&rb);
                }
            }
            udev_device_unref(dev);
        }
    }

    if (!found && result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "found",
                              g_variant_new_boolean(FALSE));
        g_variant_builder_add(&rb, "{sv}", "devpath",
                              g_variant_new_string(""));
        g_variant_builder_add(&rb, "{sv}", "devnode",
                              g_variant_new_string(""));
        g_variant_builder_add(&rb, "{sv}", "error",
                              g_variant_new_string("timed out waiting for device"));
        *result = g_variant_builder_end(&rb);
    }

    udev_monitor_unref(mon);
    udev_unref(udev);
    return found;
}

/* --- PodEventHandler interface --- */

static gboolean
pod_udev_module_handle_event(PodEventHandler  *handler,
                             const gchar      *event_name,
                             GVariant         *event_data,
                             GVariant         *params,
                             GVariant        **result)
{
    (void)event_data;

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "trigger") == 0)
        return handle_trigger(handler, event_name, params, result);
    if (g_strcmp0(event_name, "get_property") == 0)
        return handle_get_property(handler, event_name, params, result);
    if (g_strcmp0(event_name, "get_device_info") == 0)
        return handle_get_device_info(handler, event_name, params, result);
    if (g_strcmp0(event_name, "list_devices") == 0)
        return handle_list_devices(handler, event_name, params, result);
    if (g_strcmp0(event_name, "wait_for_device") == 0)
        return handle_wait_for_device(handler, event_name, params, result);

    return FALSE;
}

static const gchar *const *
pod_udev_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

static const PodHandlerParamInfo *
pod_udev_module_get_handler_params(PodEventHandler *self,
                                   const gchar     *handler_name,
                                   guint           *n_params)
{
    (void)self;

    if (g_strcmp0(handler_name, "trigger") == 0)
    {
        *n_params = G_N_ELEMENTS(trigger_params);
        return trigger_params;
    }
    if (g_strcmp0(handler_name, "get_property") == 0)
    {
        *n_params = G_N_ELEMENTS(get_property_params);
        return get_property_params;
    }
    if (g_strcmp0(handler_name, "get_device_info") == 0)
    {
        *n_params = G_N_ELEMENTS(get_device_info_params);
        return get_device_info_params;
    }
    if (g_strcmp0(handler_name, "list_devices") == 0)
    {
        *n_params = G_N_ELEMENTS(list_devices_params);
        return list_devices_params;
    }
    if (g_strcmp0(handler_name, "wait_for_device") == 0)
    {
        *n_params = G_N_ELEMENTS(wait_for_device_params);
        return wait_for_device_params;
    }

    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_udev_module_get_handler_return_fields(PodEventHandler *handler,
                                          const gchar     *handler_name,
                                          guint           *n_fields)
{
    (void)handler;

    if (g_strcmp0(handler_name, "trigger") == 0)
    {
        *n_fields = G_N_ELEMENTS(trigger_return_fields);
        return trigger_return_fields;
    }
    if (g_strcmp0(handler_name, "get_property") == 0)
    {
        *n_fields = G_N_ELEMENTS(get_property_return_fields);
        return get_property_return_fields;
    }
    if (g_strcmp0(handler_name, "get_device_info") == 0)
    {
        *n_fields = G_N_ELEMENTS(get_device_info_return_fields);
        return get_device_info_return_fields;
    }
    if (g_strcmp0(handler_name, "list_devices") == 0)
    {
        *n_fields = G_N_ELEMENTS(list_devices_return_fields);
        return list_devices_return_fields;
    }
    if (g_strcmp0(handler_name, "wait_for_device") == 0)
    {
        *n_fields = G_N_ELEMENTS(wait_for_device_return_fields);
        return wait_for_device_return_fields;
    }

    *n_fields = 0;
    return NULL;
}

void
pod_udev_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_udev_module_handle_event;
    iface->get_supported_handlers    = pod_udev_module_get_supported_handlers;
    iface->get_handler_params        = pod_udev_module_get_handler_params;
    iface->get_handler_return_fields = pod_udev_module_get_handler_return_fields;
}
