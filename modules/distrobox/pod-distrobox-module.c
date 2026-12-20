/*
 * pod-distrobox-module.c - distrobox container management module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Provides the "distrobox" handler module: create, start, stop, remove,
 * exec, list and exists over the distrobox CLI.
 *
 * A distrobox container is an ordinary podman container, so the existing
 * "container" module can already watch one and start or stop it.  What it
 * cannot do is *make* one: distrobox's whole value is the host
 * integration -- the matching uid, the shared sockets, the host's
 * binaries reachable through distrobox-host-exec -- and every bit of that
 * is decided by flags at creation time, which the Podman REST API has no
 * way to express.  So this module drives the CLI rather than the API, the
 * way the shell and process modules already do.
 *
 * The distinction worth carrying into any caller: distrobox mounts the
 * invoking user's home directory unless told otherwise.  That is the
 * point of the tool and it is also a very large blast radius, so `home`
 * is a first-class parameter of create() rather than something a caller
 * has to know to pass in `flags`.
 */

#include <podomation.h>

#include "pod-distrobox-module.h"

/* ------------------------------------------------------------------ */
/* PodDistroboxModule instance                                        */
/* ------------------------------------------------------------------ */

struct _PodDistroboxModule
{
    PodModule parent_instance;
};

/* Supported handler names */
static const gchar *const supported_handlers[] = {
    "create",
    "start",
    "stop",
    "remove",
    "exec",
    "list",
    "exists",
    NULL
};

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

/*
 * A handler's arguments arrive one of two ways, and a module that reads
 * only one of them silently receives nothing.
 *
 * From the DSL they are a positional tuple, padded with empty strings to
 * the width the module declared -- so an omitted optional parameter is
 * "" rather than absent, and storing that would hand distrobox an empty
 * --image or an empty --home, neither of which means "use the default".
 *
 * From a C caller they are an a{sv} keyed by the same names.  This module
 * read only the tuple, so every argument from such a caller was dropped
 * and each action refused for a missing required parameter -- a refusal
 * that names the argument rather than the marshalling, which sends
 * whoever reads it to look at the wrong thing entirely.  The container
 * module has accepted both since it was written; there was never a
 * reason for the two to disagree.
 *
 * Both forms, so the index and the key are given together at every call
 * site and a new parameter cannot be added to one and not the other.
 */
static const gchar *
param_string(GVariant *params, gsize index, const gchar *key)
{
    GVariant    *child;
    const gchar *value = NULL;

    if (params == NULL)
        return NULL;

    if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        if (key == NULL || !g_variant_lookup(params, key, "&s", &value))
            return NULL;

        return (value != NULL && *value == '\0') ? NULL : value;
    }

    if (!g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
        return NULL;

    if (index >= g_variant_n_children(params))
        return NULL;

    child = g_variant_get_child_value(params, index);

    if (g_variant_is_of_type(child, G_VARIANT_TYPE_STRING))
        value = g_variant_get_string(child, NULL);

    g_variant_unref(child);

    if (value != NULL && *value == '\0')
        return NULL;

    return value;
}

/*
 * Where distrobox is, or NULL with a refusal that names the package.
 *
 * A missing binary must not read as "the box is not there": that sends
 * whoever is looking to inspect podman rather than to install anything.
 */
static gchar *
find_distrobox(GError **error)
{
    gchar *path;

    path = g_find_program_in_path("distrobox");

    if (path == NULL)
    {
        g_set_error_literal(error, G_SPAWN_ERROR, G_SPAWN_ERROR_NOENT,
                            "distrobox is not on PATH. Install the "
                            "'distrobox' package; it needs podman (or "
                            "docker) as well, which it drives.");
    }

    return path;
}

/*
 * Runs a distrobox command line and returns stdout/stderr/exit_code.
 *
 * Never a shell: the argv is passed through, so a value carrying a
 * semicolon or a backtick is an argument and not a second command.  The
 * one place a shell appears is inside exec(), where it is the *guest's*
 * shell and running it is the point.
 *
 * @timeout_seconds of 0 waits for ever, which every action but a bounded
 * exec() does.  At the deadline distrobox is killed with its whole
 * process group and the pipe reads are cancelled, through
 * pod_subprocess_run_sync_full().  This used to be a g_spawn_sync() with
 * no deadline at all, so a caller holding its own deadline (clawtilla's
 * computer backend) could only stop waiting: distrobox and the command
 * under it ran on, holding their pipes and the thread that waited on
 * them (VENTURE #725).
 *
 * @result is set on a timeout too, with "timed_out" "true", so a caller
 * can tell a command that overran from one that could not be started.
 */
