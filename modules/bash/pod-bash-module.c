/*
 * pod-bash-module.c - Bash scripting module for podomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Execute bash scripts inline or from files.  Event data and handler
 * parameters are passed as POD_EVENT_DATA_* and POD_PARAM_* environment
 * variables.  Script stdout is parsed for key=value lines to build the
 * result GVariant.  Supports source-mode via a long-running subprocess
 * whose stdout lines are emitted as "on_output" events.
 */

#include <podomation.h>

#include "pod-bash-module.h"

#include <gmodule.h>
#include <glib/gstdio.h>
#include <string.h>
#include <signal.h>

/* ------------------------------------------------------------------ */
/*  Error domain                                                       */
/* ------------------------------------------------------------------ */

#define POD_BASH_ERROR (pod_bash_error_quark())

static GQuark
pod_bash_error_quark(void)
{
    return g_quark_from_static_string("pod-bash-error-quark");
}

typedef enum
{
    POD_BASH_ERROR_PARAMS,
    POD_BASH_ERROR_SPAWN,
    POD_BASH_ERROR_IO,
    POD_BASH_ERROR_EXEC  /* Script exited with non-zero status */
} PodBashError;

/* ------------------------------------------------------------------ */
/*  Instance structure                                                 */
/* ------------------------------------------------------------------ */

struct _PodBashModule
{
    PodModule parent_instance;

    /* Source-mode fields (NULL when handler-only) */
    gchar               *source_path;    /* owned */
    GPid                 source_pid;     /* child PID (0 when not running) */
    GIOChannel          *source_stdout;  /* owned, child stdout channel */
    guint                source_watch_id; /* GLib source ID for stdout watch */
    guint                source_child_id; /* GLib source ID for child watch */
    GMainContext        *main_context;   /* unowned, for event dispatch */
    volatile gint        running;        /* TRUE while source is active */
    PodConfig           *config;         /* the engine's, from configure(); nullable */
};

/* ------------------------------------------------------------------ */
/*  Supported handlers and events                                      */
/* ------------------------------------------------------------------ */

static const gchar *const supported_handlers[] = {
    "run_file",
    "run_inline",
    NULL
};

static const gchar *const supported_events[] = {
    "on_output",
    NULL
};

/* Handler param introspection */
static const PodHandlerParamInfo run_file_params[] = {
    { "path", "string", "Path to the bash script to execute", TRUE },
};

static const PodHandlerParamInfo run_inline_params[] = {
    { "code", "string", "Bash code to execute inline", TRUE },
};

/* Handler return field introspection */
static const PodHandlerReturnInfo handler_return_fields[] = {
    { "stdout",    "string", "Standard output from the script" },
    { "stderr",    "string", "Standard error from the script" },
    { "exit_code", "int",    "Exit code of the script" },
};

/* Event data field introspection */
static const PodEventDataFieldInfo on_output_fields[] = {
    { "line", "string", "A line of output from the source script" },
};

/* Constructor param introspection */
static const PodConstructorParamInfo new_params[] = {
    { NULL, NULL, NULL, FALSE },  /* no params for basic new() */
};

/* ------------------------------------------------------------------ */
/*  Forward declarations                                               */
/* ------------------------------------------------------------------ */

static void pod_bash_module_event_source_init (PodEventSourceInterface  *iface);
static void pod_bash_module_event_handler_init(PodEventHandlerInterface *iface);

/* ------------------------------------------------------------------ */
/*  Environment variable helpers                                       */
/* ------------------------------------------------------------------ */

/*
 * build_env_array:
 * Builds a NULL-terminated environment array from the current
 * process environment, plus POD_EVENT_DATA_* and POD_PARAM_* vars
 * serialized from the given GVariants.
 *
 * Returns: (transfer full): a newly allocated, NULL-terminated string array
 */
