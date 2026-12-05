/*
 * pod-gpio-handler.c - GPIO PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Handles "set_high", "set_low", and "toggle" events to control
 * GPIO pin output state via Linux sysfs.
 */

#include <podomation.h>
#include <string.h>

#include "pod-gpio-private.h"

static const gchar *const supported_handlers[] = {
    "set_high",
    "set_low",
    "toggle",
    NULL
};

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

    if (g_strcmp0(event_name, "set_high") != 0 &&
        g_strcmp0(event_name, "set_low") != 0 &&
        g_strcmp0(event_name, "toggle") != 0)
    {
        g_warning("Gpio: unsupported handler event '%s'", event_name);
        if (result != NULL) *result = NULL;
        return FALSE;
    }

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

    if (!gpio_export(target_pin))
    {
        g_warning("Gpio: failed to export pin %u for handler", target_pin);
        if (result != NULL) *result = NULL;
        return FALSE;
    }

    if (!gpio_set_direction(target_pin, "out"))
    {
        g_warning("Gpio: failed to set pin %u as output", target_pin);
        if (result != NULL) *result = NULL;
        return FALSE;
    }

    if (g_strcmp0(event_name, "set_high") == 0)
    {
        if (!gpio_set_value(target_pin, TRUE))
        {
            if (result != NULL) *result = NULL;
            return FALSE;
        }
        g_message("Gpio: pin %u set HIGH", target_pin);

        if (result != NULL)
        {
            GVariantBuilder rb;
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "pin",   g_variant_new_uint32(target_pin));
            g_variant_builder_add(&rb, "{sv}", "state", g_variant_new_string("high"));
            g_variant_builder_add(&rb, "{sv}", "value", g_variant_new_uint32(1));
            *result = g_variant_builder_end(&rb);
        }
    }
    else if (g_strcmp0(event_name, "set_low") == 0)
    {
        if (!gpio_set_value(target_pin, FALSE))
        {
            if (result != NULL) *result = NULL;
            return FALSE;
        }
        g_message("Gpio: pin %u set LOW", target_pin);

        if (result != NULL)
        {
            GVariantBuilder rb;
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "pin",   g_variant_new_uint32(target_pin));
            g_variant_builder_add(&rb, "{sv}", "state", g_variant_new_string("low"));
            g_variant_builder_add(&rb, "{sv}", "value", g_variant_new_uint32(0));
            *result = g_variant_builder_end(&rb);
        }
    }
    else if (g_strcmp0(event_name, "toggle") == 0)
    {
        gint     current   = sysfs_read_value(target_pin);
        gboolean new_value;

        if (current < 0)
        {
            if (result != NULL) *result = NULL;
            return FALSE;
        }

        new_value = (current == 0) ? TRUE : FALSE;
        if (!gpio_set_value(target_pin, new_value))
        {
            if (result != NULL) *result = NULL;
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
                                  pod_variant_new_string_lossy(new_value ? "high" : "low"));
            g_variant_builder_add(&rb, "{sv}", "value",
                                  g_variant_new_uint32(new_value ? 1 : 0));
            *result = g_variant_builder_end(&rb);
        }
    }

    return TRUE;
}

static const gchar *const *
pod_gpio_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_gpio_module_get_handler_params(PodEventHandler  *self,
                                    const gchar      *handler_name,
                                    guint            *n_params)
{
	static const PodHandlerParamInfo pin_params[] = {
		{ "pin", "integer", "GPIO pin number (overrides module default)", FALSE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "set_high") == 0 ||
	    g_strcmp0(handler_name, "set_low") == 0 ||
	    g_strcmp0(handler_name, "toggle") == 0)
	{
		*n_params = G_N_ELEMENTS(pin_params);
		return pin_params;
	}

	*n_params = 0;
	return NULL;
}

void
pod_gpio_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_gpio_module_handle_event;
    iface->get_supported_handlers = pod_gpio_module_get_supported_handlers;
    iface->get_handler_params     = pod_gpio_module_get_handler_params;
}
