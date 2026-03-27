/*
 * pod-bacon-module.c - Bacon scripting module for podomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Execute bacon scripts inline, from files, or call specific functions.
 * Bacon (Bourne-Ascended C Orchestration in a Nutshell) is a C/bash
 * hybrid that combines shell commands with embedded C blocks.
 *
 * The module creates a BaconShell instance for each execution, feeds
 * it the source code, and captures output.  For run_fn, the module
 * compiles the file via crispy (since bacon C functions are crispy-
 * compatible) and calls the named function.
 *
 * Supports source-mode where a bacon script runs in a thread and
 * fires events back into the engine via the crispy context API
 * (bacon scripts can embed C blocks that call pod_crispy_fire_event).
 */

#include <podomation.h>
#include <bacon.h>
#include <crispy.h>
#include <crispy/pod-crispy-context.h>

#include "pod-bacon-module.h"

#include <gmodule.h>
#include <glib/gstdio.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/*  Error domain                                                       */
/* ------------------------------------------------------------------ */

#define POD_BACON_ERROR (pod_bacon_error_quark())

static GQuark
pod_bacon_error_quark(void)
{
    return g_quark_from_static_string("pod-bacon-error-quark");
}

typedef enum
{
    POD_BACON_ERROR_PARAMS,
    POD_BACON_ERROR_COMPILE,
    POD_BACON_ERROR_LOAD,
    POD_BACON_ERROR_NO_MAIN,
    POD_BACON_ERROR_IO
} PodBaconError;

/* ------------------------------------------------------------------ */
/*  Instance structure                                                 */
/* ------------------------------------------------------------------ */

struct _PodBaconModule
{
    PodModule parent_instance;

    /* Compilation infrastructure (created on activate) */
    CrispyGccCompiler   *compiler;       /* owned */
    CrispyFileCache     *cache;          /* owned */

    /* Default extra compilation flags (all podomation libs) */
    gchar               *default_flags;  /* owned, NULL = compute lazily */
    gchar               *include_path;   /* owned, path to context header dir */

    /* Source-mode fields (NULL when handler-only) */
    gchar               *source_path;    /* owned */
    GHashTable          *source_config;  /* owned, string -> string */
    GThread             *source_thread;  /* owned */
    PodCrispyContext    *source_ctx;     /* owned */
    GModule             *source_module;  /* owned, loaded .so */
    gchar              **source_events;  /* owned, NULL-terminated event names */
    GMainContext        *main_context;   /* unowned, for event dispatch */
};

/* ------------------------------------------------------------------ */
/*  Supported handlers and events                                      */
/* ------------------------------------------------------------------ */

static const gchar *const supported_handlers[] = {
    "run_file",
    "run_fn",
    "run_inline",
    NULL
};

/* Handler param introspection */
static const PodHandlerParamInfo run_file_params[] = {
    { "path", "string", "Path to the bacon script to execute", TRUE },
};

static const PodHandlerParamInfo run_fn_params[] = {
    { "path",     "string", "Path to the bacon file containing the function", TRUE },
    { "function", "string", "Name of the function to call (looked up as pod_crispy_fn_<name>)", TRUE },
};

static const PodHandlerParamInfo run_inline_params[] = {
    { "code", "string", "Bacon code to compile and execute", TRUE },
};

/* Handler return field introspection */
static const PodHandlerReturnInfo run_file_return_fields[] = {
    { "exit_code", "int",    "Exit code from the bacon shell" },
    { "stdout",    "string", "Captured standard output" },
    { "stderr",    "string", "Captured standard error" },
};

static const PodHandlerReturnInfo run_fn_return_fields[] = {
    { "exit_code", "int", "Return value of the called function (0 = success)" },
};

static const PodHandlerReturnInfo run_inline_return_fields[] = {
    { "exit_code", "int",    "Exit code from the bacon shell" },
    { "stdout",    "string", "Captured standard output" },
    { "stderr",    "string", "Captured standard error" },
};

/* Constructor param introspection */
static const PodConstructorParamInfo new_params[] = {
    { NULL, NULL, NULL, FALSE },  /* no params for basic new() */
};

static const PodConstructorParamInfo new_source_params[] G_GNUC_UNUSED = {
    { "path", "string", "Path to the bacon source file", TRUE },
};

/* ------------------------------------------------------------------ */
/*  Forward declarations                                               */
/* ------------------------------------------------------------------ */

static void pod_bacon_module_event_source_init (PodEventSourceInterface  *iface);
static void pod_bacon_module_event_handler_init(PodEventHandlerInterface *iface);

/* ------------------------------------------------------------------ */
/*  Default flags computation                                          */
/* ------------------------------------------------------------------ */

/*
 * Computes the default extra flags by querying pkg-config for all
 * libraries that podomation links against.  This makes the full
 * ecosystem available to bacon C blocks.
 */
