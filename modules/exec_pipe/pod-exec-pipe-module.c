/*
 * pod-exec-pipe-module.c - Streaming process stdout event source module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>

#include <gio/gio.h>
#include <string.h>

#include "core/pod-line-reader-private.h"
#include "pod-exec-pipe-module.h"

/*
 * How much of a line is kept when max_line_length is 0, or when it asks
 * for more than this. The child is whatever command the pod was given, and
 * it can withhold the newline; a stack trace or one JSON record fits, and
 * journal uses the same bound. A smaller max_line_length still wins.
 */
#define EXEC_PIPE_LINE_MAX ((gsize)1024 * 1024)

/**
 * SECTION:pod-exec-pipe-module
 * @title: PodExecPipeModule
 * @short_description: Streaming process stdout event source
 *
 * #PodExecPipeModule spawns a child process and reads its stdout
 * line by line. Each line fires an "on_line" event with the line
 * content and line number. When the process exits, an "on_exit"
 * event is fired with the exit code and total line count.
 */

struct _PodExecPipeModule
{
    PodModule parent_instance;

    gchar         *command;
    guint          max_line_length;

    GSubprocess   *subprocess;
    PodLineReader *reader;
    GCancellable  *cancellable;
    guint32        line_count;
    gboolean       stopped;      /* stop won the race with a read */
    gboolean       cut_logged;   /* one warning, not one per line */
    guint          run;          /* start() bumps this; old callbacks do not */
};

static void pod_exec_pipe_module_event_source_init(PodEventSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodExecPipeModule, pod_exec_pipe_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_exec_pipe_module_event_source_init))

enum
{
    PROP_0,
    PROP_COMMAND,
    N_PROPERTIES
};

static GParamSpec *exec_pipe_properties[N_PROPERTIES] = { NULL };

static const gchar *supported_events[] = { "on_line", "on_exit", NULL };

/* --- Forward declarations --- */

static void pod_exec_pipe_module_read_line_async(PodExecPipeModule *self);

/* How many bytes of one line are kept. See EXEC_PIPE_LINE_MAX. */
static gsize
exec_pipe_keep(PodExecPipeModule *self)
{
    if (self->max_line_length > 0 &&
        (gsize)self->max_line_length < EXEC_PIPE_LINE_MAX)
        return (gsize)self->max_line_length;
    return EXEC_PIPE_LINE_MAX;
}

/* --- Fire on_exit event --- */

static void
pod_exec_pipe_module_fire_exit(PodExecPipeModule *self)
{
    GVariantBuilder builder;
    GVariant *event_data;
    gint32 exit_code = -1;

    if (self->subprocess != NULL &&
        g_subprocess_get_if_exited(self->subprocess))
    {
        exit_code = (gint32)g_subprocess_get_exit_status(self->subprocess);
    }

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "exit_code",
        g_variant_new_int32(exit_code));
    g_variant_builder_add(&builder, "{sv}", "total_lines",
        g_variant_new_uint32(self->line_count));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

    g_signal_emit_by_name(self, "event-fired", "on_exit", event_data);

    g_variant_unref(event_data);
}

/* --- Async line reader callback --- */

/*
 * Completion for the post-EOF reap. g_subprocess_wait_async() only
 * collects the exit status; a failure there still leaves the child's
 * status unset, and fire_exit() reports exit_code -1 in that case.
 *
 * start() sets stopped back to FALSE, so the run captured when this
 * wait was queued is what says the child is still the current one.
 */
typedef struct
{
    PodExecPipeModule *self;
    guint              run;
} ExecPipeWait;

static void
pod_exec_pipe_module_wait_done(GObject      *source,
                               GAsyncResult *result,
                               gpointer      user_data)
{
    ExecPipeWait      *wait = user_data;
    PodExecPipeModule *self = wait->self;

    g_subprocess_wait_finish(G_SUBPROCESS(source), result, NULL);
    if (wait->run == self->run && !self->stopped)
        pod_exec_pipe_module_fire_exit(self);
    g_object_unref(self);
    g_free(wait);
}

