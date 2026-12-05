/*
 * pod-engine-event-module.c - Engine lifecycle and signal event module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>

#include <glib-unix.h>
#include <stdio.h>
#include <string.h>

#include "pod-engine-event-module.h"

/**
 * SECTION:pod-engine-event-module
 * @title: PodEngineEventModule
 * @short_description: Engine lifecycle and process signal events
 *
 * #PodEngineEventModule is a triple-interface module that provides:
 *
 * - **Event source**: fires on_startup, on_shutdown, on_sigusr1,
 *   on_sigusr2, on_sighup
 * - **Event handler**: set_log_level, set_log_file, set_shutdown_timeout,
 *   reload_config
 * - **Lifecycle hook**: triggers on_shutdown via on_engine_stop callback
 */

struct _PodEngineEventModule
{
    PodModule parent_instance;

    GSource   *startup_idle_source;
    GSource   *sigusr1_source;
    GSource   *sigusr2_source;
    GSource   *sighup_source;

    /* Handler state */
    GLogLevelFlags log_threshold;
    guint          log_handler_id;
    FILE          *log_file;
    gchar         *log_file_path;
};

static void engine_event_source_iface_init  (PodEventSourceInterface  *iface);
static void engine_event_handler_iface_init (PodEventHandlerInterface *iface);
static void engine_event_lifecycle_iface_init(PodLifecycleHookInterface *iface);

/*
 * Static list of active per-pod instances. The prototype doesn't get
 * event-fired signals connected — only instances do. When the prototype's
 * on_engine_stop lifecycle hook fires, it forwards to all instances.
 */
static GPtrArray *active_instances = NULL;

G_DEFINE_FINAL_TYPE_WITH_CODE(PodEngineEventModule, pod_engine_event_module,
    POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          engine_event_source_iface_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          engine_event_handler_iface_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_LIFECYCLE_HOOK,
                          engine_event_lifecycle_iface_init))

static const gchar *source_events[] = {
    "on_startup", "on_shutdown",
    "on_sigusr1", "on_sigusr2", "on_sighup",
    NULL
};

static const gchar *handler_events[] = {
    "set_log_level", "get_log_level",
    "set_log_file", "set_shutdown_timeout", "reload_config",
    NULL
};

/* ------------------------------------------------------------------ */
/* Log level helpers                                                   */
/* ------------------------------------------------------------------ */

static GLogLevelFlags
parse_log_level(const gchar *level_str)
{
    if (g_strcmp0(level_str, "debug") == 0)
        return G_LOG_LEVEL_DEBUG;
    if (g_strcmp0(level_str, "info") == 0)
        return G_LOG_LEVEL_INFO;
    if (g_strcmp0(level_str, "warning") == 0)
        return G_LOG_LEVEL_WARNING;
    if (g_strcmp0(level_str, "error") == 0)
        return G_LOG_LEVEL_ERROR | G_LOG_LEVEL_CRITICAL;

    return G_LOG_LEVEL_INFO;
}

static const gchar *
log_level_to_string(GLogLevelFlags flags)
{
    if (flags & G_LOG_LEVEL_DEBUG)
        return "debug";
    if (flags & G_LOG_LEVEL_INFO)
        return "info";
    if (flags & G_LOG_LEVEL_WARNING)
        return "warning";
    if (flags & (G_LOG_LEVEL_ERROR | G_LOG_LEVEL_CRITICAL))
        return "error";

    return "info";
}

/*
 * A signal source on the context the module was handed.
 *
 * g_unix_signal_add() is one more of GLib's convenience functions that
 * attaches to the global default whatever the thread-default is, so it
 * cannot be used by a module that may be running inside an embedded
 * engine.
 */
static GSource *
engine_signal_source(GMainContext *context,
                     gint          signum,
                     GSourceFunc   func,
                     gpointer      data)
{
    GSource *source;

    source = g_unix_signal_source_new(signum);
    g_source_set_callback(source, func, data, NULL);

    return pod_source_attach(source, context);
}

