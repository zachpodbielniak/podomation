/*
 * pod-timer-module.c - Timer event source module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>

#include "pod-timer-module.h"

/**
 * SECTION:pod-timer-module
 * @title: PodTimerModule
 * @short_description: Periodic timer event source
 *
 * #PodTimerModule is an event source that fires an "on_tick" event
 * at a configurable interval. It uses g_timeout_add() to schedule
 * periodic callbacks on the GLib main loop.
 */

struct _PodTimerModule
{
    PodModule parent_instance;

    guint interval_ms;
    GSource *source;
};

static void pod_timer_module_event_source_init(PodEventSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodTimerModule, pod_timer_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_timer_module_event_source_init))

enum
{
    PROP_0,
    PROP_INTERVAL_MS,
    N_PROPERTIES
};

static GParamSpec *timer_properties[N_PROPERTIES] = { NULL };

static const gchar *supported_events[] = { "on_tick", NULL };

/* --- Timer callback --- */

static gboolean
pod_timer_module_tick(gpointer user_data)
{
    PodTimerModule *self = POD_TIMER_MODULE(user_data);

    g_signal_emit_by_name(self, "event-fired", "on_tick", NULL);

    return G_SOURCE_CONTINUE;
}

/* --- PodEventSource interface --- */

static gboolean
pod_timer_module_start(PodEventSource  *source,
                       GMainContext    *context,
                       GError         **error)
{
    PodTimerModule *self = POD_TIMER_MODULE(source);

    (void)error;

    if (self->source != NULL)
        return TRUE;

    /*
     * The GSource is held, not its id. g_source_attach() returns an id
     * scoped to @context, and g_source_remove() searches the default
     * one -- so under an embedded engine the stop below found nothing,
     * the timer kept firing, and whatever held the same small integer
     * in the default context was destroyed instead.
     */
    self->source = pod_timeout_source_attach(context, self->interval_ms,
                                             pod_timer_module_tick, self);

    return TRUE;
}

static void
pod_timer_module_stop(PodEventSource *source)
{
    PodTimerModule *self = POD_TIMER_MODULE(source);

    pod_source_clear(&self->source);
}

static PodEventKind
pod_timer_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_TIMER;
}

static const gchar *const *
pod_timer_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static void
pod_timer_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_timer_module_start;
    iface->stop                 = pod_timer_module_stop;
    iface->get_event_kind       = pod_timer_module_get_event_kind;
    iface->get_supported_events = pod_timer_module_get_supported_events;
}

/* --- PodModule overrides --- */

static const gchar *
pod_timer_module_get_name(PodModule *module)
{
    (void)module;
    return "timer";
}

static const gchar *
pod_timer_module_get_description(PodModule *module)
{
    (void)module;
    return "Periodic timer event source";
}

static const gchar *
pod_timer_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  timer:\n"
        "    enabled: true\n";
}

static const gchar *
pod_timer_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  timer:\n"
        "    enabled: true\n"
        "\n"
        "  DSL:\n"
        "    timer->config(interval_ms: 5000);\n"
        "    timer->config_from_file(\"/etc/podomation/timer.yaml\");\n"
        "\n"
        "  No module-level configuration. The interval is set per-pod via\n"
        "  the DSL constructor argument.\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([interval_ms])    Create a periodic timer event source\n"
        "    interval_ms (integer, optional): Tick interval in milliseconds. Default: 1000\n"
        "\n"
        "EVENTS (source)\n"
        "  on_tick           Fired periodically at the configured interval\n"
        "    Data: (none)\n"
        "\n"
        "EXAMPLES\n"
        "  # Log a heartbeat every 10 seconds\n"
        "  pod heartbeat = timer_event->new(10000);\n"
        "  heartbeat->on_tick => log->write_info(\"heartbeat\");\n"
        "\n"
        "  # Pulse: a visible dot every 5 seconds\n"
        "  pod pulse = timer_event->new(5000);\n"
        "  pulse->on_tick => print->string(\".\");\n"
        "\n"
        "  # Health check every 30 seconds with result capture\n"
        "  pod healthcheck = timer_event->new(30000);\n"
        "  res health := healthcheck->on_tick => network->http_get(\"https://example.com/health\");\n"
        "\n"
        "NOTES\n"
        "  - The constructor argument is the interval in milliseconds.\n"
        "  - Default interval is 1000 ms (1 second) if not specified.\n"
        "  - Uses GLib main loop timeout sources; accuracy depends on\n"
        "    main loop load.\n";
}