static void
pod_exec_pipe_module_line_ready(GObject      *source,
                                GAsyncResult *result,
                                gpointer      user_data)
{
    PodExecPipeModule *self = POD_EXEC_PIPE_MODULE(source);
    GError *error = NULL;
    gchar *line;
    gboolean cut;
    GVariantBuilder builder;
    GVariant *event_data;

    line = pod_line_reader_read_finish(result, &cut, &error);
    /*
     * Stopped, or this read belongs to a run that start() has replaced.
     * No event, no further read.
     */
    if (GPOINTER_TO_UINT(user_data) != self->run || self->stopped)
    {
        g_clear_error(&error);
        g_free(line);
        return;
    }
    if (error != NULL)
    {
        if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
            g_warning("ExecPipeModule: read error: %s", error->message);
        g_error_free(error);
        g_free(line);
        return;
    }

    if (line == NULL)
    {
        /*
         * EOF on stdout. Reap the child before firing on_exit so the
         * event carries a real exit code.
         *
         * This waits asynchronously: a child that closes stdout but does
         * not exit promptly would otherwise block the engine main loop
         * here indefinitely. on_exit fires from the wait callback.
         * The wait does not hold the module, so the callback holds a ref.
         */
        if (self->subprocess != NULL)
        {
            ExecPipeWait *wait;

            wait = g_new(ExecPipeWait, 1);
            wait->self = g_object_ref(self);
            wait->run = self->run;
            g_subprocess_wait_async(self->subprocess, NULL,
                                    pod_exec_pipe_module_wait_done,
                                    wait);
        }
        else
        {
            pod_exec_pipe_module_fire_exit(self);
        }
        return;
    }

    /*
     * The reader already kept only exec_pipe_keep() bytes. What used to
     * happen after the whole line was in memory now happens as it arrives.
     * One warning for the life of the source: a flood of long lines is the
     * case, and a warning per line would be a second flood.
     */
    if (cut && !self->cut_logged)
    {
        self->cut_logged = TRUE;
        g_warning("ExecPipeModule: a line was longer than %" G_GSIZE_FORMAT
                  " bytes; the rest of that line, and of later ones, "
                  "is dropped",
                  exec_pipe_keep(self));
    }

    self->line_count++;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "line",
        pod_variant_new_string_lossy(line));
    g_variant_builder_add(&builder, "{sv}", "line_number",
        g_variant_new_uint32(self->line_count));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

    g_signal_emit_by_name(self, "event-fired", "on_line", event_data);

    g_variant_unref(event_data);
    g_free(line);

    /* Read next line */
    pod_exec_pipe_module_read_line_async(self);
}

static void
pod_exec_pipe_module_read_line_async(PodExecPipeModule *self)
{
    if (self->reader == NULL || self->stopped)
        return;

    pod_line_reader_read_async(self->reader, self, self->cancellable,
                               pod_exec_pipe_module_line_ready,
                               GUINT_TO_POINTER(self->run));
}

/* --- PodEventSource interface --- */

static gboolean
pod_exec_pipe_module_start(PodEventSource  *source,
                           GMainContext    *context,
                           GError         **error)
{
    PodExecPipeModule *self = POD_EXEC_PIPE_MODULE(source);
    GError *local_error = NULL;
    GInputStream *stdout_stream;
    gchar **argv = NULL;
    gint argc;

    (void)context;

    if (self->subprocess != NULL)
        return TRUE;

    /* Before any callback from the previous child can run again. */
    self->run++;

    if (self->command == NULL || self->command[0] == '\0')
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "ExecPipeModule: no command specified");
        return FALSE;
    }

    if (!g_shell_parse_argv(self->command, &argc, &argv, &local_error))
    {
        g_propagate_error(error, local_error);
        return FALSE;
    }

    self->subprocess = g_subprocess_newv(
        (const gchar *const *)argv,
        G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE,
        &local_error);

    g_strfreev(argv);

    if (self->subprocess == NULL)
    {
        g_propagate_error(error, local_error);
        return FALSE;
    }

    self->line_count = 0;
    self->stopped = FALSE;
    self->cut_logged = FALSE;

    /* Set up async line reader on stdout. The bound is applied as the
     * bytes arrive, so a line with no end cannot grow without limit. */
    stdout_stream = g_subprocess_get_stdout_pipe(self->subprocess);
    self->cancellable = g_cancellable_new();
    self->reader = pod_line_reader_new(stdout_stream, exec_pipe_keep(self));

    pod_exec_pipe_module_read_line_async(self);

    return TRUE;
}

