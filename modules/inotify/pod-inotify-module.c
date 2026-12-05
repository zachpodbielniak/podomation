/*
 * pod-inotify-module.c - File system watcher event source module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>

#include <gio/gio.h>
#include <string.h>

#include "pod-inotify-module.h"

/**
 * SECTION:pod-inotify-module
 * @title: PodInotifyModule
 * @short_description: Filesystem change notification event source
 *
 * #PodInotifyModule watches a file or directory for changes using
 * GFileMonitor (gio). It emits events such as "on_modify", "on_create",
 * "on_delete", and "on_move" when filesystem changes are detected.
 */

struct _PodInotifyModule
{
    PodModule parent_instance;

    gchar          *watch_path;
    GFile          *file;
    GFileMonitor   *monitor;
    gulong          signal_handler_id;
};

static void pod_inotify_module_event_source_init(PodEventSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodInotifyModule, pod_inotify_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_inotify_module_event_source_init))

enum
{
    PROP_0,
    PROP_WATCH_PATH,
    N_PROPERTIES
};

static GParamSpec *inotify_properties[N_PROPERTIES] = { NULL };

static const gchar *supported_events[] = {
    "on_modify", "on_create", "on_delete", "on_move",
    NULL
};

/* --- Map GFileMonitorEvent to our event names --- */

static const gchar *
map_monitor_event(GFileMonitorEvent event_type)
{
    switch (event_type)
    {
    case G_FILE_MONITOR_EVENT_CHANGED:
    case G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT:
    case G_FILE_MONITOR_EVENT_ATTRIBUTE_CHANGED:
        return "on_modify";
    case G_FILE_MONITOR_EVENT_CREATED:
        return "on_create";
    case G_FILE_MONITOR_EVENT_DELETED:
        return "on_delete";
    case G_FILE_MONITOR_EVENT_MOVED_IN:
    case G_FILE_MONITOR_EVENT_MOVED_OUT:
    case G_FILE_MONITOR_EVENT_RENAMED:
        return "on_move";
    default:
        return NULL;
    }
}

/* --- GFileMonitor callback --- */

static void
pod_inotify_module_changed(GFileMonitor      *monitor,
                           GFile             *file,
                           GFile             *other_file,
                           GFileMonitorEvent  event_type,
                           gpointer           user_data)
{
    PodInotifyModule *self = POD_INOTIFY_MODULE(user_data);
    const gchar *event_name;
    GVariantBuilder builder;
    GVariant *event_data;
    gchar *file_path;

    (void)monitor;
    (void)other_file;

    event_name = map_monitor_event(event_type);
    if (event_name == NULL)
        return;

    file_path = g_file_get_path(file);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "path",
        pod_variant_new_string_lossy(file_path != NULL ? file_path : ""));
    g_variant_builder_add(&builder, "{sv}", "event_type",
        pod_variant_new_string_lossy(event_name));

    if (other_file != NULL)
    {
        gchar *other_path = g_file_get_path(other_file);
        g_variant_builder_add(&builder, "{sv}", "other_path",
            pod_variant_new_string_lossy(other_path != NULL ? other_path : ""));
        g_free(other_path);
    }

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

    g_signal_emit_by_name(self, "event-fired", event_name, event_data);

    g_variant_unref(event_data);
    g_free(file_path);
}

/* --- PodEventSource interface --- */

static gboolean
pod_inotify_module_start(PodEventSource  *source,
                         GMainContext    *context,
                         GError         **error)
{
    PodInotifyModule *self = POD_INOTIFY_MODULE(source);
    GError *local_error = NULL;

    (void)context;

    if (self->monitor != NULL)
        return TRUE;

    if (self->watch_path == NULL || self->watch_path[0] == '\0')
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "InotifyModule: no watch path specified");
        return FALSE;
    }

    self->file = g_file_new_for_path(self->watch_path);

    /* Try directory monitor first, fall back to file monitor */
    if (g_file_query_file_type(self->file, G_FILE_QUERY_INFO_NONE, NULL)
        == G_FILE_TYPE_DIRECTORY)
    {
        self->monitor = g_file_monitor_directory(self->file,
                                                  G_FILE_MONITOR_NONE,
                                                  NULL, &local_error);
    }
    else
    {
        self->monitor = g_file_monitor_file(self->file,
                                             G_FILE_MONITOR_NONE,
                                             NULL, &local_error);
    }

    if (self->monitor == NULL)
    {
        g_propagate_error(error, local_error);
        g_clear_object(&self->file);
        return FALSE;
    }

    self->signal_handler_id = g_signal_connect(self->monitor, "changed",
                                               G_CALLBACK(pod_inotify_module_changed),
                                               self);

    return TRUE;
}