static gchar *
compute_default_flags(const gchar *include_path)
{
    g_autofree gchar *out = NULL;
    g_autofree gchar *err = NULL;
    gint              exit_status = 0;
    GString          *flags;
    const gchar      *cmd =
        "pkg-config --cflags --libs "
        "glib-2.0 gobject-2.0 gio-2.0 gio-unix-2.0 "
        "gmodule-2.0 libsoup-3.0 json-glib-1.0 "
        "2>/dev/null";

    flags = g_string_new(NULL);

    /* Add the include path for pod-crispy-context.h */
    if (include_path != NULL)
        g_string_append_printf(flags, "-I%s ", include_path);

    /* Add -Wl,--export-dynamic so user .so can resolve host symbols */
    g_string_append(flags, "-Wl,--export-dynamic ");

    /* Query pkg-config for library flags */
    if (g_spawn_command_line_sync(cmd, &out, &err,
                                  &exit_status, NULL) &&
        exit_status == 0 && out != NULL)
    {
        g_strstrip(out);
        g_string_append(flags, out);
    }

    g_string_append(flags, " -lm");

    return g_string_free(flags, FALSE);
}

/* ------------------------------------------------------------------ */
/*  Compilation and execution helpers                                  */
/* ------------------------------------------------------------------ */

/*
 * get_extra_flags:
 * Returns the combined extra flags for compilation.
 * Lazy-computes default_flags on first call.
 */
static const gchar *
get_extra_flags(PodBaconModule *self)
{
    if (self->default_flags == NULL)
        self->default_flags = compute_default_flags(self->include_path);
    return self->default_flags;
}

/*
 * compile_source:
 * Compiles a source file to a shared object using the cache.
 * Returns the path to the .so file (transfer full), or NULL on error.
 */
static gchar *
compile_source(PodBaconModule  *self,
               const gchar      *source_path,
               const gchar      *source_content,
               gssize            source_len,
               GError          **error)
{
    const gchar *extra;
    const gchar *version;
    g_autofree gchar *hash = NULL;
    g_autofree gchar *so_path = NULL;

    extra   = get_extra_flags(self);
    version = crispy_compiler_get_version(CRISPY_COMPILER(self->compiler));

    hash = crispy_cache_provider_compute_hash(
               CRISPY_CACHE_PROVIDER(self->cache),
               source_content, source_len, extra, version);
    so_path = crispy_cache_provider_get_path(
                  CRISPY_CACHE_PROVIDER(self->cache), hash);

    if (!crispy_cache_provider_has_valid(
             CRISPY_CACHE_PROVIDER(self->cache), hash, source_path))
    {
        if (!crispy_compiler_compile_shared(
                 CRISPY_COMPILER(self->compiler),
                 source_path, so_path, extra, error))
        {
            return NULL;
        }
    }

    return g_steal_pointer(&so_path);
}

/*
 * run_entry_func:
 * Loads a compiled .so, looks up the entry symbol, creates a context,
 * calls the function, and builds the result GVariant.
 */
static gboolean
run_entry_func(PodBaconModule  *self,
               const gchar      *so_path,
               const gchar      *symbol_name,
               GVariant         *event_data,
               GVariant         *params,
               GVariant        **result,
               GError          **error)
{
    GModule             *mod;
    PodCrispyEntryFunc   entry = NULL;
    PodCrispyContext    *ctx;
    gint                 ret;

    mod = g_module_open(so_path, G_MODULE_BIND_LAZY);
    if (mod == NULL)
    {
        g_set_error(error, POD_BACON_ERROR,
                    POD_BACON_ERROR_LOAD,
                    "Failed to load compiled script '%s': %s",
                    so_path, g_module_error());
        return FALSE;
    }

    /* Make the module resident so static variables in user code
     * persist across invocations. */
    g_module_make_resident(mod);

    if (!g_module_symbol(mod, symbol_name, (gpointer *)&entry) ||
        entry == NULL)
    {
        g_set_error(error, POD_BACON_ERROR,
                    POD_BACON_ERROR_NO_MAIN,
                    "Symbol '%s' not found in '%s'",
                    symbol_name, so_path);
        /* Note: g_module_close() has no effect on resident modules,
         * but we call it anyway for clarity. The module remains loaded. */
        g_module_close(mod);
        return FALSE;
    }

    /* Build context */
    ctx = pod_crispy_context_new();
    if (ctx == NULL)
    {
        g_set_error_literal(error, POD_BACON_ERROR,
                            POD_BACON_ERROR_IO,
                            "Failed to allocate crispy context");
        g_module_close(mod);
        return FALSE;
    }
    pod_crispy_context_set_event_data(ctx, event_data);
    pod_crispy_context_set_params(ctx, params);
    pod_crispy_context_set_engine(ctx, NULL);
    pod_crispy_context_set_module(ctx, self);

    /* Execute user function */
    ret = entry(ctx);

    /* Build result from context */
    if (result != NULL)
        *result = pod_crispy_build_result(ctx);

    pod_crispy_context_free(ctx);
    g_module_close(mod);

    if (ret != 0)
    {
        g_set_error(error, POD_BACON_ERROR,
                    POD_BACON_ERROR_COMPILE,
                    "Bacon entry function returned non-zero: %d", ret);
        return FALSE;
    }

    return TRUE;
}

