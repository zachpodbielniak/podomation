/*
 * pod-gpio-module.c - GPIO handler and event source module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Dual-role module implementing both PodEventSource and PodEventHandler.
 *
 * As a source: monitors GPIO pin state changes via Linux sysfs, emitting
 * "OnHigh", "OnLow", and "OnChange" events.
 *
 * As a handler: processes "SetHigh", "SetLow", and "Toggle" events to
 * control GPIO pin state.
 *
 * Uses the Linux sysfs GPIO interface (/sys/class/gpio/) for portability.
 */

#include <podomation.h>

#include <gio/gio.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>

#include "pod-gpio-module.h"

/* ------------------------------------------------------------------ */
/* Constants                                                          */
/* ------------------------------------------------------------------ */

#define GPIO_SYSFS_BASE "/sys/class/gpio"
#define GPIO_POLL_INTERVAL_MS 100

/* ------------------------------------------------------------------ */
/* PodGpioModule instance                                             */
/* ------------------------------------------------------------------ */

struct _PodGpioModule
{
    PodModule  parent_instance;

    guint      pin;
    gboolean   exported;
    gboolean   monitoring;
    gboolean   last_value;
    GSource   *poll_source;
};

/* Supported source event names */
static const gchar *const supported_events[] = {
    "on_high",
    "on_low",
    "on_change",
    NULL
};

/* Supported handler names */
static const gchar *const supported_handlers[] = {
    "set_high",
    "set_low",
    "toggle",
    NULL
};

/* Forward declarations for interface init */
static void pod_gpio_module_event_source_init(PodEventSourceInterface *iface);
static void pod_gpio_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodGpioModule, pod_gpio_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_gpio_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_gpio_module_event_handler_init))

/* ------------------------------------------------------------------ */
/* sysfs helpers                                                      */
/* ------------------------------------------------------------------ */

/*
 * sysfs_write:
 * @path: sysfs file path
 * @value: string to write
 *
 * Writes a string value to a sysfs file.
 *
 * Returns: %TRUE on success
 */
static gboolean
sysfs_write(const gchar *path,
            const gchar *value)
{
    int   fd;
    int   ret;
    gsize len;

    fd = open(path, O_WRONLY);
    if (fd < 0)
    {
        g_warning("Gpio: failed to open %s for writing: %s",
                  path, g_strerror(errno));
        return FALSE;
    }

    len = strlen(value);
    ret = (int)write(fd, value, len);
    close(fd);

    if (ret < 0 || (gsize)ret != len)
    {
        g_warning("Gpio: failed to write '%s' to %s: %s",
                  value, path, g_strerror(errno));
        return FALSE;
    }

    return TRUE;
}

/*
 * sysfs_read_value:
 * @pin: GPIO pin number
 *
 * Reads the current value of a GPIO pin from sysfs.
 *
 * Returns: the pin value (0 or 1), or -1 on error
 */
static gint
sysfs_read_value(guint pin)
{
    gchar   path[256];
    gchar   buf[4];
    int     fd;
    int     ret;

    g_snprintf(path, sizeof(path),
               GPIO_SYSFS_BASE "/gpio%u/value", pin);

    fd = open(path, O_RDONLY);
    if (fd < 0)
    {
        g_warning("Gpio: failed to open %s: %s",
                  path, g_strerror(errno));
        return -1;
    }

    memset(buf, 0, sizeof(buf));
    ret = (int)read(fd, buf, sizeof(buf) - 1);
    close(fd);

    if (ret < 0)
    {
        g_warning("Gpio: failed to read %s: %s",
                  path, g_strerror(errno));
        return -1;
    }

    return (buf[0] == '1') ? 1 : 0;
}

/*
 * gpio_export:
 * @pin: GPIO pin number
 *
 * Exports a GPIO pin via sysfs so it becomes accessible.
 *
 * Returns: %TRUE on success
 */
static gboolean
gpio_export(guint pin)
{
    gchar path[256];
    gchar pin_str[16];

    /* Check if already exported */
    g_snprintf(path, sizeof(path),
               GPIO_SYSFS_BASE "/gpio%u", pin);
    if (g_file_test(path, G_FILE_TEST_IS_DIR))
        return TRUE;

    g_snprintf(pin_str, sizeof(pin_str), "%u", pin);
    g_snprintf(path, sizeof(path), GPIO_SYSFS_BASE "/export");

    return sysfs_write(path, pin_str);
}