/* ------------------------------------------------------------------ */
/* Event source callbacks                                              */
/* ------------------------------------------------------------------ */

static gboolean
fire_startup_cb(gpointer user_data)
{
    PodEngineEventModule *self = POD_ENGINE_EVENT_MODULE(user_data);

    g_signal_emit_by_name(self, "event-fired", "on_startup", NULL);

    /*
     * The one-shot destroys itself by returning G_SOURCE_REMOVE; this
     * only drops the reference pod_idle_source_attach() left us. Safe
     * from inside the source's own callback -- the context holds its
     * own reference for the dispatch.
     */
    pod_source_clear(&self->startup_idle_source);
    return G_SOURCE_REMOVE;
}

static gboolean
fire_sigusr1_cb(gpointer user_data)
{
    PodEngineEventModule *self = POD_ENGINE_EVENT_MODULE(user_data);
    GVariantBuilder builder;
    GVariant *data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "signal_name",
                          g_variant_new_string("SIGUSR1"));
    g_variant_builder_add(&builder, "{sv}", "signal_number",
                          g_variant_new_int32(SIGUSR1));
    data = g_variant_ref_sink(g_variant_builder_end(&builder));

    g_signal_emit_by_name(self, "event-fired", "on_sigusr1", data);
    g_variant_unref(data);

    return G_SOURCE_CONTINUE;
}

static gboolean
fire_sigusr2_cb(gpointer user_data)
{
    PodEngineEventModule *self = POD_ENGINE_EVENT_MODULE(user_data);
    GVariantBuilder builder;
    GVariant *data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "signal_name",
                          g_variant_new_string("SIGUSR2"));
    g_variant_builder_add(&builder, "{sv}", "signal_number",
                          g_variant_new_int32(SIGUSR2));
    data = g_variant_ref_sink(g_variant_builder_end(&builder));

    g_signal_emit_by_name(self, "event-fired", "on_sigusr2", data);
    g_variant_unref(data);

    return G_SOURCE_CONTINUE;
}

static gboolean
fire_sighup_cb(gpointer user_data)
{
    PodEngineEventModule *self = POD_ENGINE_EVENT_MODULE(user_data);
    GVariantBuilder builder;
    GVariant *data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "signal_name",
                          g_variant_new_string("SIGHUP"));
    g_variant_builder_add(&builder, "{sv}", "signal_number",
                          g_variant_new_int32(SIGHUP));
    data = g_variant_ref_sink(g_variant_builder_end(&builder));

    g_signal_emit_by_name(self, "event-fired", "on_sighup", data);
    g_variant_unref(data);

    return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                            */
/* ------------------------------------------------------------------ */

static gboolean
engine_event_start(PodEventSource  *source,
                   GMainContext    *context,
                   GError         **error)
{
    PodEngineEventModule *self = POD_ENGINE_EVENT_MODULE(source);

    (void)error;

    /*
     * Every source here is held as a GSource rather than as an id.
     * g_source_attach() returns an id scoped to the context it attached
     * to and g_source_remove() searches the default one, so under an
     * embedded engine the stop below found nothing.
     *
     * The three signal handlers were worse than that: g_unix_signal_add()
     * attaches to the *global default* context whatever @context says,
     * so an embedded engine's SIGUSR1 never reached this module at all
     * -- and the g_source_remove() that paired with it was then correct
     * by accident, which is why nothing complained.
     */

    /* Schedule on_startup as one-shot idle after main loop enters */
    if (self->startup_idle_source == NULL)
        self->startup_idle_source =
            pod_idle_source_attach(context, fire_startup_cb, self);

    /* Register Unix signal handlers on the engine's context */
    if (self->sigusr1_source == NULL)
        self->sigusr1_source = engine_signal_source(context, SIGUSR1,
                                                    fire_sigusr1_cb, self);

    if (self->sigusr2_source == NULL)
        self->sigusr2_source = engine_signal_source(context, SIGUSR2,
                                                    fire_sigusr2_cb, self);

    if (self->sighup_source == NULL)
        self->sighup_source = engine_signal_source(context, SIGHUP,
                                                   fire_sighup_cb, self);

    return TRUE;
}