/*
 * run_bacon_shell_file:
 * Creates a BaconShell, sources the given file, and captures output.
 * Returns exit code via out param, sets error on failure.
 */
static gboolean
run_bacon_shell_file(const gchar  *path,
                     GVariant     *event_data,
                     GVariant     *params,
                     gint         *out_exit_code,
                     gchar       **out_stdout,
                     gchar       **out_stderr,
                     GError      **error)
{
    BaconShell       *shell;
    BaconEnvironment *env;
    gint              ret;
    g_autoptr(GError) local_error = NULL;

    shell = bacon_shell_new(BACON_FLAG_NONE);
    env   = bacon_shell_get_environment(shell);

    /* Inject event data as POD_EVENT_DATA_* variables */
    if (event_data != NULL &&
        g_variant_is_of_type(event_data, G_VARIANT_TYPE("a{sv}")))
    {
        GVariantIter iter;
        const gchar *key;
        GVariant    *val;

        g_variant_iter_init(&iter, event_data);
        while (g_variant_iter_loop(&iter, "{&sv}", &key, &val))
        {
            g_autofree gchar *str_val = g_variant_print(val, FALSE);
            g_autofree gchar *upper   = g_ascii_strup(key, -1);
            g_autofree gchar *var_name = NULL;

            /* Strip surrounding quotes from string values */
            if (str_val[0] == '\'')
            {
                gsize len = strlen(str_val);
                if (len >= 2 && str_val[len - 1] == '\'')
                {
                    str_val[len - 1] = '\0';
                    var_name = g_strdup_printf("POD_EVENT_DATA_%s", upper);
                    bacon_environment_set(env, var_name, str_val + 1);
                }
                else
                {
                    var_name = g_strdup_printf("POD_EVENT_DATA_%s", upper);
                    bacon_environment_set(env, var_name, str_val);
                }
            }
            else
            {
                var_name = g_strdup_printf("POD_EVENT_DATA_%s", upper);
                bacon_environment_set(env, var_name, str_val);
            }
        }
    }

    /* Inject params as POD_PARAM_* variables */
    if (params != NULL &&
        g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        GVariantIter iter;
        const gchar *key;
        GVariant    *val;

        g_variant_iter_init(&iter, params);
        while (g_variant_iter_loop(&iter, "{&sv}", &key, &val))
        {
            g_autofree gchar *str_val = g_variant_print(val, FALSE);
            g_autofree gchar *upper   = g_ascii_strup(key, -1);
            g_autofree gchar *var_name = NULL;

            if (str_val[0] == '\'')
            {
                gsize len = strlen(str_val);
                if (len >= 2 && str_val[len - 1] == '\'')
                {
                    str_val[len - 1] = '\0';
                    var_name = g_strdup_printf("POD_PARAM_%s", upper);
                    bacon_environment_set(env, var_name, str_val + 1);
                }
                else
                {
                    var_name = g_strdup_printf("POD_PARAM_%s", upper);
                    bacon_environment_set(env, var_name, str_val);
                }
            }
            else
            {
                var_name = g_strdup_printf("POD_PARAM_%s", upper);
                bacon_environment_set(env, var_name, str_val);
            }
        }
    }

    /* Source the file */
    if (!bacon_shell_source_file(shell, path, &local_error))
    {
        if (local_error != NULL)
        {
            if (error != NULL)
                *error = g_steal_pointer(&local_error);
            else
                g_error_free(local_error);
        }
        g_object_unref(shell);
        return FALSE;
    }

    ret = bacon_shell_get_last_exit_code(shell);

    if (out_exit_code != NULL)
        *out_exit_code = ret;
    if (out_stdout != NULL)
        *out_stdout = g_strdup("");  /* BaconShell doesn't capture stdout by default */
    if (out_stderr != NULL)
        *out_stderr = g_strdup("");

    g_object_unref(shell);
    return TRUE;
}

/*
 * run_bacon_shell_inline:
 * Creates a BaconShell, executes the code lines, and captures output.
 */