static gchar **
build_env_array(GVariant *event_data,
                GVariant *params)
{
    GPtrArray *env;
    gchar    **current;
    guint      i;

    env = g_ptr_array_new();

    /* Copy current environment */
    current = g_get_environ();
    for (i = 0; current != NULL && current[i] != NULL; i++)
        g_ptr_array_add(env, g_strdup(current[i]));
    g_strfreev(current);

    /* Serialize event_data as POD_EVENT_DATA_<key>=<value> */
    if (event_data != NULL &&
        g_variant_is_of_type(event_data, G_VARIANT_TYPE("a{sv}")))
    {
        GVariantIter iter;
        const gchar *key;
        GVariant    *val;

        g_variant_iter_init(&iter, event_data);
        while (g_variant_iter_loop(&iter, "{&sv}", &key, &val))
        {
            g_autofree gchar *upper = g_ascii_strup(key, -1);
            gchar *env_var;

            if (key[0] == '\0')
                continue;

            if (g_variant_is_of_type(val, G_VARIANT_TYPE_STRING))
            {
                env_var = g_strdup_printf("POD_EVENT_DATA_%s=%s",
                                         upper,
                                         g_variant_get_string(val, NULL));
            }
            else
            {
                g_autofree gchar *str_val = g_variant_print(val, FALSE);
                env_var = g_strdup_printf("POD_EVENT_DATA_%s=%s",
                                         upper, str_val);
            }

            g_ptr_array_add(env, env_var);
        }
    }

    /* Serialize params as POD_PARAM_<key>=<value> (dict) or
     * POD_PARAM_<index>=<value> (tuple) */
    if (params != NULL)
    {
        if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
        {
            GVariantIter iter;
            const gchar *key;
            GVariant    *val;

            g_variant_iter_init(&iter, params);
            while (g_variant_iter_loop(&iter, "{&sv}", &key, &val))
            {
                g_autofree gchar *upper = g_ascii_strup(key, -1);
                gchar *env_var;

                if (key[0] == '\0')
                    continue;

                if (g_variant_is_of_type(val, G_VARIANT_TYPE_STRING))
                {
                    env_var = g_strdup_printf("POD_PARAM_%s=%s",
                                             upper,
                                             g_variant_get_string(val, NULL));
                }
                else
                {
                    g_autofree gchar *str_val = g_variant_print(val, FALSE);
                    env_var = g_strdup_printf("POD_PARAM_%s=%s",
                                             upper, str_val);
                }

                g_ptr_array_add(env, env_var);
            }
        }
        else if (g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
        {
            gsize n = g_variant_n_children(params);
            gsize j;

            for (j = 0; j < n; j++)
            {
                g_autoptr(GVariant) child = g_variant_get_child_value(
                                                params, j);
                gchar *env_var;

                if (g_variant_is_of_type(child, G_VARIANT_TYPE_STRING))
                {
                    env_var = g_strdup_printf(
                        "POD_PARAM_%" G_GSIZE_FORMAT "=%s",
                        j, g_variant_get_string(child, NULL));
                }
                else
                {
                    g_autofree gchar *str_val = g_variant_print(
                                                    child, FALSE);
                    env_var = g_strdup_printf(
                        "POD_PARAM_%" G_GSIZE_FORMAT "=%s",
                        j, str_val);
                }

                g_ptr_array_add(env, env_var);
            }
        }
    }

    g_ptr_array_add(env, NULL);
    return (gchar **)g_ptr_array_free(env, FALSE);
}

/* ------------------------------------------------------------------ */
/*  stdout key=value parser                                            */
/* ------------------------------------------------------------------ */

/*
 * parse_kv_output:
 * Parses script stdout for lines matching key=value.
 * Builds a GVariant of type a{sv} from all matched pairs,
 * plus the raw stdout, stderr, and exit_code.
 *
 * Returns: (transfer full): result GVariant of type a{sv}
 */
static GVariant *
parse_kv_output(const gchar *stdout_text,
                const gchar *stderr_text,
                gint         exit_code)
{
    GVariantBuilder builder;
    gchar **lines;
    guint   i;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    /* Parse key=value lines from stdout */
    if (stdout_text != NULL)
    {
        lines = g_strsplit(stdout_text, "\n", -1);
        for (i = 0; lines[i] != NULL; i++)
        {
            gchar *eq = strchr(lines[i], '=');
            if (eq != NULL && eq != lines[i])
            {
                *eq = '\0';
                g_strstrip(lines[i]);
                g_strstrip(eq + 1);
                if (lines[i][0] != '\0')
                {
                    g_variant_builder_add(&builder, "{@sv}",
                                          pod_variant_new_string_lossy(lines[i]),
                                          pod_variant_new_string_lossy(eq + 1));
                }
            }
        }
        g_strfreev(lines);
    }

    /* Always include raw stdout, stderr, exit_code */
    g_variant_builder_add(&builder, "{sv}", "stdout",
                          pod_variant_new_string_lossy(stdout_text != NULL
                                               ? stdout_text : ""));
    g_variant_builder_add(&builder, "{sv}", "stderr",
                          pod_variant_new_string_lossy(stderr_text != NULL
                                               ? stderr_text : ""));
    g_variant_builder_add(&builder, "{sv}", "exit_code",
                          g_variant_new_int32(exit_code));

    return g_variant_builder_end(&builder);
}

/* ------------------------------------------------------------------ */
/*  Running a script                                                   */
/* ------------------------------------------------------------------ */

/*
 * How long a script may take, in milliseconds.
 *
 * Under engine.handler_timeout_seconds the engine gives up on the handler
 * then and discards its answer, so the script is ended just after: a
 * second later, so that the dispatch is what times out. With that at 0
 * nothing else bounds the script, and the thread waiting for it is the
 * engine's own loop; process.timeout_seconds, the time a child process
 * may take, does. 0 there waits for ever.
 */
static guint
bash_time_budget_ms(PodBashModule *self)
{
    PodConfig *cfg;
    guint      seconds;

    cfg = self->config != NULL ? self->config : pod_config_get_default();
    seconds = pod_config_get_handler_timeout_seconds(cfg);
    if (seconds > 0)
        seconds = MIN(seconds, G_MAXUINT / 1000 - 2) + 1;
    else if (cfg->modules.process.timeout_seconds > 0)
        seconds = MIN((guint)cfg->modules.process.timeout_seconds,
                      G_MAXUINT / 1000 - 1);
    else
        return POD_SUBPROCESS_NO_TIMEOUT;

    return seconds * 1000;
}

/*
 * Runs `bash @path`, bounded.  This was a g_spawn_sync(), which has no
 * deadline, so a script that never ended held the whole engine for ever.
 */
static gboolean
bash_run(PodBashModule  *self,
         const gchar    *path,
         GVariant       *event_data,
         GVariant       *params,
         gchar         **std_out,
         gchar         **std_err,
         gint           *exit_code,
         GError        **error)
{
    const gchar   *argv[3];
    g_auto(GStrv)  envp = NULL;

    argv[0] = "bash";
    argv[1] = path;
    argv[2] = NULL;
    envp    = build_env_array(event_data, params);

    return pod_subprocess_run_sync_environ(argv, (const gchar *const *)envp,
                                           bash_time_budget_ms(self),
                                           std_out, std_err, exit_code,
                                           error);
}

/* ------------------------------------------------------------------ */
/*  Handler implementations                                            */
/* ------------------------------------------------------------------ */

static gboolean
handle_run_file(PodBashModule  *self,
                GVariant       *event_data,
                GVariant       *params,
                GVariant      **result,
                GError        **error)
{
    const gchar *path = NULL;
    g_autofree gchar *std_out = NULL;
    g_autofree gchar *std_err = NULL;
    gint exit_code = -1;

    /* Extract path from params */
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
        g_variant_lookup(params, "path", "&s", &path);
    else if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
             g_variant_n_children(params) > 0)
    {
        g_autoptr(GVariant) child = g_variant_get_child_value(params, 0);
        if (g_variant_is_of_type(child, G_VARIANT_TYPE_STRING))
            path = g_variant_get_string(child, NULL);
    }

    if (path == NULL)
    {
        g_set_error_literal(error, POD_BASH_ERROR, POD_BASH_ERROR_PARAMS,
                            "run_file: 'path' parameter is required");
        return FALSE;
    }

    if (!g_file_test(path, G_FILE_TEST_EXISTS))
    {
        g_set_error(error, POD_BASH_ERROR, POD_BASH_ERROR_IO,
                    "run_file: script not found: %s", path);
        return FALSE;
    }

    if (!bash_run(self, path, event_data, params, &std_out, &std_err,
                  &exit_code, error))
        return FALSE;

    /* Success only if the script exited, rather than being killed, with 0. */
    if (exit_code != 0)
    {
        g_set_error(error, POD_BASH_ERROR, POD_BASH_ERROR_EXEC,
                    "bash script '%s' exited with code %d\nstderr: %s",
                    path, exit_code, std_err ? std_err : "");
        return FALSE;
    }

    if (result != NULL)
        *result = parse_kv_output(std_out, std_err, 0);

    return TRUE;
}