static void
pod_exec_pipe_module_stop(PodEventSource *source)
{
    PodExecPipeModule *self = POD_EXEC_PIPE_MODULE(source);

    /* Before cancel, so a read that completes from inside it does not emit. */
    self->stopped = TRUE;

    if (self->cancellable != NULL)
    {
        g_cancellable_cancel(self->cancellable);
        g_clear_object(&self->cancellable);
    }

    g_clear_pointer(&self->reader, pod_line_reader_unref);

    if (self->subprocess != NULL)
    {
        g_subprocess_force_exit(self->subprocess);
        g_clear_object(&self->subprocess);
    }
}

static PodEventKind
pod_exec_pipe_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_STREAM;
}

static const gchar *const *
pod_exec_pipe_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static void
pod_exec_pipe_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_exec_pipe_module_start;
    iface->stop                 = pod_exec_pipe_module_stop;
    iface->get_event_kind       = pod_exec_pipe_module_get_event_kind;
    iface->get_supported_events = pod_exec_pipe_module_get_supported_events;
}

/* --- PodModule overrides --- */

static const gchar *
pod_exec_pipe_module_get_name(PodModule *module)
{
    (void)module;
    return "exec_pipe";
}

static const gchar *
pod_exec_pipe_module_get_description(PodModule *module)
{
    (void)module;
    return "Streaming process stdout event source";
}

static const gchar *
pod_exec_pipe_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  exec_pipe:\n"
        "    enabled: true\n"
        "    max_line_length: 65536\n";
}

static const gchar *
pod_exec_pipe_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  exec_pipe:\n"
        "    enabled: true\n"
        "    max_line_length: 65536    # Keep at most this many bytes of a line\n"
        "                              # (0 = keep up to 1 MiB)\n"
        "\n"
        "  DSL:\n"
        "    exec_pipe->config(command: \"vmstat 5\");\n"
        "    exec_pipe->config_from_file(\"/etc/podomation/exec_pipe.yaml\");\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new(command)   Spawn a process and stream its stdout as events\n"
        "    command (string): Shell command whose stdout is piped as line events\n"
        "\n"
        "EVENTS (source)\n"
        "  on_line            New line read from the child process stdout\n"
        "    Data: line (string), line_number (uint32)\n"
        "\n"
        "  on_exit            Child process has exited\n"
        "    Data: exit_code (int32), total_lines (uint32)\n"
        "\n"
        "EXAMPLES\n"
        "  # Stream vmstat output to log\n"
        "  pod vmstat_stream = exec_pipe->new(\"vmstat 5\");\n"
        "  vmstat_stream->on_line => log->write_info(\"vmstat: {line}\");\n"
        "  vmstat_stream->on_exit => log->write_warn(\"vmstat exited with code {exit_code} after {total_lines} lines\");\n"
        "\n"
        "  # Tail a log file\n"
        "  pod logtail = exec_pipe->new(\"tail -F /var/log/app/production.log\");\n"
        "  logtail->on_line => log->write_info(\"app: {line}\");\n"
        "\n"
        "  # Run a backup script and track completion\n"
        "  pod backup = exec_pipe->new(\"/usr/local/bin/backup.sh\");\n"
        "  backup->on_line => log->write_info(\"backup: {line}\");\n"
        "  backup->on_exit => log->write_info(\"backup finished: exit={exit_code}\");\n"
        "\n"
        "NOTES\n"
        "  - Constructor arg is a shell command string (parsed with\n"
        "    g_shell_parse_argv, not executed via /bin/sh).\n"
        "  - Reads stdout asynchronously; stderr is piped but not consumed.\n"
        "  - on_exit fires after EOF on stdout and subprocess wait.\n"
        "  - The subprocess is force-killed on stop/deactivate.\n"
        "  - A line is kept up to max_line_length, or 1 MiB when that is 0\n"
        "    or larger. The rest of a longer line is dropped. The kept\n"
        "    prefix is still an on_line. One warning is logged, not one\n"
        "    per line. A last line with no newline is still a line.\n";
}

static gboolean
pod_exec_pipe_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_exec_pipe_module_deactivate(PodModule *module)
{
    pod_exec_pipe_module_stop(POD_EVENT_SOURCE(module));
}