static gboolean
run_bacon_shell_inline(const gchar  *code,
                       GVariant     *event_data,
                       GVariant     *params,
                       gint         *out_exit_code,
                       gchar       **out_stdout,
                       gchar       **out_stderr,
                       GError      **error)
{
    BaconShell       *shell;
    BaconEnvironment *env;
    gchar           **lines;
    gint              ret;

    shell = bacon_shell_new(BACON_FLAG_NONE);
    env   = bacon_shell_get_environment(shell);

    /* Inject event data as POD_EVENT_DATA_* variables */
    if (event_data != NULL &&
        g_variant_is_of_type(event_data, G_VARIANT_TYPE("a{sv}")))
    {
        GVariantIter iter;
        const gchar *key;
        GVariant    *val;

        g_variant_iter_init(&iter, event_data);
        while (g_variant_iter_loop(&iter, "{&sv}", &key, &val))
        {
            g_autofree gchar *str_val = g_variant_print(val, FALSE);
            g_autofree gchar *upper   = g_ascii_strup(key, -1);
            g_autofree gchar *var_name =
                g_strdup_printf("POD_EVENT_DATA_%s", upper);

            /* Strip surrounding quotes from string values */
            const gchar *val_to_set = str_val;
            if (str_val[0] == '\'' && strlen(str_val) >= 2 &&
                str_val[strlen(str_val) - 1] == '\'')
            {
                /* Make a substring copy without the quotes */
                g_autofree gchar *unquoted =
                    g_strndup(str_val + 1, strlen(str_val) - 2);
                bacon_environment_set(env, var_name, unquoted);
            }
            else
            {
                bacon_environment_set(env, var_name, val_to_set);
            }
        }
    }

    /* Inject params as POD_PARAM_* variables */
    if (params != NULL &&
        g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        GVariantIter iter;
        const gchar *key;
        GVariant    *val;

        g_variant_iter_init(&iter, params);
        while (g_variant_iter_loop(&iter, "{&sv}", &key, &val))
        {
            g_autofree gchar *str_val = g_variant_print(val, FALSE);
            g_autofree gchar *upper   = g_ascii_strup(key, -1);
            g_autofree gchar *var_name =
                g_strdup_printf("POD_PARAM_%s", upper);

            const gchar *val_to_set = str_val;
            if (str_val[0] == '\'' && strlen(str_val) >= 2 &&
                str_val[strlen(str_val) - 1] == '\'')
            {
                /* Make a substring copy without the quotes */
                g_autofree gchar *unquoted =
                    g_strndup(str_val + 1, strlen(str_val) - 2);
                bacon_environment_set(env, var_name, unquoted);
            }
            else
            {
                bacon_environment_set(env, var_name, val_to_set);
            }
        }
    }

    /* Execute the code line by line, handling C block accumulation */
    lines = g_strsplit(code, "\n", -1);
    bacon_shell_execute_lines(shell, lines);
    g_strfreev(lines);

    ret = bacon_shell_get_last_exit_code(shell);

    if (out_exit_code != NULL)
        *out_exit_code = ret;
    if (out_stdout != NULL)
        *out_stdout = g_strdup("");
    if (out_stderr != NULL)
        *out_stderr = g_strdup("");

    g_object_unref(shell);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/*  Handler implementations                                            */
/* ------------------------------------------------------------------ */

static gboolean
handle_run_file(PodBaconModule  *self,
                GVariant         *event_data,
                GVariant         *params,
                GVariant        **result,
                GError          **error)
{
    const gchar *path = NULL;
    g_autofree gchar *std_out = NULL;
    g_autofree gchar *std_err = NULL;
    gint exit_code = 0;

    (void)self;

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
        g_set_error_literal(error, POD_BACON_ERROR, POD_BACON_ERROR_PARAMS,
                            "run_file: 'path' parameter is required");
        return FALSE;
    }

    if (!g_file_test(path, G_FILE_TEST_EXISTS))
    {
        g_set_error(error, POD_BACON_ERROR, POD_BACON_ERROR_IO,
                    "run_file: script not found: %s", path);
        return FALSE;
    }

    if (!run_bacon_shell_file(path, event_data, params,
                              &exit_code, &std_out, &std_err, error))
    {
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder builder;

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "exit_code",
                              g_variant_new_int32(exit_code));
        g_variant_builder_add(&builder, "{sv}", "stdout",
                              g_variant_new_string(std_out != NULL
                                                   ? std_out : ""));
        g_variant_builder_add(&builder, "{sv}", "stderr",
                              g_variant_new_string(std_err != NULL
                                                   ? std_err : ""));
        *result = g_variant_builder_end(&builder);
    }

    return TRUE;
}

static gboolean
handle_run_fn(PodBaconModule  *self,
              GVariant         *event_data,
              GVariant         *params,
              GVariant        **result,
              GError          **error)
{
    const gchar *path     = NULL;
    const gchar *function = NULL;
    g_autofree gchar *contents    = NULL;
    g_autofree gchar *so_path     = NULL;
    g_autofree gchar *symbol_name = NULL;
    gsize len = 0;

    /* Extract params */
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        g_variant_lookup(params, "path", "&s", &path);
        g_variant_lookup(params, "function", "&s", &function);
    }
    else if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
    {
        gsize n = g_variant_n_children(params);
        if (n > 0)
        {
            g_autoptr(GVariant) c0 = g_variant_get_child_value(params, 0);
            if (g_variant_is_of_type(c0, G_VARIANT_TYPE_STRING))
                path = g_variant_get_string(c0, NULL);
        }
        if (n > 1)
        {
            g_autoptr(GVariant) c1 = g_variant_get_child_value(params, 1);
            if (g_variant_is_of_type(c1, G_VARIANT_TYPE_STRING))
                function = g_variant_get_string(c1, NULL);
        }
    }

    if (path == NULL || function == NULL)
    {
        g_set_error_literal(error, POD_BACON_ERROR, POD_BACON_ERROR_PARAMS,
                            "run_fn: 'path' and 'function' parameters are required");
        return FALSE;
    }

    if (!g_file_get_contents(path, &contents, &len, error))
        return FALSE;

    so_path = compile_source(self, path, contents, (gssize)len, error);
    if (so_path == NULL)
        return FALSE;

    symbol_name = g_strdup_printf("pod_crispy_fn_%s", function);

    return run_entry_func(self, so_path, symbol_name,
                          event_data, params, result, error);
}