static gboolean
handle_run_inline(PodBashModule  *self,
                  GVariant       *event_data,
                  GVariant       *params,
                  GVariant      **result,
                  GError        **error)
{
    const gchar *code = NULL;
    g_autofree gchar *std_out = NULL;
    g_autofree gchar *std_err = NULL;
    g_autofree gchar *temp_path = NULL;
    gint exit_code = -1;
    gint fd;

    /* Extract code from params */
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
        g_variant_lookup(params, "code", "&s", &code);
    else if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
             g_variant_n_children(params) > 0)
    {
        g_autoptr(GVariant) child = g_variant_get_child_value(params, 0);
        if (g_variant_is_of_type(child, G_VARIANT_TYPE_STRING))
            code = g_variant_get_string(child, NULL);
    }

    if (code == NULL)
    {
        g_set_error_literal(error, POD_BASH_ERROR, POD_BASH_ERROR_PARAMS,
                            "run_inline: 'code' parameter is required");
        return FALSE;
    }

    /* Write code to a temporary file */
    fd = g_file_open_tmp("pod-bash-XXXXXX.sh", &temp_path, error);
    if (fd < 0)
        return FALSE;

    if (!g_file_set_contents(temp_path, code, -1, error))
    {
        close(fd);
        g_unlink(temp_path);
        return FALSE;
    }
    close(fd);

    if (!bash_run(self, temp_path, event_data, params, &std_out, &std_err,
                  &exit_code, error))
    {
        g_unlink(temp_path);
        return FALSE;
    }

    g_unlink(temp_path);

    /* Success only if the script exited, rather than being killed, with 0. */
    if (exit_code != 0)
    {
        g_set_error(error, POD_BASH_ERROR, POD_BASH_ERROR_EXEC,
                    "inline bash code exited with code %d\nstderr: %s",
                    exit_code, std_err ? std_err : "");
        return FALSE;
    }

    if (result != NULL)
        *result = parse_kv_output(std_out, std_err, 0);

    return TRUE;
}