static void
pod_inotify_module_stop(PodEventSource *source)
{
    PodInotifyModule *self = POD_INOTIFY_MODULE(source);

    if (self->monitor != NULL)
    {
        if (self->signal_handler_id != 0)
        {
            g_signal_handler_disconnect(self->monitor,
                                        self->signal_handler_id);
            self->signal_handler_id = 0;
        }
        g_file_monitor_cancel(self->monitor);
        g_clear_object(&self->monitor);
    }

    g_clear_object(&self->file);
}

static PodEventKind
pod_inotify_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_INOTIFY;
}

static const gchar *const *
pod_inotify_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static void
pod_inotify_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_inotify_module_start;
    iface->stop                 = pod_inotify_module_stop;
    iface->get_event_kind       = pod_inotify_module_get_event_kind;
    iface->get_supported_events = pod_inotify_module_get_supported_events;
}

/* --- PodModule overrides --- */

static const gchar *
pod_inotify_module_get_name(PodModule *module)
{
    (void)module;
    return "inotify";
}

static const gchar *
pod_inotify_module_get_description(PodModule *module)
{
    (void)module;
    return "Filesystem change notification event source";
}

static const gchar *
pod_inotify_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  inotify:\n"
        "    enabled: true\n"
        "    recursive: false\n";
}

static const gchar *
pod_inotify_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  inotify:\n"
        "    enabled: true\n"
        "    recursive: false    # Watch subdirectories (not yet implemented)\n"
        "\n"
        "  DSL:\n"
        "    inotify->config(watch_path: \"/var/spool/jobs\");\n"
        "    inotify->config_from_file(\"/etc/podomation/inotify.yaml\");\n"
        "\n"
        "  The watch path is set per-pod via the construct property.\n"
        "  Uses GFileMonitor (gio) — works on files and directories.\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new(path)\n"
        "    path (string, required): file or directory to watch\n"
        "\n"
        "  One pod per watched path -- each watches its own:\n"
        "    pod jobs = inotify->new(\"/var/spool/jobs\");\n"
        "    pod conf = inotify->new(\"/etc/myapp\");\n"
        "\n"
        "EVENTS (source)\n"
        "  on_modify         File content or attributes changed\n"
        "    Data: path (string), event_type (string)\n"
        "\n"
        "  on_create         New file or directory created\n"
        "    Data: path (string), event_type (string)\n"
        "\n"
        "  on_delete         File or directory deleted\n"
        "    Data: path (string), event_type (string)\n"
        "\n"
        "  on_move           File or directory moved/renamed\n"
        "    Data: path (string), event_type (string),\n"
        "          other_path (string, destination path)\n"
        "\n"
        "EXAMPLES\n"
        "  # Process new files in a job queue, alert on failure\n"
        "  pod job_queue = inotify_event->new(\"/var/spool/jobs\");\n"
        "  res job := job_queue->on_create => process->execute_and_capture(\"/usr/local/bin/process-job.sh\");\n"
        "  job_queue->on_create => log->write_info(\"job ok: {job->stdout}\");\n"
        "\n"
        "  # Watch config directory for changes\n"
        "  pod config_watch = inotify_event->new(\"/etc/myapp\");\n"
        "  config_watch->on_modify => log->write_info(\"config reloaded\");\n"
        "\n"
        "  # Audit log: deletions from sensitive directories\n"
        "  pod audit = inotify_event->new(\"/var/data/sensitive\");\n"
        "  audit->on_delete => log->write_warning(\"file deleted from sensitive directory\");\n"
        "\n"
        "NOTES\n"
        "  - Automatically detects whether the path is a file or directory\n"
        "    and uses the appropriate GFileMonitor type.\n"
        "  - on_modify fires for CHANGED, CHANGES_DONE_HINT, and\n"
        "    ATTRIBUTE_CHANGED GFileMonitorEvents.\n"
        "  - on_move covers MOVED_IN, MOVED_OUT, and RENAMED events.\n";
}