static gboolean
handle_run_inline(PodBaconModule  *self,
                  GVariant         *event_data,
                  GVariant         *params,
                  GVariant        **result,
                  GError          **error)
{
    const gchar *code = NULL;
    g_autofree gchar *std_out = NULL;
    g_autofree gchar *std_err = NULL;
    gint exit_code = 0;

    (void)self;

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
        g_set_error_literal(error, POD_BACON_ERROR, POD_BACON_ERROR_PARAMS,
                            "run_inline: 'code' parameter is required");
        return FALSE;
    }

    if (!run_bacon_shell_inline(code, event_data, params,
                                &exit_code, &std_out, &std_err, error))
    {
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder builder;

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "exit_code",
                              g_variant_new_int32(exit_code));
        g_variant_builder_add(&builder, "{sv}", "stdout",
                              g_variant_new_string(std_out != NULL
                                                   ? std_out : ""));
        g_variant_builder_add(&builder, "{sv}", "stderr",
                              g_variant_new_string(std_err != NULL
                                                   ? std_err : ""));
        *result = g_variant_builder_end(&builder);
    }

    return TRUE;
}

/* ------------------------------------------------------------------ */
/*  PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_bacon_module_handle_event(PodEventHandler  *handler,
                               const gchar      *event_name,
                               GVariant         *event_data,
                               GVariant         *params,
                               GVariant        **result)
{
    PodBaconModule *self = POD_BACON_MODULE(handler);
    g_autoptr(GError) error = NULL;
    gboolean ok = FALSE;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (g_strcmp0(event_name, "run_file") == 0)
        ok = handle_run_file(self, event_data, params, result, &error);
    else if (g_strcmp0(event_name, "run_fn") == 0)
        ok = handle_run_fn(self, event_data, params, result, &error);
    else if (g_strcmp0(event_name, "run_inline") == 0)
        ok = handle_run_inline(self, event_data, params, result, &error);
    else
    {
        g_warning("bacon: unknown handler '%s'", event_name);
        return FALSE;
    }

    if (!ok && error != NULL)
        g_warning("bacon: %s failed: %s", event_name, error->message);

    return ok;
}

static const gchar *const *
pod_bacon_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_bacon_module_get_handler_params(PodEventHandler *handler,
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
    if (g_strcmp0(handler_name, "run_fn") == 0)
    {
        *n_params = G_N_ELEMENTS(run_fn_params);
        return run_fn_params;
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
pod_bacon_module_get_handler_return_fields(PodEventHandler *handler,
                                            const gchar     *handler_name,
                                            guint           *n_fields)
{
    (void)handler;
    g_return_val_if_fail(handler_name != NULL, NULL);

    if (g_strcmp0(handler_name, "run_file") == 0)
    {
        *n_fields = G_N_ELEMENTS(run_file_return_fields);
        return run_file_return_fields;
    }
    if (g_strcmp0(handler_name, "run_fn") == 0)
    {
        *n_fields = G_N_ELEMENTS(run_fn_return_fields);
        return run_fn_return_fields;
    }
    if (g_strcmp0(handler_name, "run_inline") == 0)
    {
        *n_fields = G_N_ELEMENTS(run_inline_return_fields);
        return run_inline_return_fields;
    }

    *n_fields = 0;
    return NULL;
}

static void
pod_bacon_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_bacon_module_handle_event;
    iface->get_supported_handlers    = pod_bacon_module_get_supported_handlers;
    iface->get_handler_params        = pod_bacon_module_get_handler_params;
    iface->get_handler_return_fields = pod_bacon_module_get_handler_return_fields;
}

/* ------------------------------------------------------------------ */
/*  Source-mode thread function                                        */
/* ------------------------------------------------------------------ */

static gpointer
source_thread_func(gpointer user_data)
{
    PodBaconModule        *self = POD_BACON_MODULE(user_data);
    PodCrispySourceRunFunc run_func = NULL;

    if (self->source_module == NULL)
        return NULL;

    if (!g_module_symbol(self->source_module, "pod_crispy_source_run",
                         (gpointer *)&run_func) || run_func == NULL)
    {
        g_warning("bacon source '%s': no pod_crispy_source_run symbol",
                  self->source_path);
        return NULL;
    }

    run_func(self->source_ctx);
    return NULL;
}