/*
 * The most stdout and stderr together keep, as the container module
 * caps an exec's output. Without it the only bound was time: an
 * agent's `cat /dev/urandom | base64` in a distrobox computer grew the
 * engine's heap until the caller's deadline, and with no deadline for
 * ever (VENTURE #910). Not const, so the single-TU test can lower it.
 */
static gsize distrobox_max_output_bytes = 256 * 1024 * 1024;

static gboolean
run_distrobox(GPtrArray  *argv,
              guint       timeout_seconds,
              GVariant  **result,
              GError    **error)
{
    GVariantBuilder  rb;
    gchar           *out = NULL;
    gchar           *err = NULL;
    gint             exit_status = -1;
    guint            timeout_ms;
    gboolean         ran;
    gboolean         timed_out = FALSE;
    gboolean         truncated = FALSE;
    GError          *local_error = NULL;

    g_ptr_array_add(argv, NULL);

    timeout_ms = (timeout_seconds == 0) ? POD_SUBPROCESS_NO_TIMEOUT
                                        : timeout_seconds * 1000;

    /*
     * Lossy rather than strict: exec() runs whatever the caller wrote,
     * and `cat` of a binary is still an answer.  The string reaches a
     * GVariant through pod_variant_new_string_lossy() either way.
     */
    ran = pod_subprocess_run_sync_capped((const gchar *const *)argv->pdata,
                                         NULL, timeout_ms, TRUE,
                                         distrobox_max_output_bytes,
                                         &out, &err, &exit_status,
                                         &truncated, &local_error);

    if (!ran)
    {
        timed_out = g_error_matches(local_error, POD_ERROR,
                                    POD_ERROR_SUBPROCESS_TIMEOUT);

        g_propagate_error(error, local_error);

        /* Not started at all: there is no command to report on. */
        if (!timed_out)
        {
            if (result != NULL)
                *result = NULL;

            return FALSE;
        }

        g_clear_pointer(&out, g_free);
        g_clear_pointer(&err, g_free);
        exit_status = -1;
    }

    if (out != NULL)
        g_strchomp(out);

    /*
     * exit_code is -1 for a box killed by a signal, the deadline's
     * included: a box killed mid-command has not merely returned
     * non-zero, and a caller testing for 0 must not read it as success.
     */
    g_variant_builder_init(&rb, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&rb, "{sv}", "stdout",
                          pod_variant_new_string_lossy(out != NULL ? out : ""));
    g_variant_builder_add(&rb, "{sv}", "stderr",
                          pod_variant_new_string_lossy(err != NULL ? err : ""));
    g_variant_builder_add(&rb, "{sv}", "exit_code",
                          g_variant_new_int32(exit_status));
    g_variant_builder_add(&rb, "{sv}", "timed_out",
                          pod_variant_new_string_lossy(timed_out ? "true"
                                                                 : "false"));
    g_variant_builder_add(&rb, "{sv}", "truncated",
                          pod_variant_new_string_lossy(truncated ? "true"
                                                                 : "false"));

    if (result != NULL)
        *result = g_variant_ref_sink(g_variant_builder_end(&rb));
    else
        g_variant_builder_clear(&rb);

    g_free(out);
    g_free(err);

    return ran && exit_status == 0;
}

/*
 * exec()'s timeout, in seconds.  Empty and "0" are no deadline; anything
 * that is not a whole number is refused rather than read as 0, because a
 * typo silently becoming "wait for ever" is the failure this parameter
 * exists to prevent.
 */
static gboolean
parse_timeout(const gchar *text,
              guint       *timeout_seconds)
{
    guint64 value = 0;

    *timeout_seconds = 0;

    if (text == NULL)
        return TRUE;

    if (!g_ascii_string_to_unsigned(text, 10, 0, G_MAXUINT / 1000, &value,
                                    NULL))
        return FALSE;

    *timeout_seconds = (guint)value;
    return TRUE;
}

/*
 * The names in `distrobox list` output.
 *
 * The table is `ID | NAME | STATUS | IMAGE` with a header row, and
 * --no-color is passed so the fields are not wrapped in escape
 * sequences that would end up inside the name.
 */