static void
pod_exec_pipe_module_configure_impl(PodModule *module,
                                    gpointer   config)
{
    PodConfig         *cfg;
    PodExecPipeConfig *ec;

    if (config == NULL)
        return;

    cfg = POD_CONFIG(config);
    ec  = &cfg->modules.exec_pipe;

    POD_EXEC_PIPE_MODULE(module)->max_line_length = ec->max_line_length;
}

static PodModule *
pod_exec_pipe_module_create_instance(PodModule   *self,
                                     const gchar *constructor_name,
                                     GPtrArray   *constructor_args)
{
    PodModule *instance;

    (void)constructor_name;

    /* The module's configuration first, this pod's arguments on top. */
    instance = pod_module_new_instance(self);
    pod_module_apply_constructor_arg(instance, "command",
                                     constructor_args, 0);

    return instance;
}

/* --- Constructor parameter introspection --- */

static const PodConstructorParamInfo exec_pipe_constructor_params[] = {
    {
        "command",
        "string",
        "Shell command whose stdout is streamed as line events.",
        TRUE  /* required */
    }
};

static const PodConstructorParamInfo *
pod_exec_pipe_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(exec_pipe_constructor_params);
    return exec_pipe_constructor_params;
}

/* --- GObject overrides --- */

static void
pod_exec_pipe_module_get_property(GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
    PodExecPipeModule *self = POD_EXEC_PIPE_MODULE(object);

    switch (prop_id)
    {
    case PROP_COMMAND:
        g_value_set_string(value, self->command);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_exec_pipe_module_set_property(GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
    PodExecPipeModule *self = POD_EXEC_PIPE_MODULE(object);

    switch (prop_id)
    {
    case PROP_COMMAND:
        g_free(self->command);
        self->command = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_exec_pipe_module_dispose(GObject *object)
{
    PodExecPipeModule *self = POD_EXEC_PIPE_MODULE(object);

    pod_exec_pipe_module_stop(POD_EVENT_SOURCE(self));

    G_OBJECT_CLASS(pod_exec_pipe_module_parent_class)->dispose(object);
}

static void
pod_exec_pipe_module_finalize(GObject *object)
{
    PodExecPipeModule *self = POD_EXEC_PIPE_MODULE(object);

    g_free(self->command);

    G_OBJECT_CLASS(pod_exec_pipe_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_exec_pipe_module_class_init(PodExecPipeModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_exec_pipe_module_get_property;
    object_class->set_property = pod_exec_pipe_module_set_property;
    object_class->dispose      = pod_exec_pipe_module_dispose;
    object_class->finalize     = pod_exec_pipe_module_finalize;

    module_class->get_name           = pod_exec_pipe_module_get_name;
    module_class->get_description    = pod_exec_pipe_module_get_description;
    module_class->get_config_example = pod_exec_pipe_module_get_config_example;
    module_class->get_help           = pod_exec_pipe_module_get_help;
    module_class->activate           = pod_exec_pipe_module_activate;
    module_class->deactivate      = pod_exec_pipe_module_deactivate;
    module_class->configure       = pod_exec_pipe_module_configure_impl;
    module_class->create_instance        = pod_exec_pipe_module_create_instance;
    module_class->get_constructor_params = pod_exec_pipe_module_get_constructor_params;

    /**
     * PodExecPipeModule:command:
     *
     * The shell command to execute. Parsed with g_shell_parse_argv().
     */
    exec_pipe_properties[PROP_COMMAND] =
        g_param_spec_string("command",
                            "Command",
                            "Shell command to execute and stream output from",
                            NULL,
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT |
                            G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      exec_pipe_properties);
}

static void
pod_exec_pipe_module_init(PodExecPipeModule *self)
{
    self->command         = NULL;
    self->max_line_length = 0;
    self->subprocess      = NULL;
    self->reader          = NULL;
    self->cancellable     = NULL;
    self->line_count      = 0;
    self->stopped         = FALSE;
    self->cut_logged      = FALSE;
    self->run             = 0;
}

/* --- Public API --- */

PodExecPipeModule *
pod_exec_pipe_module_new(const gchar *command)
{
    return g_object_new(POD_TYPE_EXEC_PIPE_MODULE,
                        "command", command,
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
    return POD_TYPE_EXEC_PIPE_MODULE;
}
