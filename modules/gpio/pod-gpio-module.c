/*
 * pod-gpio-module.c - GPIO module: shared sysfs helpers and GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file contains:
 *   - sysfs helper functions used by both source and handler
 *   - GObject type registration, properties, lifecycle
 *   - PodModule virtual method overrides
 *
 * Event source logic: pod-gpio-source.c
 * Event handler logic: pod-gpio-handler.c
 */

#include <podomation.h>
#include <stdio.h>
#include <string.h>

#include "pod-gpio-private.h"

/* ------------------------------------------------------------------ */
/* sysfs helpers                                                      */
/* ------------------------------------------------------------------ */

gboolean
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

gint
sysfs_read_value(guint pin)
{
    gchar buf[4];
    gchar path[256];
    int   fd;
    int   ret;

    g_snprintf(path, sizeof(path), GPIO_SYSFS_BASE "/gpio%u/value", pin);

    fd = open(path, O_RDONLY);
    if (fd < 0)
    {
        g_warning("Gpio: failed to open %s: %s", path, g_strerror(errno));
        return -1;
    }

    memset(buf, 0, sizeof(buf));
    ret = (int)read(fd, buf, sizeof(buf) - 1);
    close(fd);

    if (ret < 0)
    {
        g_warning("Gpio: failed to read %s: %s", path, g_strerror(errno));
        return -1;
    }

    return (buf[0] == '1') ? 1 : 0;
}

gboolean
gpio_export(guint pin)
{
    gchar path[256];
    gchar pin_str[16];

    g_snprintf(path, sizeof(path), GPIO_SYSFS_BASE "/gpio%u", pin);
    if (g_file_test(path, G_FILE_TEST_IS_DIR))
        return TRUE;

    g_snprintf(pin_str, sizeof(pin_str), "%u", pin);
    g_snprintf(path, sizeof(path), GPIO_SYSFS_BASE "/export");
    return sysfs_write(path, pin_str);
}

gboolean
gpio_unexport(guint pin)
{
    gchar path[256];
    gchar pin_str[16];

    g_snprintf(path, sizeof(path), GPIO_SYSFS_BASE "/gpio%u", pin);
    if (!g_file_test(path, G_FILE_TEST_IS_DIR))
        return TRUE;

    g_snprintf(pin_str, sizeof(pin_str), "%u", pin);
    g_snprintf(path, sizeof(path), GPIO_SYSFS_BASE "/unexport");
    return sysfs_write(path, pin_str);
}

gboolean
gpio_set_direction(guint        pin,
                   const gchar *direction)
{
    gchar path[256];

    g_snprintf(path, sizeof(path),
               GPIO_SYSFS_BASE "/gpio%u/direction", pin);
    return sysfs_write(path, direction);
}

gboolean
gpio_set_value(guint    pin,
               gboolean value)
{
    gchar path[256];

    g_snprintf(path, sizeof(path), GPIO_SYSFS_BASE "/gpio%u/value", pin);
    return sysfs_write(path, value ? "1" : "0");
}

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodGpioModule, pod_gpio_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_gpio_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_gpio_module_event_handler_init))

enum
{
    PROP_0,
    PROP_PIN,
    N_GPIO_PROPERTIES
};

static GParamSpec *gpio_properties[N_GPIO_PROPERTIES] = { NULL };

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

static const gchar *
pod_gpio_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  gpio:\n"
        "    enabled: false\n"
        "    chip_path: \"/dev/gpiochip0\"\n";
}