static GVariant *
parse_list_names(const gchar *listing)
{
    GVariantBuilder   nb;
    gchar           **lines;
    gsize             i;

    g_variant_builder_init(&nb, G_VARIANT_TYPE_STRING_ARRAY);

    lines = g_strsplit(listing != NULL ? listing : "", "\n", -1);

    for (i = 0; lines[i] != NULL; i++)
    {
        gchar **fields;

        if (lines[i][0] == '\0')
            continue;

        /* The header, which names no box. */
        if (g_str_has_prefix(lines[i], "ID"))
            continue;

        fields = g_strsplit(lines[i], "|", -1);

        if (g_strv_length(fields) >= 2)
        {
            g_strstrip(fields[1]);

            if (fields[1][0] != '\0')
                g_variant_builder_add(&nb, "@s", pod_variant_new_string_lossy(fields[1]));
        }

        g_strfreev(fields);
    }

    g_strfreev(lines);

    return g_variant_builder_end(&nb);
}

/*
 * Splits a whitespace-separated list into separate argv entries.
 *
 * Used for `packages`, `volumes` and `flags`, each of which is naturally
 * a list and arrives from the DSL as one string.  g_shell_parse_argv
 * rather than g_strsplit, so a volume with a space in its path can be
 * quoted and survive.
 */