/*
 * gpio_unexport:
 * @pin: GPIO pin number
 *
 * Unexports a GPIO pin via sysfs.
 *
 * Returns: %TRUE on success
 */
static gboolean
gpio_unexport(guint pin)
{
    gchar path[256];
    gchar pin_str[16];

    g_snprintf(path, sizeof(path),
               GPIO_SYSFS_BASE "/gpio%u", pin);
    if (!g_file_test(path, G_FILE_TEST_IS_DIR))
        return TRUE;

    g_snprintf(pin_str, sizeof(pin_str), "%u", pin);
    g_snprintf(path, sizeof(path), GPIO_SYSFS_BASE "/unexport");

    return sysfs_write(path, pin_str);
}

/*
 * gpio_set_direction:
 * @pin: GPIO pin number
 * @direction: "in" or "out"
 *
 * Sets the direction of a GPIO pin via sysfs.
 *
 * Returns: %TRUE on success
 */
static gboolean
gpio_set_direction(guint        pin,
                   const gchar *direction)
{
    gchar path[256];

    g_snprintf(path, sizeof(path),
               GPIO_SYSFS_BASE "/gpio%u/direction", pin);

    return sysfs_write(path, direction);
}

/*
 * gpio_set_value:
 * @pin: GPIO pin number
 * @value: 0 or 1
 *
 * Sets the value of a GPIO output pin.
 *
 * Returns: %TRUE on success
 */
static gboolean
gpio_set_value(guint    pin,
               gboolean value)
{
    gchar path[256];

    g_snprintf(path, sizeof(path),
               GPIO_SYSFS_BASE "/gpio%u/value", pin);

    return sysfs_write(path, value ? "1" : "0");
}

/* ------------------------------------------------------------------ */
/* Polling callback for event source                                  */
/* ------------------------------------------------------------------ */

static gboolean
gpio_poll_callback(gpointer user_data)
{
    PodGpioModule *self = POD_GPIO_MODULE(user_data);
    gint           current_value;
    gboolean       changed;

    if (!self->monitoring)
        return G_SOURCE_REMOVE;

    current_value = sysfs_read_value(self->pin);
    if (current_value < 0)
        return G_SOURCE_CONTINUE;

    changed = ((gboolean)current_value != self->last_value);

    if (changed)
    {
        GVariant    *event_data;
        const gchar *event_name;

        self->last_value = (gboolean)current_value;

        event_data = g_variant_new("(ub)", self->pin, (gboolean)current_value);

        /* Emit the specific event */
        event_name = current_value ? "on_high" : "on_low";
        g_signal_emit_by_name(self, "event-fired",
                              event_name, event_data);

        /* Also emit the generic on_change event */
        g_signal_emit_by_name(self, "event-fired",
                              "on_change", event_data);
    }

    return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_gpio_module_start(PodEventSource  *source,
                      GMainContext    *context,
                      GError         **error)
{
    PodGpioModule *self = POD_GPIO_MODULE(source);

    if (self->monitoring)
        return TRUE;

    /* Export the pin and set as input for monitoring */
    if (!gpio_export(self->pin))
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "Failed to export GPIO pin %u", self->pin);
        return FALSE;
    }
    self->exported = TRUE;

    if (!gpio_set_direction(self->pin, "in"))
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "Failed to set GPIO pin %u direction to input",
                    self->pin);
        return FALSE;
    }

    /* Read initial value */
    {
        gint val = sysfs_read_value(self->pin);
        self->last_value = (val > 0) ? TRUE : FALSE;
    }

    /* Start polling */
    self->poll_source = g_timeout_source_new(GPIO_POLL_INTERVAL_MS);
    g_source_set_callback(self->poll_source,
                          gpio_poll_callback, self, NULL);

    if (context != NULL)
        g_source_attach(self->poll_source, context);
    else
        g_source_attach(self->poll_source, g_main_context_default());

    self->monitoring = TRUE;
    g_message("Gpio: monitoring pin %u for state changes", self->pin);

    return TRUE;
}