static void
engine_event_stop(PodEventSource *source)
{
    PodEngineEventModule *self = POD_ENGINE_EVENT_MODULE(source);

    pod_source_clear(&self->startup_idle_source);
    pod_source_clear(&self->sigusr1_source);
    pod_source_clear(&self->sigusr2_source);
    pod_source_clear(&self->sighup_source);
}

static PodEventKind
engine_event_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_ENGINE_LIFECYCLE;
}

static const gchar *const *
engine_event_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

static void
engine_event_source_iface_init(PodEventSourceInterface *iface)
{
    iface->start                = engine_event_start;
    iface->stop                 = engine_event_stop;
    iface->get_event_kind       = engine_event_get_event_kind;
    iface->get_supported_events = engine_event_get_supported_events;
}

/* ------------------------------------------------------------------ */
/* Param helpers                                                       */
/* ------------------------------------------------------------------ */

/*
 * get_tuple_string_arg:
 * @params: handler params GVariant (tuple of strings from DSL args)
 * @index: which argument to extract (0-based)
 * @out_child: (out) (optional): if non-NULL, set to the child variant
 *   which the caller must g_variant_unref()
 *
 * Extracts a string argument from the params tuple.
 * Returns the string pointer (valid as long as @out_child is alive),
 * or NULL if not available.
 */