static gboolean
pod_inotify_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_inotify_module_deactivate(PodModule *module)
{
    pod_inotify_module_stop(POD_EVENT_SOURCE(module));
}

static void
pod_inotify_module_configure_impl(PodModule *module,
                                  gpointer   config)
{
    PodConfig        *cfg;
    PodInotifyConfig *ic;

    if (config == NULL)
        return;

    cfg = POD_CONFIG(config);
    ic  = &cfg->modules.inotify;
    (void)ic;
    (void)module;
}

/* --- GObject overrides --- */

static void
pod_inotify_module_get_property(GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
    PodInotifyModule *self = POD_INOTIFY_MODULE(object);

    switch (prop_id)
    {
    case PROP_WATCH_PATH:
        g_value_set_string(value, self->watch_path);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_inotify_module_set_property(GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
    PodInotifyModule *self = POD_INOTIFY_MODULE(object);

    switch (prop_id)
    {
    case PROP_WATCH_PATH:
        g_free(self->watch_path);
        self->watch_path = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_inotify_module_dispose(GObject *object)
{
    PodInotifyModule *self = POD_INOTIFY_MODULE(object);

    pod_inotify_module_stop(POD_EVENT_SOURCE(self));

    G_OBJECT_CLASS(pod_inotify_module_parent_class)->dispose(object);
}

static void
pod_inotify_module_finalize(GObject *object)
{
    PodInotifyModule *self = POD_INOTIFY_MODULE(object);

    g_free(self->watch_path);

    G_OBJECT_CLASS(pod_inotify_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

/* --- Constructor instance creation --- */

static const PodConstructorParamInfo inotify_constructor_params[] = {
    {
        "path",
        "string",
        "File or directory THIS pod watches. Each inotify pod watches its "
        "own path.",
        TRUE
    }
};

static const PodConstructorParamInfo *
pod_inotify_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(inotify_constructor_params);
    return inotify_constructor_params;
}

/*
 * Without this the base class default discarded the path, so every
 * inotify pod started with no watch path at all and failed outright --
 * the documented inotify->new("/some/dir") form did nothing.
 */
static PodModule *
pod_inotify_module_create_instance(PodModule   *self,
                                   const gchar *constructor_name,
                                   GPtrArray   *constructor_args)
{
    const gchar *path = NULL;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
    {
        const gchar *arg = g_ptr_array_index(constructor_args, 0);

        if (arg != NULL && arg[0] != '\0')
            path = arg;
    }

    if (path == NULL)
        g_warning("inotify: pod created with no watch path; "
                  "use inotify->new(\"/path/to/watch\")");

    return POD_MODULE(pod_inotify_module_new(path));
}

static void
pod_inotify_module_class_init(PodInotifyModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_inotify_module_get_property;
    object_class->set_property = pod_inotify_module_set_property;
    object_class->dispose      = pod_inotify_module_dispose;
    object_class->finalize     = pod_inotify_module_finalize;

    module_class->get_name           = pod_inotify_module_get_name;
    module_class->get_description    = pod_inotify_module_get_description;
    module_class->get_config_example = pod_inotify_module_get_config_example;
    module_class->get_help           = pod_inotify_module_get_help;
    module_class->activate           = pod_inotify_module_activate;
    module_class->deactivate      = pod_inotify_module_deactivate;
    module_class->configure       = pod_inotify_module_configure_impl;
    module_class->create_instance = pod_inotify_module_create_instance;
    module_class->get_constructor_params =
        pod_inotify_module_get_constructor_params;

    /**
     * PodInotifyModule:watch-path:
     *
     * The file or directory path to watch for changes.
     */
    inotify_properties[PROP_WATCH_PATH] =
        g_param_spec_string("watch-path",
                            "Watch Path",
                            "File or directory path to watch",
                            NULL,
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      inotify_properties);
}

static void
pod_inotify_module_init(PodInotifyModule *self)
{
    self->watch_path         = NULL;
    self->file               = NULL;
    self->monitor            = NULL;
    self->signal_handler_id  = 0;
}

/* --- Public API --- */

PodInotifyModule *
pod_inotify_module_new(const gchar *path)
{
    return g_object_new(POD_TYPE_INOTIFY_MODULE,
                        "watch-path", path,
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
    return POD_TYPE_INOTIFY_MODULE;
}