static void
pod_gpio_module_stop(PodEventSource *source)
{
    PodGpioModule *self = POD_GPIO_MODULE(source);

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;

    if (self->poll_source != NULL)
    {
        g_source_destroy(self->poll_source);
        g_source_unref(self->poll_source);
        self->poll_source = NULL;
    }

    g_message("Gpio: stopped monitoring pin %u", self->pin);
}

static PodEventKind
pod_gpio_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_GPIO;
}

static const gchar *const *
pod_gpio_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static void
pod_gpio_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_gpio_module_start;
    iface->stop                 = pod_gpio_module_stop;
    iface->get_event_kind       = pod_gpio_module_get_event_kind;
    iface->get_supported_events = pod_gpio_module_get_supported_events;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_gpio_module_handle_event(PodEventHandler  *handler,
                             const gchar      *event_name,
                             GVariant         *event_data,
                             GVariant         *params,
                             GVariant        **result)
{
    PodGpioModule *self = POD_GPIO_MODULE(handler);
    guint          target_pin;

    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    /* Determine which pin to act on: use param if given, else default pin */
    target_pin = self->pin;
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
    {
        gsize n_children = g_variant_n_children(params);
        if (n_children > 0)
        {
            GVariant *v0 = g_variant_get_child_value(params, 0);
            if (g_variant_is_of_type(v0, G_VARIANT_TYPE_UINT32))
                target_pin = g_variant_get_uint32(v0);
            else if (g_variant_is_of_type(v0, G_VARIANT_TYPE_INT32))
                target_pin = (guint)g_variant_get_int32(v0);
            g_variant_unref(v0);
        }
    }

    /* Ensure the pin is exported and set as output for control */
    if (!gpio_export(target_pin))
    {
        g_warning("Gpio: failed to export pin %u for handler", target_pin);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    if (!gpio_set_direction(target_pin, "out"))
    {
        g_warning("Gpio: failed to set pin %u as output", target_pin);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    if (g_strcmp0(event_name, "set_high") == 0)
    {
        if (!gpio_set_value(target_pin, TRUE))
        {
            if (result != NULL)
                *result = NULL;
            return FALSE;
        }
        g_message("Gpio: pin %u set HIGH", target_pin);

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "pin",
                                  g_variant_new_uint32(target_pin));
            g_variant_builder_add(&rb, "{sv}", "state",
                                  g_variant_new_string("high"));
            g_variant_builder_add(&rb, "{sv}", "value",
                                  g_variant_new_uint32(1));
            *result = g_variant_builder_end(&rb);
        }
    }
    else if (g_strcmp0(event_name, "set_low") == 0)
    {
        if (!gpio_set_value(target_pin, FALSE))
        {
            if (result != NULL)
                *result = NULL;
            return FALSE;
        }
        g_message("Gpio: pin %u set LOW", target_pin);

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "pin",
                                  g_variant_new_uint32(target_pin));
            g_variant_builder_add(&rb, "{sv}", "state",
                                  g_variant_new_string("low"));
            g_variant_builder_add(&rb, "{sv}", "value",
                                  g_variant_new_uint32(0));
            *result = g_variant_builder_end(&rb);
        }
    }
    else if (g_strcmp0(event_name, "toggle") == 0)
    {
        gint current = sysfs_read_value(target_pin);
        gboolean new_value;

        if (current < 0)
        {
            if (result != NULL)
                *result = NULL;
            return FALSE;
        }

        new_value = (current == 0) ? TRUE : FALSE;
        if (!gpio_set_value(target_pin, new_value))
        {
            if (result != NULL)
                *result = NULL;
            return FALSE;
        }
        g_message("Gpio: pin %u toggled to %s",
                  target_pin, new_value ? "HIGH" : "LOW");

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "pin",
                                  g_variant_new_uint32(target_pin));
            g_variant_builder_add(&rb, "{sv}", "state",
                                  g_variant_new_string(new_value ? "high" : "low"));
            g_variant_builder_add(&rb, "{sv}", "value",
                                  g_variant_new_uint32(new_value ? 1 : 0));
            *result = g_variant_builder_end(&rb);
        }
    }
    else
    {
        g_warning("Gpio: unsupported handler event '%s'", event_name);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    return TRUE;
}