static const gchar *
get_tuple_string_arg(GVariant  *params,
                     gsize      index,
                     GVariant **out_child)
{
    GVariant *child;

    if (out_child != NULL)
        *out_child = NULL;

    if (params == NULL)
        return NULL;

    if (!g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
        return NULL;

    if (g_variant_n_children(params) <= index)
        return NULL;

    child = g_variant_get_child_value(params, index);
    if (!g_variant_is_of_type(child, G_VARIANT_TYPE_STRING))
    {
        g_variant_unref(child);
        return NULL;
    }

    if (out_child != NULL)
        *out_child = child;
    else
        g_variant_unref(child);

    return g_variant_get_string(child, NULL);
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
engine_event_handle_event(PodEventHandler  *handler,
                          const gchar      *event_name,
                          GVariant         *event_data,
                          GVariant         *params,
                          GVariant        **result)
{
    PodEngineEventModule *self = POD_ENGINE_EVENT_MODULE(handler);

    (void)event_data;

    if (result != NULL)
        *result = NULL;

    /* --- set_log_level --- */
    if (g_strcmp0(event_name, "set_log_level") == 0)
    {
        const gchar *level_str;
        const gchar *previous;
        GLogLevelFlags new_level;
        GVariant *child = NULL;

        level_str = get_tuple_string_arg(params, 0, &child);
        if (level_str == NULL)
            level_str = "info";

        previous = log_level_to_string(self->log_threshold);
        new_level = parse_log_level(level_str);
        self->log_threshold = new_level;

        g_info("engine: log level set to '%s' (was '%s')",
               level_str, previous);

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "level",
                                  pod_variant_new_string_lossy(level_str));
            g_variant_builder_add(&rb, "{sv}", "previous_level",
                                  pod_variant_new_string_lossy(previous));
            *result = g_variant_builder_end(&rb);
        }

        if (child != NULL)
            g_variant_unref(child);

        return TRUE;
    }

    /* --- get_log_level --- */
    if (g_strcmp0(event_name, "get_log_level") == 0)
    {
        const gchar *current_level;

        current_level = log_level_to_string(self->log_threshold);

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "level",
                                  pod_variant_new_string_lossy(current_level));
            *result = g_variant_builder_end(&rb);
        }

        return TRUE;
    }

    /* --- set_log_file --- */
    if (g_strcmp0(event_name, "set_log_file") == 0)
    {
        const gchar *path;
        const gchar *previous_path;
        GVariant *child = NULL;

        path = get_tuple_string_arg(params, 0, &child);
        if (path == NULL)
        {
            g_warning("engine: set_log_file requires a file path");
            return FALSE;
        }

        previous_path = self->log_file_path != NULL
                            ? self->log_file_path
                            : "stdout";

        /* Close previous log file if any */
        if (self->log_file != NULL)
        {
            fclose(self->log_file);
            self->log_file = NULL;
        }

        self->log_file = fopen(path, "a");
        if (self->log_file == NULL)
        {
            g_warning("engine: failed to open log file '%s'", path);
            if (child != NULL)
                g_variant_unref(child);
            return FALSE;
        }

        g_free(self->log_file_path);
        self->log_file_path = g_strdup(path);

        g_info("engine: log file set to '%s' (was '%s')",
               path, previous_path);

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "path",
                                  pod_variant_new_string_lossy(path));
            g_variant_builder_add(&rb, "{sv}", "previous_path",
                                  pod_variant_new_string_lossy(previous_path));
            *result = g_variant_builder_end(&rb);
        }

        if (child != NULL)
            g_variant_unref(child);

        return TRUE;
    }

    /* --- set_shutdown_timeout --- */
    if (g_strcmp0(event_name, "set_shutdown_timeout") == 0)
    {
        const gchar *timeout_str;
        guint64 timeout_val = 30;
        GVariant *child = NULL;

        timeout_str = get_tuple_string_arg(params, 0, &child);

        if (timeout_str != NULL)
            timeout_val = g_ascii_strtoull(timeout_str, NULL, 10);

        g_info("engine: shutdown timeout set to %"
               G_GUINT64_FORMAT "s", timeout_val);

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "timeout",
                                  g_variant_new_uint32((guint32)timeout_val));
            *result = g_variant_builder_end(&rb);
        }

        if (child != NULL)
            g_variant_unref(child);

        return TRUE;
    }

    /* --- reload_config --- */
    if (g_strcmp0(event_name, "reload_config") == 0)
    {
        g_info("engine: reload_config requested (not implemented yet)");

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "status",
                                  g_variant_new_string("not_implemented"));
            g_variant_builder_add(&rb, "{sv}", "message",
                                  g_variant_new_string(
                                      "Config reload is not yet implemented"));
            *result = g_variant_builder_end(&rb);
        }

        return TRUE;
    }

    return FALSE;
}

static const gchar *const *
engine_event_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

static const PodHandlerParamInfo *
engine_event_get_handler_params(PodEventHandler *self,
                                const gchar     *handler_name,
                                guint           *n_params)
{
	static const PodHandlerParamInfo set_log_level_params[] = {
		{ "level", "string", "Log level: debug, info, warning, or error", FALSE }
	};
	static const PodHandlerParamInfo set_log_file_params[] = {
		{ "path", "string", "File path to redirect log output to", TRUE }
	};
	static const PodHandlerParamInfo set_shutdown_timeout_params[] = {
		{ "seconds", "string", "Graceful shutdown timeout in seconds", FALSE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "set_log_level") == 0)
	{
		*n_params = G_N_ELEMENTS(set_log_level_params);
		return set_log_level_params;
	}
	else if (g_strcmp0(handler_name, "set_log_file") == 0)
	{
		*n_params = G_N_ELEMENTS(set_log_file_params);
		return set_log_file_params;
	}
	else if (g_strcmp0(handler_name, "set_shutdown_timeout") == 0)
	{
		*n_params = G_N_ELEMENTS(set_shutdown_timeout_params);
		return set_shutdown_timeout_params;
	}

	/* get_log_level, reload_config: no params */
	*n_params = 0;
	return NULL;
}