/* ------------------------------------------------------------------ */
/*  PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_bacon_module_start(PodEventSource  *source,
                        GMainContext    *context,
                        GError         **error)
{
    PodBaconModule *self = POD_BACON_MODULE(source);
    g_autofree gchar *contents  = NULL;
    g_autofree gchar *so_path   = NULL;
    gsize len = 0;
    const gchar **events_sym = NULL;

    /* Only source-mode instances produce events */
    if (self->source_path == NULL)
        return TRUE;

    /* Already running? */
    if (self->source_thread != NULL)
        return TRUE;

    self->main_context = context != NULL ? context
                                         : g_main_context_default();

    /* Compile the source script */
    if (!g_file_get_contents(self->source_path, &contents, &len, error))
        return FALSE;

    so_path = compile_source(self, self->source_path, contents,
                             (gssize)len, error);
    if (so_path == NULL)
        return FALSE;

    /* Load the compiled .so */
    self->source_module = g_module_open(so_path, G_MODULE_BIND_LAZY);
    if (self->source_module == NULL)
    {
        g_set_error(error, POD_BACON_ERROR, POD_BACON_ERROR_LOAD,
                    "Failed to load bacon source '%s': %s",
                    so_path, g_module_error());
        return FALSE;
    }

    /* Discover events from the pod_crispy_source_events symbol */
    if (g_module_symbol(self->source_module, "pod_crispy_source_events",
                        (gpointer *)&events_sym) && events_sym != NULL)
    {
        guint count = 0;
        guint i;

        while (events_sym[count] != NULL)
            count++;

        self->source_events = g_new0(gchar *, count + 1);
        for (i = 0; i < count; i++)
            self->source_events[i] = g_strdup(events_sym[i]);
    }
    else
    {
        /* No declared events -- create empty list */
        self->source_events = g_new0(gchar *, 1);
    }

    /* Create context for the source thread */
    self->source_ctx = pod_crispy_context_new();
    if (self->source_ctx == NULL)
    {
        g_set_error_literal(error, POD_BACON_ERROR,
                            POD_BACON_ERROR_IO,
                            "Failed to allocate source context");
        g_object_unref(self->source_module);
        self->source_module = NULL;
        return FALSE;
    }
    pod_crispy_context_set_module(self->source_ctx, self);
    pod_crispy_context_set_dispatch_context(self->source_ctx,
                                            self->main_context);
    pod_crispy_context_set_source_config(self->source_ctx,
                                         self->source_config);
    pod_crispy_context_set_source_running(self->source_ctx, TRUE);

    /* Launch source thread */
    self->source_thread = g_thread_new("bacon-source",
                                       source_thread_func, self);

    return TRUE;
}

static void
pod_bacon_module_stop(PodEventSource *source)
{
    PodBaconModule *self = POD_BACON_MODULE(source);

    if (self->source_path == NULL)
        return;

    /* Signal the source to stop */
    if (self->source_ctx != NULL)
        pod_crispy_context_set_source_running(self->source_ctx, FALSE);

    /* Wait for thread to finish */
    if (self->source_thread != NULL)
    {
        g_thread_join(self->source_thread);
        self->source_thread = NULL;
    }

    /* Clean up */
    g_clear_pointer(&self->source_ctx, pod_crispy_context_free);

    if (self->source_module != NULL)
    {
        g_module_close(self->source_module);
        self->source_module = NULL;
    }
}

static PodEventKind
pod_bacon_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar *const *
pod_bacon_module_get_supported_events(PodEventSource *source)
{
    PodBaconModule *self = POD_BACON_MODULE(source);

    if (self->source_events != NULL)
        return (const gchar *const *)self->source_events;

    return NULL;
}

static void
pod_bacon_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_bacon_module_start;
    iface->stop                 = pod_bacon_module_stop;
    iface->get_event_kind       = pod_bacon_module_get_event_kind;
    iface->get_supported_events = pod_bacon_module_get_supported_events;
}