static gboolean
pod_timer_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_timer_module_deactivate(PodModule *module)
{
    pod_timer_module_stop(POD_EVENT_SOURCE(module));
}

static void
pod_timer_module_configure_impl(PodModule *module,
                                gpointer   config)
{
    PodConfig      *cfg;
    PodTimerConfig *tc;

    if (config == NULL)
        return;

    cfg = POD_CONFIG(config);
    tc  = &cfg->modules.timer;
    (void)tc; /* enabled flag is handled by the module manager */
    (void)module;
}

static PodModule *
pod_timer_module_create_instance(PodModule   *self,
                                 const gchar *constructor_name,
                                 GPtrArray   *constructor_args)
{
    guint interval_ms = 1000;

    (void)self;
    (void)constructor_name; /* always "new" */

    if (constructor_args != NULL && constructor_args->len > 0)
    {
        const gchar *arg = g_ptr_array_index(constructor_args, 0);
        guint64 val = g_ascii_strtoull(arg, NULL, 10);

        if (val > 0 && val <= G_MAXUINT)
            interval_ms = (guint)val;
    }

    return POD_MODULE(pod_timer_module_new(interval_ms));
}

/* --- Constructor parameter introspection --- */

static const PodConstructorParamInfo timer_constructor_params[] = {
    {
        "interval_ms",
        "integer",
        "Tick interval in milliseconds. Default: 1000.",
        FALSE  /* optional */
    }
};

static const PodConstructorParamInfo *
pod_timer_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(timer_constructor_params);
    return timer_constructor_params;
}

/* --- GObject overrides --- */

static void
pod_timer_module_get_property(GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
    PodTimerModule *self = POD_TIMER_MODULE(object);

    switch (prop_id)
    {
    case PROP_INTERVAL_MS:
        g_value_set_uint(value, self->interval_ms);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_timer_module_set_property(GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
    PodTimerModule *self = POD_TIMER_MODULE(object);

    switch (prop_id)
    {
    case PROP_INTERVAL_MS:
        self->interval_ms = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_timer_module_dispose(GObject *object)
{
    PodTimerModule *self = POD_TIMER_MODULE(object);

    pod_source_clear(&self->source);

    G_OBJECT_CLASS(pod_timer_module_parent_class)->dispose(object);
}

/* --- Class and instance init --- */

static void
pod_timer_module_class_init(PodTimerModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_timer_module_get_property;
    object_class->set_property = pod_timer_module_set_property;
    object_class->dispose      = pod_timer_module_dispose;

    module_class->get_name           = pod_timer_module_get_name;
    module_class->get_description    = pod_timer_module_get_description;
    module_class->get_config_example = pod_timer_module_get_config_example;
    module_class->get_help           = pod_timer_module_get_help;
    module_class->activate           = pod_timer_module_activate;
    module_class->deactivate       = pod_timer_module_deactivate;
    module_class->configure               = pod_timer_module_configure_impl;
    module_class->create_instance         = pod_timer_module_create_instance;
    module_class->get_constructor_params  = pod_timer_module_get_constructor_params;

    /**
     * PodTimerModule:interval-ms:
     *
     * The timer interval in milliseconds.
     */
    timer_properties[PROP_INTERVAL_MS] =
        g_param_spec_uint("interval-ms",
                          "Interval",
                          "Timer interval in milliseconds",
                          1, G_MAXUINT, 1000,
                          G_PARAM_READWRITE |
                          G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      timer_properties);
}

static void
pod_timer_module_init(PodTimerModule *self)
{
    self->interval_ms = 1000;
    self->source      = NULL;
}

/* --- Public API --- */

PodTimerModule *
pod_timer_module_new(guint interval_ms)
{
    return g_object_new(POD_TYPE_TIMER_MODULE,
                        "interval-ms", interval_ms,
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
    return POD_TYPE_TIMER_MODULE;
}