/* ------------------------------------------------------------------ */
/*  PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_bash_module_handle_event(PodEventHandler  *handler,
                             const gchar      *event_name,
                             GVariant         *event_data,
                             GVariant         *params,
                             GVariant        **result)
{
    PodBashModule *self = POD_BASH_MODULE(handler);
    g_autoptr(GError) error = NULL;
    gboolean ok = FALSE;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (g_strcmp0(event_name, "run_file") == 0)
        ok = handle_run_file(self, event_data, params, result, &error);
    else if (g_strcmp0(event_name, "run_inline") == 0)
        ok = handle_run_inline(self, event_data, params, result, &error);
    else
    {
        g_warning("bash: unknown handler '%s'", event_name);
        return FALSE;
    }

    if (!ok && error != NULL)
        g_warning("bash: %s failed: %s", event_name, error->message);

    return ok;
}

static const gchar *const *
pod_bash_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_bash_module_get_handler_params(PodEventHandler *handler,
                                   const gchar     *handler_name,
                                   guint           *n_params)
{
    (void)handler;
    g_return_val_if_fail(handler_name != NULL, NULL);

    if (g_strcmp0(handler_name, "run_file") == 0)
    {
        *n_params = G_N_ELEMENTS(run_file_params);
        return run_file_params;
    }
    if (g_strcmp0(handler_name, "run_inline") == 0)
    {
        *n_params = G_N_ELEMENTS(run_inline_params);
        return run_inline_params;
    }

    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_bash_module_get_handler_return_fields(PodEventHandler *handler,
                                          const gchar     *handler_name,
                                          guint           *n_fields)
{
    (void)handler;
    g_return_val_if_fail(handler_name != NULL, NULL);

    if (g_strcmp0(handler_name, "run_file") == 0 ||
        g_strcmp0(handler_name, "run_inline") == 0)
    {
        *n_fields = G_N_ELEMENTS(handler_return_fields);
        return handler_return_fields;
    }

    *n_fields = 0;
    return NULL;
}

static void
pod_bash_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_bash_module_handle_event;
    iface->get_supported_handlers    = pod_bash_module_get_supported_handlers;
    iface->get_handler_params        = pod_bash_module_get_handler_params;
    iface->get_handler_return_fields = pod_bash_module_get_handler_return_fields;
}

/* ------------------------------------------------------------------ */
/*  Source-mode: stdout line watcher                                    */
/* ------------------------------------------------------------------ */