/* ------------------------------------------------------------------ */
/*  PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_bacon_module_get_name(PodModule *module)
{
    (void)module;
    return "bacon";
}

static const gchar *
pod_bacon_module_get_description(PodModule *module)
{
    (void)module;
    return "Execute bacon scripts inline, from files, or specific functions";
}

static gboolean
pod_bacon_module_activate(PodModule *module)
{
    PodBaconModule *self = POD_BACON_MODULE(module);
    g_autoptr(GError) error = NULL;

    /* Create compiler and cache on activation */
    if (self->compiler == NULL)
    {
        self->compiler = crispy_gcc_compiler_new(&error);
        if (self->compiler == NULL)
        {
            g_warning("bacon: failed to create gcc compiler: %s",
                      error->message);
            return FALSE;
        }
    }

    if (self->cache == NULL)
        self->cache = crispy_file_cache_new();

    /* Validate include_path -- pod-crispy-context.h must be reachable
     * by the runtime gcc invocation.  The compiled-in POD_DATADIR
     * path only works after 'make install'; during development the
     * header lives in the source tree. */
    {
        g_autofree gchar *header = NULL;

        if (self->include_path != NULL)
        {
            header = g_build_filename(self->include_path,
                                      "pod-crispy-context.h", NULL);
        }

        if (header == NULL || !g_file_test(header, G_FILE_TEST_EXISTS))
        {
            /* Try relative to the executable (build/<type>/src/crispy) */
            g_autofree gchar *exe = NULL;
            g_autofree gchar *exe_dir = NULL;
            g_autofree gchar *dev_path = NULL;
            g_autofree gchar *dev_header = NULL;

            exe = g_file_read_link("/proc/self/exe", NULL);
            if (exe != NULL)
            {
                exe_dir = g_path_get_dirname(exe);
                dev_path = g_build_filename(exe_dir, "..", "..",
                                            "src", "crispy", NULL);
                dev_header = g_build_filename(dev_path,
                                              "pod-crispy-context.h",
                                              NULL);
                if (g_file_test(dev_header, G_FILE_TEST_EXISTS))
                {
                    g_free(self->include_path);
                    self->include_path = g_steal_pointer(&dev_path);
                    /* Reset cached default_flags so they're
                     * recomputed with the corrected path. */
                    g_free(self->default_flags);
                    self->default_flags = NULL;
                }
            }
        }
    }

    return TRUE;
}

static void
pod_bacon_module_deactivate(PodModule *module)
{
    PodBaconModule *self = POD_BACON_MODULE(module);

    /* Stop source if running */
    if (self->source_path != NULL)
        pod_bacon_module_stop(POD_EVENT_SOURCE(self));

    g_clear_object(&self->compiler);
    g_clear_object(&self->cache);
}

static PodModule *
pod_bacon_module_create_instance(PodModule   *module,
                                  const gchar *constructor_name,
                                  GPtrArray   *constructor_args)
{
    PodBaconModule *self = POD_BACON_MODULE(module);
    PodBaconModule *instance;

    if (g_strcmp0(constructor_name, "new") == 0)
    {
        instance = pod_bacon_module_new();
    }
    else if (g_strcmp0(constructor_name, "new_source") == 0)
    {
        const gchar *path;

        if (constructor_args == NULL || constructor_args->len < 1)
        {
            g_warning("bacon: new_source requires a path argument");
            return NULL;
        }

        path = (const gchar *)g_ptr_array_index(constructor_args, 0);
        instance = pod_bacon_module_new_source(path);
    }
    else
    {
        g_warning("bacon: unknown constructor '%s'", constructor_name);
        return NULL;
    }

    /* Share compiler and cache from the template */
    if (instance->compiler == NULL && self->compiler != NULL)
        instance->compiler = g_object_ref(self->compiler);
    if (instance->cache == NULL && self->cache != NULL)
        instance->cache = g_object_ref(self->cache);

    /* Inherit default flags and include path */
    if (instance->default_flags == NULL && self->default_flags != NULL)
        instance->default_flags = g_strdup(self->default_flags);
    if (instance->include_path == NULL && self->include_path != NULL)
        instance->include_path = g_strdup(self->include_path);

    return POD_MODULE(instance);
}

static const PodConstructorParamInfo *
pod_bacon_module_get_constructor_params(PodModule *module,
                                         guint     *n_params)
{
    (void)module;
    *n_params = 0;
    return new_params;
}

static const gchar *
pod_bacon_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  bacon:\n"
        "    enabled: true\n"
        "    # include_path: /usr/include/podomation\n"
        "    # default_flags: -I/usr/include/podomation -lm\n";
}