static void
engine_event_handler_iface_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = engine_event_handle_event;
    iface->get_supported_handlers = engine_event_get_supported_handlers;
    iface->get_handler_params     = engine_event_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodLifecycleHook interface                                          */
/* ------------------------------------------------------------------ */

static void
engine_event_on_engine_start(PodLifecycleHook *hook)
{
    /* Startup is handled by g_idle_add in start(), not here */
    (void)hook;
}

static void
engine_event_on_engine_stop(PodLifecycleHook *hook)
{
    guint i;

    (void)hook;

    /*
     * The lifecycle hook fires on the prototype (from module manager),
     * but event-fired signals are connected to per-pod instances.
     * Forward the shutdown event to all active instances.
     */
    if (active_instances == NULL)
        return;

    for (i = 0; i < active_instances->len; i++)
    {
        PodEngineEventModule *instance;

        instance = g_ptr_array_index(active_instances, i);
        g_signal_emit_by_name(instance, "event-fired",
                              "on_shutdown", NULL);
    }
}

static void
engine_event_lifecycle_iface_init(PodLifecycleHookInterface *iface)
{
    iface->on_engine_start = engine_event_on_engine_start;
    iface->on_engine_stop  = engine_event_on_engine_stop;
}

/* ------------------------------------------------------------------ */
/* PodModule overrides                                                 */
/* ------------------------------------------------------------------ */

static const gchar *
engine_event_get_name(PodModule *module)
{
    (void)module;
    return "engine";
}

static const gchar *
engine_event_get_description(PodModule *module)
{
    (void)module;
    return "Engine lifecycle and process signal events";
}

static const gchar *
engine_event_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  engine_event:\n"
        "    enabled: true\n";
}

static const gchar *
engine_event_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  engine_event:\n"
        "    enabled: true\n"
        "\n"
        "  No module-level configuration. This module hooks into the engine\n"
        "  lifecycle and Unix process signals automatically.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_startup         Fired once when the engine main loop starts\n"
        "    Data: (none)\n"
        "\n"
        "  on_shutdown        Fired when the engine is stopping\n"
        "    Data: (none)\n"
        "\n"
        "  on_sigusr1         Process received SIGUSR1\n"
        "    Data: signal_name (string), signal_number (int32)\n"
        "\n"
        "  on_sigusr2         Process received SIGUSR2\n"
        "    Data: signal_name (string), signal_number (int32)\n"
        "\n"
        "  on_sighup          Process received SIGHUP\n"
        "    Data: signal_name (string), signal_number (int32)\n"
        "\n"
        "HANDLERS\n"
        "  set_log_level      Change the engine log verbosity\n"
        "    Params: level (string: \"debug\", \"info\", \"warning\", \"error\")\n"
        "\n"
        "  get_log_level      Query the current log level\n"
        "    Params: (none)\n"
        "\n"
        "  set_log_file       Redirect engine logs to a file\n"
        "    Params: path (string, required)\n"
        "\n"
        "  set_shutdown_timeout   Set graceful shutdown timeout\n"
        "    Params: seconds (string, parsed as uint)\n"
        "\n"
        "  reload_config      Request config reload (not yet implemented)\n"
        "    Params: (none)\n"
        "\n"
        "EXAMPLES\n"
        "  # Enable debug logging on SIGUSR1\n"
        "  pod debug_toggle = engine_event->new();\n"
        "  debug_toggle->on_sigusr1 => engine_event->set_log_level(\"debug\");\n"
        "\n"
        "  # Log when the engine starts up\n"
        "  pod startup_log = engine_event->new();\n"
        "  startup_log->on_startup => log->write_info(\"engine started\");\n"
        "\n"
        "  # Reload config on SIGHUP\n"
        "  pod sighup_reload = engine_event->new();\n"
        "  sighup_reload->on_sighup => engine_event->reload_config();\n"
        "\n"
        "NOTES\n"
        "  - Constructor takes no arguments: engine_event->new().\n"
        "  - Also implements PodLifecycleHook; on_shutdown is forwarded\n"
        "    from the prototype to all per-pod instances.\n"
        "  - Unix signal handlers (SIGUSR1, SIGUSR2, SIGHUP) are registered\n"
        "    via g_unix_signal_add and fire repeatedly.\n"
        "  - on_startup fires as a one-shot idle callback after the main\n"
        "    loop enters.\n";
}