/*
 * source_stdout_watch_cb:
 * Called when the source subprocess writes a line to stdout.
 * Emits an "on_output" event with the line as data.
 */
static gboolean
source_stdout_watch_cb(GIOChannel   *channel,
                       GIOCondition  condition,
                       gpointer      user_data)
{
    PodBashModule *self = POD_BASH_MODULE(user_data);
    gchar         *line = NULL;
    gsize          length;
    GIOStatus      status;

    if (condition & (G_IO_HUP | G_IO_ERR | G_IO_NVAL))
    {
        self->source_watch_id = 0;
        return G_SOURCE_REMOVE;
    }

    status = g_io_channel_read_line(channel, &line, &length, NULL, NULL);
    if (status == G_IO_STATUS_NORMAL && line != NULL)
    {
        GVariantBuilder builder;
        GVariant       *event_data;

        g_strstrip(line);

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "line",
                              pod_variant_new_string_lossy(line));
        event_data = g_variant_builder_end(&builder);

        g_signal_emit_by_name(self, "event-fired",
                              "on_output", event_data);

        g_free(line);
    }
    else if (status == G_IO_STATUS_EOF)
    {
        self->source_watch_id = 0;
        return G_SOURCE_REMOVE;
    }

    return G_SOURCE_CONTINUE;
}

/*
 * source_child_watch_cb:
 * Called when the source subprocess exits.
 */
static void
source_child_watch_cb(GPid     pid,
                      gint     status,
                      gpointer user_data)
{
    PodBashModule *self = POD_BASH_MODULE(user_data);

    (void)status;

    g_spawn_close_pid(pid);
    self->source_pid = 0;
    self->source_child_id = 0;
    g_atomic_int_set(&self->running, FALSE);
}

