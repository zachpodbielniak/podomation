/*
 * pod-gpio-source.c - GPIO PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Monitors a GPIO pin via Linux sysfs, emitting "on_high", "on_low",
 * and "on_change" events when the pin state changes.
 */

#include <podomation.h>
#include <string.h>

#include "pod-gpio-private.h"

static const gchar *const supported_events[] = {
    "on_high",
    "on_low",
    "on_change",
    NULL
};

/* --- Polling callback --- */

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

        event_data = g_variant_ref_sink(
            g_variant_new("(ub)", self->pin, (gboolean)current_value));

        event_name = current_value ? "on_high" : "on_low";
        g_signal_emit_by_name(self, "event-fired", event_name, event_data);
        g_signal_emit_by_name(self, "event-fired", "on_change",  event_data);
        g_variant_unref(event_data);
    }

    return G_SOURCE_CONTINUE;
}

/* --- PodEventSource interface --- */

static gboolean
pod_gpio_module_start(PodEventSource  *source,
                      GMainContext    *context,
                      GError         **error)
{
    PodGpioModule *self = POD_GPIO_MODULE(source);
    gint val;

    if (self->monitoring)
        return TRUE;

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
                    "Failed to set GPIO pin %u direction to input", self->pin);
        return FALSE;
    }

    val = sysfs_read_value(self->pin);
    self->last_value = (val > 0) ? TRUE : FALSE;

    self->poll_source = g_timeout_source_new(GPIO_POLL_INTERVAL_MS);
    g_source_set_callback(self->poll_source, gpio_poll_callback, self, NULL);
    g_source_attach(self->poll_source,
                    context != NULL ? context : g_main_context_default());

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

void
pod_gpio_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_gpio_module_start;
    iface->stop                 = pod_gpio_module_stop;
    iface->get_event_kind       = pod_gpio_module_get_event_kind;
    iface->get_supported_events = pod_gpio_module_get_supported_events;
}