static const gchar *
pod_gpio_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  gpio:\n"
        "    enabled: false\n"
        "    chip_path: \"/dev/gpiochip0\"   # GPIO chip device path\n"
        "\n"
        "  DSL:\n"
        "    gpio->config(pin: 17);\n"
        "    gpio->config_from_file(\"/etc/podomation/gpio.yaml\");\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new(pin)\n"
        "    pin (integer, required): GPIO pin THIS pod drives\n"
        "\n"
        "  One pod per pin -- each owns its own:\n"
        "    pod button = gpio->new(17);\n"
        "    pod led    = gpio->new(27);\n"
        "\n"
        "EVENTS (source)\n"
        "  on_high           GPIO pin went high\n"
        "    Data: pin (uint), value (boolean)\n"
        "\n"
        "  on_low            GPIO pin went low\n"
        "    Data: pin (uint), value (boolean)\n"
        "\n"
        "  on_change         GPIO pin value changed (either direction)\n"
        "    Data: pin (uint), value (boolean)\n"
        "\n"
        "HANDLERS\n"
        "  set_high          Set a GPIO pin high\n"
        "    Params: pin (uint, optional — uses configured pin if omitted)\n"
        "\n"
        "  set_low           Set a GPIO pin low\n"
        "    Params: pin (uint, optional — uses configured pin if omitted)\n"
        "\n"
        "  toggle            Toggle a GPIO pin\n"
        "    Params: pin (uint, optional — uses configured pin if omitted)\n"
        "\n"
        "EXAMPLES\n"
        "  # Toggle an LED when a button is pressed\n"
        "  pod button = gpio->new(17);\n"
        "  button->on_high => gpio->toggle(27);\n"
        "\n"
        "  # Log all GPIO changes\n"
        "  button->on_change => log->write_info(\"pin {pin} changed\");\n"
        "\n"
        "  # Blink LED on a timer\n"
        "  pod blink = timer_event->new(1000);\n"
        "  blink->on_tick => gpio->toggle(27);\n"
        "\n"
        "NOTES\n"
        "  - Uses the Linux sysfs GPIO interface for pin access.\n"
        "  - Pins must be exported before use; the module handles this.\n"
        "  - on_change fires for both rising and falling edges.\n"
        "  - on_high and on_low fire only for the respective edge.\n";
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

    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_gpio_module_configure(PodModule *module,
                          gpointer   config)
{
    (void)module;
    (void)config;
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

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
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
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

/* --- Constructor instance creation --- */

static const PodConstructorParamInfo gpio_constructor_params[] = {
    {
        "pin",
        "integer",
        "GPIO pin number THIS pod drives. Each gpio pod owns its own pin.",
        TRUE
    }
};

static const PodConstructorParamInfo *
pod_gpio_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(gpio_constructor_params);
    return gpio_constructor_params;
}

/*
 * Without this the base class default discarded the pin number, so every
 * gpio pod fell back to pin 0 no matter what gpio->new(17) said.
 */
static PodModule *
pod_gpio_module_create_instance(PodModule   *self,
                                const gchar *constructor_name,
                                GPtrArray   *constructor_args)
{
    guint pin = 0;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
    {
        const gchar *arg = g_ptr_array_index(constructor_args, 0);

        if (arg != NULL && arg[0] != '\0')
            pin = (guint)g_ascii_strtoull(arg, NULL, 10);
        else
            g_warning("gpio: pod created with no pin; use gpio->new(17)");
    }
    else
    {
        g_warning("gpio: pod created with no pin; use gpio->new(17)");
    }

    /* "pin" is construct-only, so it must be set at construction. */
    return POD_MODULE(g_object_new(POD_TYPE_GPIO_MODULE, "pin", pin, NULL));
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
    module_class->get_description    = pod_gpio_module_get_description;
    module_class->get_config_example = pod_gpio_module_get_config_example;
    module_class->get_help           = pod_gpio_module_get_help;
    module_class->activate           = pod_gpio_module_activate;
    module_class->deactivate      = pod_gpio_module_deactivate;
    module_class->configure       = pod_gpio_module_configure;
    module_class->create_instance = pod_gpio_module_create_instance;
    module_class->get_constructor_params =
        pod_gpio_module_get_constructor_params;

    gpio_properties[PROP_PIN] =
        g_param_spec_uint("pin", "Pin", "GPIO pin number",
                          0, G_MAXUINT, 0,
                          G_PARAM_READWRITE |
                          G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class,
                                      N_GPIO_PROPERTIES,
                                      gpio_properties);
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

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_GPIO_MODULE;
}