static gboolean
engine_event_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
engine_event_deactivate(PodModule *module)
{
    engine_event_stop(POD_EVENT_SOURCE(module));
}

static void
engine_event_configure_impl(PodModule *module,
                            gpointer   config)
{
    PodConfig             *cfg;
    PodEngineEventConfig  *ec;

    (void)module;

    if (config == NULL)
        return;

    cfg = POD_CONFIG(config);
    ec  = &cfg->modules.engine_event;
    (void)ec; /* enabled flag is handled by the module manager */
}

static PodModule *
engine_event_create_instance(PodModule   *self,
                             const gchar *constructor_name,
                             GPtrArray   *constructor_args)
{
    PodEngineEventModule *instance;

    (void)self;
    (void)constructor_name;
    (void)constructor_args;

    instance = pod_engine_event_module_new();

    /* Track instance so prototype can forward on_shutdown */
    if (active_instances == NULL)
        active_instances = g_ptr_array_new();
    g_ptr_array_add(active_instances, instance);

    return POD_MODULE(instance);
}

/* ------------------------------------------------------------------ */
/* GObject overrides                                                   */
/* ------------------------------------------------------------------ */

static void
pod_engine_event_module_dispose(GObject *object)
{
    PodEngineEventModule *self = POD_ENGINE_EVENT_MODULE(object);

    /* Unregister from active instances list */
    if (active_instances != NULL)
        g_ptr_array_remove(active_instances, self);

    engine_event_stop(POD_EVENT_SOURCE(self));

    G_OBJECT_CLASS(pod_engine_event_module_parent_class)->dispose(object);
}

static void
pod_engine_event_module_finalize(GObject *object)
{
    PodEngineEventModule *self = POD_ENGINE_EVENT_MODULE(object);

    if (self->log_file != NULL)
    {
        fclose(self->log_file);
        self->log_file = NULL;
    }

    g_free(self->log_file_path);

    if (self->log_handler_id != 0)
    {
        g_log_remove_handler(G_LOG_DOMAIN, self->log_handler_id);
        self->log_handler_id = 0;
    }

    G_OBJECT_CLASS(pod_engine_event_module_parent_class)->finalize(object);
}

/* ------------------------------------------------------------------ */
/* Class and instance init                                             */
/* ------------------------------------------------------------------ */

static void
pod_engine_event_module_class_init(PodEngineEventModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->dispose  = pod_engine_event_module_dispose;
    object_class->finalize = pod_engine_event_module_finalize;

    module_class->get_name           = engine_event_get_name;
    module_class->get_description    = engine_event_get_description;
    module_class->get_config_example = engine_event_get_config_example;
    module_class->get_help           = engine_event_get_help;
    module_class->activate           = engine_event_activate;
    module_class->deactivate      = engine_event_deactivate;
    module_class->configure       = engine_event_configure_impl;
    module_class->create_instance = engine_event_create_instance;
}

static void
pod_engine_event_module_init(PodEngineEventModule *self)
{
    self->startup_idle_source = NULL;
    self->sigusr1_source      = NULL;
    self->sigusr2_source      = NULL;
    self->sighup_source       = NULL;
    self->log_threshold   = G_LOG_LEVEL_INFO;
    self->log_handler_id  = 0;
    self->log_file        = NULL;
    self->log_file_path   = NULL;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

PodEngineEventModule *
pod_engine_event_module_new(void)
{
    return g_object_new(POD_TYPE_ENGINE_EVENT_MODULE, NULL);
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
    return POD_TYPE_ENGINE_EVENT_MODULE;
}