static const gchar *const *
pod_gpio_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static void
pod_gpio_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event          = pod_gpio_module_handle_event;
    iface->get_supported_handlers = pod_gpio_module_get_supported_handlers;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_gpio_module_get_name(PodModule *module)
{
    (void)module;
    return "gpio";
}

static const gchar *
pod_gpio_module_get_description(PodModule *module)
{
    (void)module;
    return "GPIO handler and event source via Linux sysfs interface";
}

static gboolean
pod_gpio_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_gpio_module_deactivate(PodModule *module)
{
    PodGpioModule *self = POD_GPIO_MODULE(module);

    /* Stop monitoring if active */
    if (self->monitoring)
    {
        pod_gpio_module_stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_gpio_module_configure(PodModule *module,
                          gpointer   config)
{
    PodConfig      *cfg;
    PodGpioConfig  *gpio_config;

    (void)module;

    if (config == NULL)
        return;

    cfg         = POD_CONFIG(config);
    gpio_config = &cfg->modules.gpio;
    (void)gpio_config;

    /*
     * The pin number is typically set at construction time or via
     * a property.  The PodGpioConfig currently only carries
     * enabled and chip_path; we acknowledge the config here for
     * forward compatibility.
     */
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

enum
{
    PROP_0,
    PROP_PIN,
    N_GPIO_PROPERTIES
};

static GParamSpec *gpio_properties[N_GPIO_PROPERTIES] = { NULL };

static void
pod_gpio_module_get_property(GObject    *object,
                             guint       prop_id,
                             GValue     *value,
                             GParamSpec *pspec)
{
    PodGpioModule *self = POD_GPIO_MODULE(object);

    switch (prop_id)
    {
    case PROP_PIN:
        g_value_set_uint(value, self->pin);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_gpio_module_set_property(GObject      *object,
                             guint         prop_id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
    PodGpioModule *self = POD_GPIO_MODULE(object);

    switch (prop_id)
    {
    case PROP_PIN:
        self->pin = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_gpio_module_dispose(GObject *object)
{
    PodGpioModule *self = POD_GPIO_MODULE(object);

    if (self->monitoring)
    {
        pod_gpio_module_stop(POD_EVENT_SOURCE(self));
    }

    G_OBJECT_CLASS(pod_gpio_module_parent_class)->dispose(object);
}

static void
pod_gpio_module_finalize(GObject *object)
{
    PodGpioModule *self = POD_GPIO_MODULE(object);

    if (self->exported)
    {
        gpio_unexport(self->pin);
        self->exported = FALSE;
    }

    G_OBJECT_CLASS(pod_gpio_module_parent_class)->finalize(object);
}

static void
pod_gpio_module_class_init(PodGpioModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_gpio_module_get_property;
    object_class->set_property = pod_gpio_module_set_property;
    object_class->dispose      = pod_gpio_module_dispose;
    object_class->finalize     = pod_gpio_module_finalize;

    module_class->get_name        = pod_gpio_module_get_name;
    module_class->get_description = pod_gpio_module_get_description;
    module_class->activate        = pod_gpio_module_activate;
    module_class->deactivate      = pod_gpio_module_deactivate;
    module_class->configure       = pod_gpio_module_configure;

    /**
     * PodGpioModule:pin:
     *
     * The GPIO pin number this module operates on.
     */
    gpio_properties[PROP_PIN] =
        g_param_spec_uint("pin",
                          "Pin",
                          "GPIO pin number",
                          0, G_MAXUINT, 0,
                          G_PARAM_READWRITE |
                          G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class,
                                      N_GPIO_PROPERTIES,
                                      gpio_properties);

    /*
     * "event-fired" signal is already registered by the PodEventSource
     * interface — no need to re-register here.
     */
}

static void
pod_gpio_module_init(PodGpioModule *self)
{
    self->pin         = 0;
    self->exported    = FALSE;
    self->monitoring  = FALSE;
    self->last_value  = FALSE;
    self->poll_source = NULL;
}

/* ------------------------------------------------------------------ */
/* Module entry point                                                 */
/* ------------------------------------------------------------------ */

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_GPIO_MODULE;
}
