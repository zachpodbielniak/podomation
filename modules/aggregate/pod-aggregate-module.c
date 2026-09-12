/*
 * pod-aggregate-module.c - Aggregate module GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file contains only type registration, GObject overrides, and
 * PodModule overrides. The PodEventSource implementation is in
 * pod-aggregate-source.c and the PodEventHandler implementation is in
 * pod-aggregate-handler.c.
 */

#include <podomation.h>

#include "pod-aggregate-private.h"

G_DEFINE_FINAL_TYPE_WITH_CODE(PodAggregateModule, pod_aggregate_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_aggregate_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_aggregate_module_event_handler_init))

/* ------------------------------------------------------------------ */
/* Debounce timer cleanup helper                                      */
/* ------------------------------------------------------------------ */

static void
debounce_timer_destroy(gpointer data)
{
    GSource *timer = data;

    if (timer != NULL)
    {
        g_source_destroy(timer);
        g_source_unref(timer);
    }
}

/* ------------------------------------------------------------------ */
/* PodModule overrides                                                */
/* ------------------------------------------------------------------ */

static const gchar *
pod_aggregate_module_get_name(PodModule *module)
{
    (void)module;
    return "aggregate";
}

static const gchar *
pod_aggregate_module_get_description(PodModule *module)
{
    (void)module;
    return "Event buffering and debounce handler";
}

static const gchar *
pod_aggregate_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  aggregate:\n"
        "    enabled: true\n"
        "    default_window_ms: 5000\n"
        "    default_max_events: 100\n";
}

static const gchar *
pod_aggregate_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  aggregate:\n"
        "    enabled: true\n"
        "    default_window_ms: 5000      # Default aggregation window\n"
        "    default_max_events: 100      # Default max events per buffer\n"
        "\n"
        "EVENTS (source)\n"
        "  on_flush         Buffered events flushed after window expires\n"
        "    Data: key (string), count (int), events (array of original event data)\n"
        "\n"
        "HANDLERS\n"
        "  buffer           Buffer an event under a key with a time window\n"
        "    Params: key (string, required), window_ms (int, required),\n"
        "            max_events (int, optional)\n"
        "\n"
        "  flush            Force-flush all buffered events for a key\n"
        "    Params: key (string, required)\n"
        "\n"
        "  debounce         Debounce events: only fire after silence for window_ms\n"
        "    Params: key (string, required), window_ms (int, required)\n"
        "\n"
        "EXAMPLES\n"
        "  # Buffer file changes and process in batches\n"
        "  pod file_watch = inotify_event->new(\"/var/www/html\");\n"
        "  file_watch->on_create => aggregate->buffer(\"file_changes\");\n"
        "  file_watch->on_modify => aggregate->buffer(\"file_changes\");\n"
        "  pod agg = aggregate;\n"
        "  agg->on_flush => log->write_info(\"batch ready: {count} events for key={key}\");\n"
        "\n"
        "  # Debounce config file changes before reloading\n"
        "  pod config_watch = inotify_event->new(\"/etc/myapp\");\n"
        "  config_watch->on_modify => aggregate->debounce(\"config_reload\");\n"
        "\n"
        "NOTES\n"
        "  - The buffer handler collects events and flushes them as a batch\n"
        "    when the time window expires or max_events is reached.\n"
        "  - The debounce handler resets the timer on each new event,\n"
        "    only firing after no events arrive for window_ms.\n"
        "  - Each key maintains its own independent buffer/timer.\n";
}

static gboolean
pod_aggregate_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_aggregate_module_deactivate(PodModule *module)
{
    PodEventSourceInterface *iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(module));
    if (iface->stop != NULL)
        iface->stop(POD_EVENT_SOURCE(module));
}

static void
pod_aggregate_module_configure_impl(PodModule *module,
                                    gpointer   config)
{
    PodAggregateModule *self;
    PodConfig          *cfg;
    PodAggregateConfig *ac;

    if (config == NULL)
        return;

    self = POD_AGGREGATE_MODULE(module);
    cfg  = POD_CONFIG(config);
    ac   = &cfg->modules.aggregate;

    if (ac->default_window_ms > 0)
        self->default_window_ms = ac->default_window_ms;

    if (ac->default_max_events > 0)
        self->default_max_events = ac->default_max_events;
}

/* ------------------------------------------------------------------ */
/* GObject overrides                                                  */
/* ------------------------------------------------------------------ */

static void
pod_aggregate_module_dispose(GObject *object)
{
    PodAggregateModule *self = POD_AGGREGATE_MODULE(object);

    g_clear_pointer(&self->debounce_timers, g_hash_table_unref);
    g_clear_pointer(&self->buffers, g_hash_table_unref);

    G_OBJECT_CLASS(pod_aggregate_module_parent_class)->dispose(object);
}

/* ------------------------------------------------------------------ */
/* Class and instance init                                            */
/* ------------------------------------------------------------------ */

static void
pod_aggregate_module_class_init(PodAggregateModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->dispose = pod_aggregate_module_dispose;

    module_class->get_name           = pod_aggregate_module_get_name;
    module_class->get_description    = pod_aggregate_module_get_description;
    module_class->get_config_example = pod_aggregate_module_get_config_example;
    module_class->get_help        = pod_aggregate_module_get_help;
    module_class->activate        = pod_aggregate_module_activate;
    module_class->deactivate      = pod_aggregate_module_deactivate;
    module_class->configure       = pod_aggregate_module_configure_impl;
}

static void
pod_aggregate_module_init(PodAggregateModule *self)
{
    self->buffers          = g_hash_table_new_full(g_str_hash, g_str_equal,
                                                    g_free, aggregate_buffer_free);
    self->debounce_timers  = g_hash_table_new_full(g_str_hash, g_str_equal,
                                                    g_free, debounce_timer_destroy);
    self->default_window_ms  = 1000;
    self->default_max_events = 100;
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
    return POD_TYPE_AGGREGATE_MODULE;
}