/* ------------------------------------------------------------------ */
/*  PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_bash_module_start(PodEventSource  *source,
                      GMainContext    *context,
                      GError         **error)
{
    PodBashModule *self = POD_BASH_MODULE(source);
    gchar *argv[3];
    gint   stdout_fd = -1;
    GSource *child_source;
    GSource *io_source;

    /* Only source-mode instances produce events */
    if (self->source_path == NULL)
        return TRUE;

    /* Already running? */
    if (g_atomic_int_get(&self->running))
        return TRUE;

    self->main_context = context != NULL ? context
                                         : g_main_context_default();

    if (!g_file_test(self->source_path, G_FILE_TEST_EXISTS))
    {
        g_set_error(error, POD_BASH_ERROR, POD_BASH_ERROR_IO,
                    "bash source: script not found: %s",
                    self->source_path);
        return FALSE;
    }

    argv[0] = "bash";
    argv[1] = self->source_path;
    argv[2] = NULL;

    if (!g_spawn_async_with_pipes(NULL,
                                  argv,
                                  NULL,  /* inherit env */
                                  G_SPAWN_SEARCH_PATH |
                                  G_SPAWN_DO_NOT_REAP_CHILD,
                                  NULL, NULL,
                                  &self->source_pid,
                                  NULL,        /* stdin */
                                  &stdout_fd,  /* stdout */
                                  NULL,        /* stderr */
                                  error))
    {
        return FALSE;
    }

    g_atomic_int_set(&self->running, TRUE);

    /* Set up stdout channel for line-buffered reading */
    self->source_stdout = g_io_channel_unix_new(stdout_fd);
    g_io_channel_set_flags(self->source_stdout,
                           G_IO_FLAG_NONBLOCK, NULL);
    g_io_channel_set_close_on_unref(self->source_stdout, TRUE);

    /* Attach stdout watcher to the given main context */
    io_source = g_io_create_watch(self->source_stdout,
                                  G_IO_IN | G_IO_HUP | G_IO_ERR);
    g_source_set_callback(io_source,
                          G_SOURCE_FUNC(source_stdout_watch_cb),
                          self, NULL);
    self->source_watch_id = g_source_attach(io_source,
                                            self->main_context);
    g_source_unref(io_source);

    /* Attach child watch to the given main context */
    child_source = g_child_watch_source_new(self->source_pid);
    g_source_set_callback(child_source,
                          G_SOURCE_FUNC(source_child_watch_cb),
                          self, NULL);
    self->source_child_id = g_source_attach(child_source,
                                            self->main_context);
    g_source_unref(child_source);

    return TRUE;
}

static void
pod_bash_module_stop(PodEventSource *source)
{
    PodBashModule *self = POD_BASH_MODULE(source);

    if (self->source_path == NULL)
        return;

    /* Signal the running flag first to prevent new events */
    g_atomic_int_set(&self->running, FALSE);

    /* Remove GLib watches BEFORE closing handles or killing the process
     * This prevents watch callbacks from firing during cleanup */
    if (self->source_watch_id != 0 && self->main_context != NULL)
    {
        GSource *s = g_main_context_find_source_by_id(
                         self->main_context, self->source_watch_id);
        if (s != NULL)
            g_source_destroy(s);
        self->source_watch_id = 0;
    }

    if (self->source_child_id != 0 && self->main_context != NULL)
    {
        GSource *s = g_main_context_find_source_by_id(
                         self->main_context, self->source_child_id);
        if (s != NULL)
            g_source_destroy(s);
        self->source_child_id = 0;
    }

    /* Close stdout channel before killing process to avoid watching a
     * closed handle */
    if (self->source_stdout != NULL)
    {
        g_io_channel_shutdown(self->source_stdout, FALSE, NULL);
        g_io_channel_unref(self->source_stdout);
        self->source_stdout = NULL;
    }

    /* Terminate the child process */
    if (self->source_pid != 0)
    {
        /* Send SIGTERM; child watch callback will clean up the PID */
        if (kill(self->source_pid, SIGTERM) != 0 && errno != ESRCH)
            g_warning("failed to SIGTERM process %d: %s",
                      self->source_pid, g_strerror(errno));
        g_spawn_close_pid(self->source_pid);
        self->source_pid = 0;
    }
}

static PodEventKind
pod_bash_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar *const *
pod_bash_module_get_supported_events(PodEventSource *source)
{
    PodBashModule *self = POD_BASH_MODULE(source);

    if (self->source_path != NULL)
        return supported_events;

    return NULL;
}