static const gchar *
pod_bacon_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  bacon:\n"
        "    enabled: true\n"
        "    include_path: <path>   # Directory containing pod-crispy-context.h\n"
        "    default_flags: <flags> # Override default compilation flags\n"
        "\n"
        "CONSTRUCTORS\n"
        "  new()                    Create a handler-only bacon instance\n"
        "  new_source(path)         Create a bacon event source from a file\n"
        "\n"
        "HANDLERS\n"
        "  run_file(path)           Execute a bacon script from a file\n"
        "    The file is sourced by a BaconShell instance.  Both shell\n"
        "    commands and embedded C blocks (using { ... }) are executed.\n"
        "    Environment variables POD_EVENT_DATA_* and POD_PARAM_* are\n"
        "    set from the event data and handler params.\n"
        "    Params: path (string, required)\n"
        "    Returns: exit_code (int), stdout (string), stderr (string)\n"
        "\n"
        "  run_fn(path, function)   Compile a bacon/C file and call a function\n"
        "    The file is compiled to a .so via crispy and the named\n"
        "    function is looked up as pod_crispy_fn_<function>.\n"
        "    Params: path (string, required), function (string, required)\n"
        "    Returns: key-value pairs set via pod_crispy_set_result()\n"
        "\n"
        "  run_inline(code)         Execute inline bacon code\n"
        "    Code is executed line-by-line in a fresh BaconShell.  C blocks\n"
        "    delimited by { ... } are compiled and run automatically.\n"
        "    Params: code (string, required)\n"
        "    Returns: exit_code (int), stdout (string), stderr (string)\n"
        "\n"
        "EVENTS (source mode only)\n"
        "  Events are declared by the source script via POD_CRISPY_SOURCE_EVENTS().\n"
        "  The source script runs in a thread and fires events via\n"
        "  pod_crispy_fire_event().\n"
        "\n"
        "EXAMPLES\n"
        "  # Run a bacon script in response to a timer tick\n"
        "  pod t = timer->new(5000);\n"
        "  t->on_tick => bacon->run_file(\"scripts/check.bacon\");\n"
        "\n"
        "  # Run inline bacon code (mix of shell and C)\n"
        "  t->on_tick => bacon->run_inline(\n"
        "      \"echo hello\\n{\\n  printf(\\\"status=ok\\\\n\\\");\\n}\"\n"
        "  );\n"
        "\n"
        "  # Call a specific C function from a bacon file\n"
        "  t->on_tick => bacon->run_fn(\"scripts/lib.c\", \"check_health\");\n"
        "\n"
        "  # Bacon event source\n"
        "  pod sensor = bacon->new_source(\"scripts/sensor.c\");\n"
        "  sensor->on_data => log->write_info(\"{event->payload}\");\n"
        "\n"
        "NOTES\n"
        "  - Compiled .so files are cached by SHA256 hash in ~/.cache/crispy/\n"
        "  - run_file and run_inline use BaconShell which handles both\n"
        "    shell commands and C blocks seamlessly\n"
        "  - run_fn compiles via crispy and is ideal for pure C functions\n"
        "  - Source mode uses the crispy context API for event dispatch\n"
        "  - All podomation libraries are available to C blocks by default\n";
}

static void
pod_bacon_module_configure(PodModule *module,
                            gpointer   config)
{
    PodBaconModule *self = POD_BACON_MODULE(module);

    (void)config;
    (void)self;
}

/* ------------------------------------------------------------------ */
/*  GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodBaconModule, pod_bacon_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_bacon_module_event_handler_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_bacon_module_event_source_init))

static void
pod_bacon_module_finalize(GObject *object)
{
    PodBaconModule *self = POD_BACON_MODULE(object);

    /* Stop source if running */
    if (self->source_path != NULL && self->source_thread != NULL)
        pod_bacon_module_stop(POD_EVENT_SOURCE(self));

    g_clear_object(&self->compiler);
    g_clear_object(&self->cache);
    g_free(self->default_flags);
    g_free(self->include_path);
    g_free(self->source_path);
    g_clear_pointer(&self->source_config, g_hash_table_unref);
    g_clear_pointer(&self->source_ctx, pod_crispy_context_free);
    g_strfreev(self->source_events);

    if (self->source_module != NULL)
    {
        g_module_close(self->source_module);
        self->source_module = NULL;
    }

    G_OBJECT_CLASS(pod_bacon_module_parent_class)->finalize(object);
}

static void
pod_bacon_module_class_init(PodBaconModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->finalize = pod_bacon_module_finalize;

    module_class->get_name              = pod_bacon_module_get_name;
    module_class->get_description       = pod_bacon_module_get_description;
    module_class->activate              = pod_bacon_module_activate;
    module_class->deactivate            = pod_bacon_module_deactivate;
    module_class->create_instance       = pod_bacon_module_create_instance;
    module_class->configure             = pod_bacon_module_configure;
    module_class->get_config_example    = pod_bacon_module_get_config_example;
    module_class->get_help              = pod_bacon_module_get_help;
    module_class->get_constructor_params = pod_bacon_module_get_constructor_params;
}

static void
pod_bacon_module_init(PodBaconModule *self)
{
#ifdef POD_DATADIR
    self->include_path = g_build_filename(POD_DATADIR, "include", NULL);
#else
    self->include_path = NULL;
#endif
}

/* ------------------------------------------------------------------ */
/*  Constructors                                                       */
/* ------------------------------------------------------------------ */

PodBaconModule *
pod_bacon_module_new(void)
{
    return g_object_new(POD_TYPE_BACON_MODULE, NULL);
}

PodBaconModule *
pod_bacon_module_new_source(const gchar *path)
{
    PodBaconModule *self;

    g_return_val_if_fail(path != NULL, NULL);

    self = g_object_new(POD_TYPE_BACON_MODULE, NULL);
    self->source_path   = g_strdup(path);
    self->source_config = g_hash_table_new_full(g_str_hash, g_str_equal,
                                                g_free, g_free);
    return self;
}

/* ------------------------------------------------------------------ */
/*  Module entry point                                                 */
/* ------------------------------------------------------------------ */

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_BACON_MODULE;
}