static void
append_split(GPtrArray *argv, const gchar *flag, const gchar *value)
{
    gchar  **parts = NULL;
    gint     n = 0;
    gint     i;

    if (value == NULL)
        return;

    if (!g_shell_parse_argv(value, &n, &parts, NULL))
    {
        g_ptr_array_add(argv, g_strdup(flag));
        g_ptr_array_add(argv, g_strdup(value));
        return;
    }

    for (i = 0; i < n; i++)
    {
        g_ptr_array_add(argv, g_strdup(flag));
        g_ptr_array_add(argv, g_strdup(parts[i]));
    }

    g_strfreev(parts);
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

/*
 * The command line an action becomes, built without running anything.
 *
 * Separate from handle_event() so it can be asserted on with no
 * distrobox installed, which is the only way the interesting parts get
 * covered: whether --home is passed at all decides between a box with a
 * home of its own and one holding the operator's entire home directory,
 * and the two are indistinguishable afterwards from anything except the
 * argv. clawtilla's own VM backend factored its ssh argv out for the
 * same reason.
 *
 * @program is passed in rather than looked up here so a test does not
 * need distrobox on PATH to check what would be run.
 *
 * Returns: (transfer full) (nullable): the argv, not NULL-terminated,
 *   or %NULL when the parameters do not make an action
 */
static GPtrArray *
pod_distrobox_build_argv(const gchar *program,
                         const gchar *event_name,
                         GVariant    *params)
{
    GPtrArray   *argv;
    const gchar *name;

    argv = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(argv, g_strdup(program));

    /*
     * Every action but list() names a box, and the check happens before
     * anything is spawned.  Getting this wrong is not a no-op: distrobox
     * with no --name operates on a box actually called "my-distrobox",
     * so a missing name would quietly manage somebody else's container
     * rather than fail.
     */
    name = param_string(params, 0, "name");

    if (name == NULL && g_strcmp0(event_name, "list") != 0)
    {
        g_warning("Distrobox: %s needs the name of a box", event_name);
        g_ptr_array_unref(argv);
        return NULL;
    }

    if (g_strcmp0(event_name, "create") == 0)
    {
        const gchar *image    = param_string(params, 1, "image");
        const gchar *home     = param_string(params, 2, "home");
        const gchar *packages = param_string(params, 3, "packages");
        const gchar *volumes  = param_string(params, 4, "volumes");
        const gchar *flags    = param_string(params, 5, "flags");
        const gchar *init     = param_string(params, 6, "init");

        g_ptr_array_add(argv, g_strdup("create"));
        g_ptr_array_add(argv, g_strdup("--yes"));
        g_ptr_array_add(argv, g_strdup("--name"));
        g_ptr_array_add(argv, g_strdup(name));

        if (image != NULL)
        {
            g_ptr_array_add(argv, g_strdup("--image"));
            g_ptr_array_add(argv, g_strdup(image));
        }

        /*
         * Without --home the box gets the invoking user's real home.
         * That is distrobox behaving as designed and it is also the
         * whole confinement question, so it is a named parameter here
         * rather than something to be remembered as a flag.
         */
        if (home != NULL)
        {
            g_ptr_array_add(argv, g_strdup("--home"));
            g_ptr_array_add(argv, g_strdup(home));
        }

        append_split(argv, "--additional-packages", packages);
        append_split(argv, "--volume", volumes);
        append_split(argv, "--additional-flags", flags);

        if (g_strcmp0(init, "true") == 0)
            g_ptr_array_add(argv, g_strdup("--init"));

        return argv;
    }

    if (g_strcmp0(event_name, "start") == 0)
    {
        /*
         * distrobox has no `start`: entering a box brings it up, and
         * running `true` in it is how distrobox's own scripts do this.
         * Going to podman directly would work and would be a second
         * answer to "which container manager is this box in", which the
         * box itself already knows.
         */
        g_ptr_array_add(argv, g_strdup("enter"));
        g_ptr_array_add(argv, g_strdup("--no-tty"));
        g_ptr_array_add(argv, g_strdup(name));
        g_ptr_array_add(argv, g_strdup("--"));
        g_ptr_array_add(argv, g_strdup("true"));
        return argv;
    }

    if (g_strcmp0(event_name, "stop") == 0)
    {
        g_ptr_array_add(argv, g_strdup("stop"));
        g_ptr_array_add(argv, g_strdup("--yes"));
        g_ptr_array_add(argv, g_strdup(name));
        return argv;
    }

    if (g_strcmp0(event_name, "remove") == 0)
    {
        g_ptr_array_add(argv, g_strdup("rm"));
        g_ptr_array_add(argv, g_strdup("--force"));
        g_ptr_array_add(argv, g_strdup(name));
        return argv;
    }

    if (g_strcmp0(event_name, "exec") == 0)
    {
        const gchar *command = param_string(params, 1, "command");

        if (command == NULL)
        {
            g_warning("Distrobox: exec needs a command");
            g_ptr_array_unref(argv);
            return NULL;
        }

        /*
         * Through the guest's own shell, deliberately.  A caller that
         * wants argv semantics quotes each argument before joining --
         * which is what clawtilla's computer backends do -- and a caller
         * that wants a pipeline gets one.  Handing the argv straight to
         * distrobox instead would make `cd x && y` impossible to express
         * and would differ from every other computer backend.
         */
        g_ptr_array_add(argv, g_strdup("enter"));
        g_ptr_array_add(argv, g_strdup("--no-tty"));
        g_ptr_array_add(argv, g_strdup(name));
        g_ptr_array_add(argv, g_strdup("--"));
        g_ptr_array_add(argv, g_strdup("sh"));
        g_ptr_array_add(argv, g_strdup("-c"));
        g_ptr_array_add(argv, g_strdup(command));
        return argv;
    }

    /* list, exists */
    g_ptr_array_add(argv, g_strdup("list"));
    g_ptr_array_add(argv, g_strdup("--no-color"));

    return argv;
}

static gboolean
pod_distrobox_module_handle_event(PodEventHandler  *handler,
                                  const gchar      *event_name,
                                  GVariant         *event_data,
                                  GVariant         *params,
                                  GVariant        **result)
{
    GPtrArray   *argv;
    GError      *err = NULL;
    g_autofree gchar *program = NULL;
    const gchar *name;
    guint        timeout_seconds = 0;
    gboolean     ok;

    (void)handler;
    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (!g_strv_contains(supported_handlers, event_name))
    {
        g_warning("Distrobox: unsupported event '%s'", event_name);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    program = find_distrobox(&err);

    if (program == NULL)
    {
        g_warning("Distrobox: %s", err->message);
        g_clear_error(&err);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    argv = pod_distrobox_build_argv(program, event_name, params);

    if (argv == NULL)
    {
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    name = param_string(params, 0, "name");

    /* Only exec() takes a deadline; the rest wait as they always have. */
    if (g_strcmp0(event_name, "exec") == 0 &&
        !parse_timeout(param_string(params, 2, "timeout"), &timeout_seconds))
    {
        g_warning("Distrobox: exec's timeout must be a whole number of "
                  "seconds, not '%s'", param_string(params, 2, "timeout"));
        g_ptr_array_unref(argv);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    ok = run_distrobox(argv, timeout_seconds, result, &err);

    if (err != NULL)
    {
        g_warning("Distrobox: %s failed: %s", event_name, err->message);
        g_clear_error(&err);
    }

    g_ptr_array_unref(argv);

    /*
     * list() and exists() answer *about* the boxes rather than reporting
     * a command, so their result carries the parsed names -- and exists
     * reports a state rather than a failure: a box that is not there is
     * a true answer to the question asked, not an error.
     */
    if (result != NULL && *result != NULL &&
        (g_strcmp0(event_name, "list") == 0 ||
         g_strcmp0(event_name, "exists") == 0))
    {
        GVariantBuilder  rb;
        GVariantIter     iter;
        GVariant        *listing;
        GVariant        *names;
        const gchar     *key;
        GVariant        *value;
        const gchar     *out = "";
        gboolean         found = FALSE;

        listing = g_variant_lookup_value(*result, "stdout",
                                         G_VARIANT_TYPE_STRING);

        if (listing != NULL)
            out = g_variant_get_string(listing, NULL);

        names = g_variant_ref_sink(parse_list_names(out));

        g_variant_builder_init(&rb, G_VARIANT_TYPE_VARDICT);
        g_variant_iter_init(&iter, *result);

        while (g_variant_iter_next(&iter, "{&sv}", &key, &value))
        {
            g_variant_builder_add(&rb, "{@sv}", pod_variant_new_string_lossy(key), value);
            g_variant_unref(value);
        }

        g_variant_builder_add(&rb, "{sv}", "names", names);

        if (g_strcmp0(event_name, "exists") == 0)
        {
            GVariantIter  scan;
            const gchar  *candidate;

            g_variant_iter_init(&scan, names);

            while (g_variant_iter_next(&scan, "&s", &candidate))
            {
                if (g_strcmp0(candidate, name) == 0)
                {
                    found = TRUE;
                    break;
                }
            }

            /*
             * Stored as the string "true"/"false" rather than a boolean,
             * because that is what a `where` clause in the DSL compares
             * against.
             *
             * Only when `distrobox list` itself succeeded. It used to be
             * "false", and a success, whatever list exited with: a
             * broken podman or a locked store read as "there is no such
             * box", which a caller acts on by creating one. A list that
             * failed has not said, so exists fails too, with list's
             * stderr in the result (VENTURE #910).
             */
            if (ok)
                g_variant_builder_add(&rb, "{sv}", "exists",
                                      pod_variant_new_string_lossy(
                                          found ? "true" : "false"));
        }

        g_variant_unref(names);

        if (listing != NULL)
            g_variant_unref(listing);

        g_variant_unref(*result);
        *result = g_variant_ref_sink(g_variant_builder_end(&rb));
    }

    return ok;
}

static const gchar *const *
pod_distrobox_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_distrobox_module_get_handler_params(PodEventHandler  *self,
                                        const gchar      *handler_name,
                                        guint            *n_params)
{
    static const PodHandlerParamInfo create_params[] = {
        { "name", "string", "Name of the box to create", TRUE },
        { "image", "string",
          "Container image; distrobox's own default when empty", FALSE },
        { "home", "string",
          "HOME inside the box. Empty shares the invoking user's real "
          "home, which is distrobox's default and its largest exposure",
          FALSE },
        { "packages", "string",
          "Packages to install during setup, whitespace separated", FALSE },
        { "volumes", "string",
          "Extra volumes, whitespace separated, each src:dst[:opts]",
          FALSE },
        { "flags", "string",
          "Extra flags passed through to the container manager", FALSE },
        { "init", "string",
          "\"true\" to run an init system (systemd) inside the box",
          FALSE }
    };
    static const PodHandlerParamInfo name_params[] = {
        { "name", "string", "Name of the box", TRUE }
    };
    static const PodHandlerParamInfo exec_params[] = {
        { "name", "string", "Name of the box", TRUE },
        { "command", "string",
          "Command line, run through the guest's shell", TRUE },
        { "timeout", "string",
          "Seconds before distrobox and everything it started are killed; "
          "empty or 0 waits for ever", FALSE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "create") == 0)
    {
        *n_params = G_N_ELEMENTS(create_params);
        return create_params;
    }

    if (g_strcmp0(handler_name, "exec") == 0)
    {
        *n_params = G_N_ELEMENTS(exec_params);
        return exec_params;
    }

    if (g_strcmp0(handler_name, "start") == 0 ||
        g_strcmp0(handler_name, "stop") == 0 ||
        g_strcmp0(handler_name, "remove") == 0 ||
        g_strcmp0(handler_name, "exists") == 0)
    {
        *n_params = G_N_ELEMENTS(name_params);
        return name_params;
    }

    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_distrobox_module_get_handler_return_fields(PodEventHandler  *self,
                                               const gchar      *handler_name,
                                               guint            *n_fields)
{
    static const PodHandlerReturnInfo common_fields[] = {
        { "stdout", "string", "Captured standard output, trailing newlines stripped" },
        { "stderr", "string", "Captured standard error" },
        { "exit_code", "integer", "Exit status of the distrobox command" }
    };
    static const PodHandlerReturnInfo exec_fields[] = {
        { "stdout", "string", "Captured standard output, trailing newlines stripped" },
        { "stderr", "string", "Captured standard error" },
        { "exit_code", "integer",
          "Exit status of the distrobox command; -1 when it was killed" },
        { "timed_out", "boolean",
          "\"true\" when the timeout killed it with its process group" },
        { "truncated", "boolean",
          "\"true\" when the output reached 256 MiB and it was killed" }
    };
    static const PodHandlerReturnInfo list_fields[] = {
        { "stdout", "string", "The raw listing" },
        { "stderr", "string", "Captured standard error" },
        { "exit_code", "integer", "Exit status of the distrobox command" },
        { "names", "string list", "The name of every box" }
    };
    static const PodHandlerReturnInfo exists_fields[] = {
        { "stdout", "string", "The raw listing" },
        { "stderr", "string", "Captured standard error" },
        { "exit_code", "integer", "Exit status of the distrobox command" },
        { "names", "string list", "The name of every box" },
        { "exists", "boolean",
          "\"true\" when a box of that name is there; absent, and the "
          "call failed, when distrobox list itself failed" }
    };

    (void)self;

    if (g_strcmp0(handler_name, "list") == 0)
    {
        *n_fields = G_N_ELEMENTS(list_fields);
        return list_fields;
    }

    if (g_strcmp0(handler_name, "exists") == 0)
    {
        *n_fields = G_N_ELEMENTS(exists_fields);
        return exists_fields;
    }

    if (g_strcmp0(handler_name, "exec") == 0)
    {
        *n_fields = G_N_ELEMENTS(exec_fields);
        return exec_fields;
    }

    *n_fields = G_N_ELEMENTS(common_fields);
    return common_fields;
}

static void
pod_distrobox_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_distrobox_module_handle_event;
    iface->get_supported_handlers    = pod_distrobox_module_get_supported_handlers;
    iface->get_handler_params        = pod_distrobox_module_get_handler_params;
    iface->get_handler_return_fields = pod_distrobox_module_get_handler_return_fields;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_distrobox_module_get_name(PodModule *module)
{
    (void)module;
    return "distrobox";
}

static const gchar *
pod_distrobox_module_get_description(PodModule *module)
{
    (void)module;
    return "distrobox container management: create, start, stop, remove, "
           "exec, list";
}

static const gchar *
pod_distrobox_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  distrobox:\n"
        "    enabled: true\n";
}

static const gchar *
pod_distrobox_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  distrobox:\n"
        "    enabled: true        # No configuration is required; the module\n"
        "                         # finds distrobox on PATH\n"
        "\n"
        "CONSTRUCTOR\n"
        "  None. distrobox is a handler-only module, called as\n"
        "  distrobox->action(...).\n"
        "\n"
        "EVENTS (source)\n"
        "  None. A distrobox container is an ordinary podman container, so\n"
        "  the `container` module's lifecycle events already cover one.\n"
        "\n"
        "HANDLERS\n"
        "  create   Create a box\n"
        "    Params: name (required), image, home, packages, volumes,\n"
        "            flags, init\n"
        "  start    Bring a box up (distrobox enters it and runs true)\n"
        "    Params: name (required)\n"
        "  stop     Stop a box\n"
        "    Params: name (required)\n"
        "  remove   Delete a box\n"
        "    Params: name (required)\n"
        "  exec     Run a command line in a box, through the guest's shell\n"
        "    Params: name (required), command (required), timeout\n"
        "  list     Every box on this machine\n"
        "    Params: none\n"
        "  exists   Whether a named box is there\n"
        "    Params: name (required)\n"
        "\n"
        "  All of them return stdout, stderr and exit_code. list and exists\n"
        "  add names (a string list); exists adds exists (\"true\"/\"false\");\n"
        "  exec adds timed_out (\"true\"/\"false\").\n"
        "\n"
        /*
         * Every line below comes back "Configuration is valid." from
         * podomation's own validator, and every event and handler name
         * in it was checked against help-module.  What was here before
         * named a module that does not exist (timer_event), used an
         * `as r` capture the parser has never had, and bound on_tick on
         * a cron pod -- which emits on_schedule only, so it validated
         * clean and would never once have fired.
         */
        "EXAMPLES\n"
        "  # Make a box the first time the engine comes up\n"
        "  pod boot = engine->new();\n"
        "  res have := boot->on_startup => distrobox->exists(\"builder\");\n"
        "  boot->on_startup where have->exists == \"false\" =>\n"
        "    distrobox->create(\"builder\", \"registry.fedoraproject.org/fedora-toolbox:latest\",\n"
        "                      \"/var/lib/boxes/builder\", \"gcc make git\");\n"
        "\n"
        "  # Run something in it and read the output back\n"
        "  pod nightly = cron->new(\"0 3 * * *\");\n"
        "  res built := nightly->on_schedule => distrobox->exec(\"builder\", \"cd /src && make\");\n"
        "  nightly->on_schedule => print->string_line(\"build said: {built->stdout}\");\n"
        "\n"
        "NOTES\n"
        "  - distrobox mounts the invoking user's home directory unless\n"
        "    `home` says otherwise. That is the tool working as designed\n"
        "    and it is also the whole confinement question: a box left at\n"
        "    the default can read and write everything that user can,\n"
        "    including their ssh keys and shell configuration. Pass a home\n"
        "    of its own to anything that does not need theirs.\n"
        "  - exec runs its command through the guest's shell, so pipes,\n"
        "    redirection and `&&` work. A caller wanting argv semantics\n"
        "    should quote each argument before joining them.\n"
        "  - exec's timeout is in seconds; empty or 0 waits for ever. At\n"
        "    the deadline distrobox is killed with its whole process\n"
        "    group, the call returns with timed_out \"true\" and\n"
        "    exit_code -1, and nothing it started on this side is left\n"
        "    running. The command inside the box is the container\n"
        "    runtime's child, not ours, so a guest process that ignores\n"
        "    its closed pipes can outlive the deadline there.\n"
        "  - exec keeps at most 256 MiB of output. Past that distrobox is\n"
        "    killed with its group and the call returns what was kept,\n"
        "    with truncated \"true\" and exit_code -1.\n"
        "  - exists fails, rather than answering \"false\", when\n"
        "    `distrobox list` itself fails: a broken podman is not a\n"
        "    missing box.\n"
        "  - A missing distrobox binary is reported as such, naming the\n"
        "    package. It is not the same condition as a missing box, and\n"
        "    reading it that way sends people to inspect podman.\n"
        "  - This module creates boxes; it emits no events. Watch a box's\n"
        "    lifecycle with the `container` module, which sees it as the\n"
        "    podman container it is.\n"
        "  - `start` has no distrobox verb behind it: distrobox brings a\n"
        "    box up by entering it, so start enters and runs true.\n";
}

static gboolean
pod_distrobox_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_distrobox_module_deactivate(PodModule *module)
{
    (void)module;
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodDistroboxModule, pod_distrobox_module,
    POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_distrobox_module_event_handler_init))

static void
pod_distrobox_module_class_init(PodDistroboxModuleClass *klass)
{
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    module_class->get_name           = pod_distrobox_module_get_name;
    module_class->get_description    = pod_distrobox_module_get_description;
    module_class->get_config_example = pod_distrobox_module_get_config_example;
    module_class->get_help           = pod_distrobox_module_get_help;
    module_class->activate           = pod_distrobox_module_activate;
    module_class->deactivate         = pod_distrobox_module_deactivate;
}

static void
pod_distrobox_module_init(PodDistroboxModule *self)
{
    (void)self;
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
    return POD_TYPE_DISTROBOX_MODULE;
}