static const PodEventDataFieldInfo *
pod_bash_module_get_event_data_fields(PodEventSource *source,
                                      const gchar    *event_name,
                                      guint          *n_fields)
{
    (void)source;

    if (g_strcmp0(event_name, "on_output") == 0)
    {
        *n_fields = G_N_ELEMENTS(on_output_fields);
        return on_output_fields;
    }

    *n_fields = 0;
    return NULL;
}

static void
pod_bash_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                  = pod_bash_module_start;
    iface->stop                   = pod_bash_module_stop;
    iface->get_event_kind         = pod_bash_module_get_event_kind;
    iface->get_supported_events   = pod_bash_module_get_supported_events;
    iface->get_event_data_fields  = pod_bash_module_get_event_data_fields;
}

/* ------------------------------------------------------------------ */
/*  PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_bash_module_get_name(PodModule *module)
{
    (void)module;
    return "bash";
}

static const gchar *
pod_bash_module_get_description(PodModule *module)
{
    (void)module;
    return "Execute bash scripts inline or from files";
}

static gboolean
pod_bash_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_bash_module_deactivate(PodModule *module)
{
    PodBashModule *self = POD_BASH_MODULE(module);

    /* Stop source if running */
    if (self->source_path != NULL)
        pod_bash_module_stop(POD_EVENT_SOURCE(self));
}

static PodModule *
pod_bash_module_create_instance(PodModule   *module,
                                const gchar *constructor_name,
                                GPtrArray   *constructor_args)
{
    PodBashModule *instance;

    if (g_strcmp0(constructor_name, "new") == 0)
    {
        instance = pod_bash_module_new();
    }
    else if (g_strcmp0(constructor_name, "new_source") == 0)
    {
        const gchar *path;

        if (constructor_args == NULL || constructor_args->len < 1)
        {
            g_warning("bash: new_source requires a path argument");
            return NULL;
        }

        path = (const gchar *)g_ptr_array_index(constructor_args, 0);
        instance = pod_bash_module_new_source(path);
    }
    else
    {
        g_warning("bash: unknown constructor '%s'", constructor_name);
        return NULL;
    }

    /* The engine configures the template only; a pod is an instance, and
     * its handlers are bounded by the same settings. */
    g_set_object(&instance->config, POD_BASH_MODULE(module)->config);
    return POD_MODULE(instance);
}

static const PodConstructorParamInfo *
pod_bash_module_get_constructor_params(PodModule *module,
                                       guint     *n_params)
{
    (void)module;
    *n_params = 0;
    return new_params;
}

static const gchar *
pod_bash_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  bash:\n"
        "    enabled: true\n";
}

static const gchar *
pod_bash_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  bash:\n"
        "    enabled: true\n"
        "\n"
        "CONSTRUCTORS\n"
        "  new()                    Create a handler-only bash instance\n"
        "  new_source(path)         Create a bash event source from a script\n"
        "\n"
        "HANDLERS\n"
        "  run_file(path)           Execute a bash script from a file\n"
        "    The script receives POD_EVENT_DATA_* and POD_PARAM_*\n"
        "    environment variables.  Stdout key=value lines are parsed\n"
        "    into the result dict.\n"
        "    Params: path (string, required)\n"
        "    Returns: stdout (string), stderr (string), exit_code (int),\n"
        "             plus any key=value pairs from stdout\n"
        "\n"
        "  run_inline(code)         Execute inline bash code\n"
        "    Code is written to a temp file and executed with bash.\n"
        "    Params: code (string, required)\n"
        "    Returns: stdout (string), stderr (string), exit_code (int),\n"
        "             plus any key=value pairs from stdout\n"
        "\n"
        "EVENTS (source mode only)\n"
        "  on_output                Fired for each stdout line from the source script\n"
        "    Fields: line (string) - the output line\n"
        "\n"
        "ENVIRONMENT VARIABLES\n"
        "  Scripts receive the following env vars:\n"
        "    POD_EVENT_DATA_<KEY>   Event data fields (uppercased keys)\n"
        "    POD_PARAM_<KEY>        Handler parameters (uppercased keys)\n"
        "\n"
        "EXAMPLES\n"
        "  # Run a bash script in response to a timer tick\n"
        "  pod t = timer->new(5000);\n"
        "  t->on_tick => bash->run_file(\"/scripts/check.sh\");\n"
        "\n"
        "  # Run inline bash code\n"
        "  t->on_tick => bash->run_inline(\n"
        "      \"echo status=ok\\necho uptime=$(uptime -p)\"\n"
        "  );\n"
        "\n"
        "  # Bash event source\n"
        "  pod monitor = bash->new_source(\"/scripts/monitor.sh\");\n"
        "  monitor->on_output => log->write_info(\"{event->line}\");\n"
        "\n"
        "NOTES\n"
        "  - Scripts are executed via bash(1) with the user's PATH\n"
        "  - stdout key=value lines are parsed into the result dict\n"
        "  - run_file and run_inline are killed, with everything they\n"
        "    started, a second after engine.handler_timeout_seconds, or,\n"
        "    when that is 0, at modules.process.timeout_seconds (0 = never)\n"
        "  - Source-mode scripts should write lines to stdout continuously\n"
        "  - The source subprocess is terminated with SIGTERM on stop\n";
}

static void
pod_bash_module_configure(PodModule *module,
                          gpointer   config)
{
    if (config != NULL)
        g_set_object(&POD_BASH_MODULE(module)->config, POD_CONFIG(config));
}

/* ------------------------------------------------------------------ */
/*  GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodBashModule, pod_bash_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_bash_module_event_handler_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_bash_module_event_source_init))

static void
pod_bash_module_finalize(GObject *object)
{
    PodBashModule *self = POD_BASH_MODULE(object);

    /* Stop source if running */
    if (self->source_path != NULL && g_atomic_int_get(&self->running))
        pod_bash_module_stop(POD_EVENT_SOURCE(self));

    g_free(self->source_path);
    g_clear_object(&self->config);

    if (self->source_stdout != NULL)
    {
        g_io_channel_shutdown(self->source_stdout, FALSE, NULL);
        g_io_channel_unref(self->source_stdout);
    }

    if (self->source_pid != 0)
    {
        kill(self->source_pid, SIGTERM);
        g_spawn_close_pid(self->source_pid);
    }

    G_OBJECT_CLASS(pod_bash_module_parent_class)->finalize(object);
}

static void
pod_bash_module_class_init(PodBashModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->finalize = pod_bash_module_finalize;

    module_class->get_name              = pod_bash_module_get_name;
    module_class->get_description       = pod_bash_module_get_description;
    module_class->activate              = pod_bash_module_activate;
    module_class->deactivate            = pod_bash_module_deactivate;
    module_class->create_instance       = pod_bash_module_create_instance;
    module_class->configure             = pod_bash_module_configure;
    module_class->get_config_example    = pod_bash_module_get_config_example;
    module_class->get_help              = pod_bash_module_get_help;
    module_class->get_constructor_params = pod_bash_module_get_constructor_params;
}

static void
pod_bash_module_init(PodBashModule *self)
{
    self->source_path    = NULL;
    self->source_pid     = 0;
    self->source_stdout  = NULL;
    self->source_watch_id = 0;
    self->source_child_id = 0;
    self->main_context   = NULL;
    self->running        = FALSE;
}

/* ------------------------------------------------------------------ */
/*  Constructors                                                       */
/* ------------------------------------------------------------------ */

PodBashModule *
pod_bash_module_new(void)
{
    return g_object_new(POD_TYPE_BASH_MODULE, NULL);
}

PodBashModule *
pod_bash_module_new_source(const gchar *path)
{
    PodBashModule *self;

    g_return_val_if_fail(path != NULL, NULL);

    self = g_object_new(POD_TYPE_BASH_MODULE, NULL);
    self->source_path = g_strdup(path);
    return self;
}

/* ------------------------------------------------------------------ */
/*  Module entry point                                                 */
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
    return POD_TYPE_BASH_MODULE;
}
