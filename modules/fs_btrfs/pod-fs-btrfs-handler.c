/*
 * pod-fs-btrfs-handler.c - Btrfs PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Handles btrfs management operations: snapshot creation/deletion/listing,
 * scrub, balance, defrag, property management, usage queries, and
 * subvolume listing.
 */

#include <podomation.h>

#include <string.h>
#include <stdlib.h>
#include <stdarg.h>

#include "pod-fs-btrfs-private.h"

static const gchar *handler_events[] = {
    "create_snapshot", "delete_snapshot", "list_snapshots",
    "start_scrub", "start_balance", "defrag",
    "get_property", "set_property", "get_usage", "list_subvolumes",
    NULL
};

/* ------------------------------------------------------------------ */
/* Handler parameter definitions                                      */
/* ------------------------------------------------------------------ */

static const PodHandlerParamInfo create_snapshot_params[] = {
    { "source",   "string", "Source subvolume path",                     TRUE  },
    { "dest",     "string", "Destination snapshot path",                 TRUE  },
    { "readonly", "string", "Create read-only snapshot (true/false)",    FALSE }
};

static const PodHandlerParamInfo delete_snapshot_params[] = {
    { "path", "string", "Snapshot or subvolume path to delete", TRUE }
};

static const PodHandlerParamInfo list_snapshots_params[] = {
    { "mountpoint", "string", "Btrfs filesystem mountpoint", TRUE }
};

static const PodHandlerParamInfo start_scrub_params[] = {
    { "mountpoint", "string", "Btrfs filesystem mountpoint", TRUE }
};

static const PodHandlerParamInfo start_balance_params[] = {
    { "mountpoint", "string", "Btrfs filesystem mountpoint",             TRUE  },
    { "filters",    "string", "Balance filter arguments (e.g. -dusage=50)", FALSE }
};

static const PodHandlerParamInfo defrag_params[] = {
    { "path", "string", "File or directory to defragment", TRUE }
};

static const PodHandlerParamInfo get_property_params[] = {
    { "path",     "string", "Filesystem object path", TRUE },
    { "property", "string", "Property name to get",   TRUE }
};

static const PodHandlerParamInfo set_property_params[] = {
    { "path",     "string", "Filesystem object path", TRUE },
    { "property", "string", "Property name to set",   TRUE },
    { "value",    "string", "Property value",          TRUE }
};

static const PodHandlerParamInfo get_usage_params[] = {
    { "mountpoint", "string", "Btrfs filesystem mountpoint", TRUE }
};

static const PodHandlerParamInfo list_subvolumes_params[] = {
    { "mountpoint", "string", "Btrfs filesystem mountpoint", TRUE }
};

/* ------------------------------------------------------------------ */
/* Handler return field definitions                                   */
/* ------------------------------------------------------------------ */

static const PodHandlerReturnInfo create_snapshot_returns[] = {
    { "success", "boolean", "Whether the snapshot was created" },
    { "error",   "string",  "Error message if creation failed" }
};

static const PodHandlerReturnInfo delete_snapshot_returns[] = {
    { "success", "boolean", "Whether the snapshot was deleted" },
    { "error",   "string",  "Error message if deletion failed" }
};

static const PodHandlerReturnInfo list_snapshots_returns[] = {
    { "snapshots", "array",  "Array of snapshot info dicts (path, id)" },
    { "count",     "uint32", "Number of snapshots found" }
};

static const PodHandlerReturnInfo start_scrub_returns[] = {
    { "success", "boolean", "Whether scrub was started" },
    { "error",   "string",  "Error message if scrub failed to start" }
};

static const PodHandlerReturnInfo start_balance_returns[] = {
    { "success", "boolean", "Whether balance was started" },
    { "error",   "string",  "Error message if balance failed to start" }
};

static const PodHandlerReturnInfo defrag_returns[] = {
    { "success", "boolean", "Whether defrag was started" },
    { "error",   "string",  "Error message if defrag failed" }
};

static const PodHandlerReturnInfo get_property_returns[] = {
    { "value", "string",  "Property value" },
    { "found", "boolean", "Whether the property was found" }
};

static const PodHandlerReturnInfo set_property_returns[] = {
    { "success", "boolean", "Whether the property was set" },
    { "error",   "string",  "Error message if set failed" }
};

static const PodHandlerReturnInfo get_usage_returns[] = {
    { "data_used_bytes",  "uint64", "Used bytes on the filesystem" },
    { "data_total_bytes", "uint64", "Total device size in bytes" },
    { "capacity_percent", "uint32", "Usage as a percentage" }
};

static const PodHandlerReturnInfo list_subvolumes_returns[] = {
    { "subvolumes", "array",  "Array of subvolume info dicts" },
    { "count",      "uint32", "Number of subvolumes found" }
};

/* ------------------------------------------------------------------ */
/* Helper: extract string param from GVariant dict                    */
/* ------------------------------------------------------------------ */


/* ------------------------------------------------------------------ */
/* Helper: run command and return stdout                               */
/* ------------------------------------------------------------------ */

static gchar *
run_command_sync(PodFsBtrfsModule *self,
                 const gchar *cmdline,
                 gchar      **out_stderr,
                 gboolean    *out_success)
{
    gchar       *stdout_buf = NULL;
    gchar       *stderr_buf = NULL;
    gchar       *wrapped    = NULL;
    const gchar *argv[4];
    gint         exit_status = 0;
    GError      *err = NULL;

    /* Redirect to the pod's host when one is configured. */
    wrapped = pod_fs_btrfs_wrap_cmdline(self, cmdline);

    argv[0] = "/bin/sh";
    argv[1] = "-c";
    argv[2] = wrapped;
    argv[3] = NULL;

    /* Bounded: btrfs and ssh both run on the engine main loop here. */
    if (!pod_subprocess_run_sync(argv, NULL, FS_BTRFS_COMMAND_TIMEOUT_MS,
                                 &stdout_buf, &stderr_buf, &exit_status, &err))
    {
        g_warning("FsBtrfsModule: command failed on %s: %s",
                  pod_remote_describe(self->host), err->message);
        g_error_free(err);
        g_free(stdout_buf);
        g_free(stderr_buf);
        g_free(wrapped);
        if (out_success != NULL)
            *out_success = FALSE;
        if (out_stderr != NULL)
            *out_stderr = NULL;
        return NULL;
    }

    g_free(wrapped);

    if (out_success != NULL)
        *out_success = (exit_status == 0);

    if (out_stderr != NULL)
        *out_stderr = stderr_buf;
    else
        g_free(stderr_buf);

    return stdout_buf;
}

/* ------------------------------------------------------------------ */
/* Helper: run a command built from words                             */
/* ------------------------------------------------------------------ */

/*
 * run_argv:
 * @self: the module
 * @words: the command, %NULL-terminated
 * @n_fixed: how many leading words are the module's own; the rest are
 *   values from handler parameters
 * @out_stderr: (out) (optional): stderr, or the refusal
 * @out_success: (out) (optional): whether it ran and exited 0
 *
 * The paths, properties and values are handler parameters, so they can
 * be interpolated event data, and they used to be pasted into the
 * `/bin/sh -c` line unquoted: a snapshot destination of
 * `/x; rm -rf ~` ran the rm, locally or over ssh (VENTURE #856). Every
 * word is quoted now, and a value starting with `-`, which btrfs would
 * read as an option, is refused before anything runs.
 */
static gchar *
run_argv(PodFsBtrfsModule   *self,
         const gchar *const *words,
         guint               n_fixed,
         gchar             **out_stderr,
         gboolean           *out_success)
{
    gchar *cmdline;
    gchar *output;
    guint  i;

    for (i = n_fixed; words[i] != NULL; i++)
    {
        if (pod_shell_word_is_option(words[i]))
        {
            g_warning("FsBtrfsModule: refused value '%s': it would be read "
                      "as an option", words[i]);
            if (out_stderr != NULL)
                *out_stderr = g_strdup_printf(
                    "refused: '%s' starts with '-' and would be read as "
                    "an option", words[i]);
            if (out_success != NULL)
                *out_success = FALSE;
            return NULL;
        }
    }

    cmdline = pod_shell_join_argv(words);
    output = run_command_sync(self, cmdline, out_stderr, out_success);
    g_free(cmdline);

    return output;
}

/* The same, with the words given inline and %NULL-terminated. */
static gchar *
run_words(PodFsBtrfsModule *self,
          guint             n_fixed,
          gchar           **out_stderr,
          gboolean         *out_success,
          ...)
{
    GPtrArray   *words;
    va_list      ap;
    const gchar *word;
    gchar       *output;

    words = g_ptr_array_new();

    va_start(ap, out_success);
    while ((word = va_arg(ap, const gchar *)) != NULL)
        g_ptr_array_add(words, (gpointer)word);
    va_end(ap);
    g_ptr_array_add(words, NULL);

    output = run_argv(self, (const gchar *const *)words->pdata, n_fixed,
                      out_stderr, out_success);
    g_ptr_array_unref(words);

    return output;
}

/* ------------------------------------------------------------------ */
/* Helper: build error string from stderr or fallback                 */
/* ------------------------------------------------------------------ */

static gchar *
make_error_string(gchar       *stderr_buf,
                  const gchar *fallback)
{
    if (stderr_buf != NULL && stderr_buf[0] != '\0')
    {
        gchar *trimmed;

        trimmed = g_strstrip(g_strdup(stderr_buf));
        g_free(stderr_buf);
        return trimmed;
    }
    g_free(stderr_buf);
    return g_strdup(fallback);
}

/* ------------------------------------------------------------------ */
/* Handler: create_snapshot                                            */
/* ------------------------------------------------------------------ */

static gboolean
handle_create_snapshot(PodFsBtrfsModule *self,
                       GVariant  *params,
                       GVariant **result)
{
    const gchar     *source;
    const gchar     *dest;
    const gchar     *readonly;
    gchar           *stderr_buf;
    gboolean         success;
    GVariantBuilder  rb;

    source = pod_params_get_string(params, "source", 0);
    dest   = pod_params_get_string(params, "dest", 1);

    if (source == NULL || dest == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string(
                                      "missing required parameter: source and dest"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    readonly = pod_params_get_string(params, "readonly", 2);

    stderr_buf = NULL;
    if (readonly != NULL && g_strcmp0(readonly, "true") == 0)
        g_free(run_words(self, 4, &stderr_buf, &success,
                         "btrfs", "subvolume", "snapshot", "-r",
                         source, dest, NULL));
    else
        g_free(run_words(self, 3, &stderr_buf, &success,
                         "btrfs", "subvolume", "snapshot",
                         source, dest, NULL));

    if (result != NULL)
    {
        gchar *errmsg;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(success));

        if (!success)
        {
            errmsg = make_error_string(stderr_buf, "snapshot creation failed");
            g_variant_builder_add(&rb, "{sv}", "error",
                                  pod_variant_new_string_lossy(errmsg));
            g_free(errmsg);
        }
        else
        {
            g_free(stderr_buf);
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string(""));
        }

        *result = g_variant_builder_end(&rb);
    }
    else
    {
        g_free(stderr_buf);
    }

    return success;
}

/* ------------------------------------------------------------------ */
/* Handler: delete_snapshot                                            */
/* ------------------------------------------------------------------ */

static gboolean
handle_delete_snapshot(PodFsBtrfsModule *self,
                       GVariant  *params,
                       GVariant **result)
{
    const gchar     *path;
    gchar           *stderr_buf;
    gboolean         success;
    GVariantBuilder  rb;

    path = pod_params_get_string(params, "path", 0);
    if (path == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string(
                                      "missing required parameter: path"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    stderr_buf = NULL;
    g_free(run_words(self, 3, &stderr_buf, &success,
                     "btrfs", "subvolume", "delete", path, NULL));

    if (result != NULL)
    {
        gchar *errmsg;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(success));

        if (!success)
        {
            errmsg = make_error_string(stderr_buf, "snapshot deletion failed");
            g_variant_builder_add(&rb, "{sv}", "error",
                                  pod_variant_new_string_lossy(errmsg));
            g_free(errmsg);
        }
        else
        {
            g_free(stderr_buf);
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string(""));
        }

        *result = g_variant_builder_end(&rb);
    }
    else
    {
        g_free(stderr_buf);
    }

    return success;
}

/* ------------------------------------------------------------------ */
/* Handler: list_snapshots                                            */
/* ------------------------------------------------------------------ */

static gboolean
handle_list_snapshots(PodFsBtrfsModule *self,
                       GVariant  *params,
                      GVariant **result)
{
    const gchar     *mountpoint;
    gchar           *output;
    gboolean         success;
    GVariantBuilder  rb;
    GVariantBuilder  arr;
    guint32          count;

    mountpoint = pod_params_get_string(params, "mountpoint", 0);
    if (mountpoint == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_init(&arr, G_VARIANT_TYPE("aa{sv}"));
            g_variant_builder_add(&rb, "{sv}", "snapshots",
                                  g_variant_builder_end(&arr));
            g_variant_builder_add(&rb, "{sv}", "count",
                                  g_variant_new_uint32(0));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    output = run_words(self, 4, NULL, &success,
                       "btrfs", "subvolume", "list", "-s", mountpoint, NULL);

    count = 0;

    if (result != NULL)
    {
        g_variant_builder_init(&arr, G_VARIANT_TYPE("aa{sv}"));

        if (output != NULL)
        {
            gchar **lines;
            guint   i;

            lines = g_strsplit(output, "\n", -1);
            for (i = 0; lines[i] != NULL; i++)
            {
                gchar           *line;
                gchar          **tokens;
                guint            t;
                const gchar     *path_val = "";
                gint64           id_val = 0;
                GVariantBuilder  entry;

                line = g_strstrip(lines[i]);
                if (line[0] == '\0')
                    continue;

                /*
                 * Parse output of 'btrfs subvolume list -s':
                 *   ID NNN gen NNN ... path PATH
                 */
                tokens = g_strsplit(line, " ", -1);
                for (t = 0; tokens[t] != NULL; t++)
                {
                    if (g_strcmp0(tokens[t], "ID") == 0 &&
                        tokens[t + 1] != NULL)
                    {
                        id_val = g_ascii_strtoll(tokens[t + 1], NULL, 10);
                    }
                    else if (g_strcmp0(tokens[t], "path") == 0 &&
                             tokens[t + 1] != NULL)
                    {
                        path_val = tokens[t + 1];
                    }
                }

                g_variant_builder_init(&entry, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&entry, "{sv}", "path",
                                      pod_variant_new_string_lossy(path_val));
                g_variant_builder_add(&entry, "{sv}", "id",
                                      g_variant_new_uint32((guint32)id_val));

                g_variant_builder_add(&arr, "a{sv}", &entry);

                g_strfreev(tokens);
                count++;
            }
            g_strfreev(lines);
        }

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "snapshots",
                              g_variant_builder_end(&arr));
        g_variant_builder_add(&rb, "{sv}", "count",
                              g_variant_new_uint32(count));
        *result = g_variant_builder_end(&rb);
    }

    g_free(output);
    return success;
}

/* ------------------------------------------------------------------ */
/* Handler: start_scrub                                               */
/* ------------------------------------------------------------------ */

static gboolean
handle_start_scrub(PodFsBtrfsModule *self,
                       GVariant  *params,
                   GVariant **result)
{
    const gchar     *mountpoint;
    gchar           *stderr_buf;
    gboolean         success;
    GVariantBuilder  rb;

    mountpoint = pod_params_get_string(params, "mountpoint", 0);
    if (mountpoint == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string(
                                      "missing required parameter: mountpoint"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    stderr_buf = NULL;
    g_free(run_words(self, 3, &stderr_buf, &success,
                     "btrfs", "scrub", "start", mountpoint, NULL));

    if (result != NULL)
    {
        gchar *errmsg;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(success));

        if (!success)
        {
            errmsg = make_error_string(stderr_buf, "scrub start failed");
            g_variant_builder_add(&rb, "{sv}", "error",
                                  pod_variant_new_string_lossy(errmsg));
            g_free(errmsg);
        }
        else
        {
            g_free(stderr_buf);
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string(""));
        }

        *result = g_variant_builder_end(&rb);
    }
    else
    {
        g_free(stderr_buf);
    }

    return success;
}

/* ------------------------------------------------------------------ */
/* Handler: start_balance                                             */
/* ------------------------------------------------------------------ */

static gboolean
handle_start_balance(PodFsBtrfsModule *self,
                       GVariant  *params,
                     GVariant **result)
{
    const gchar     *mountpoint;
    const gchar     *filters;
    gchar           *stderr_buf;
    gboolean         success;
    GVariantBuilder  rb;

    mountpoint = pod_params_get_string(params, "mountpoint", 0);
    if (mountpoint == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string(
                                      "missing required parameter: mountpoint"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    filters = pod_params_get_string(params, "filters", 1);

    /*
     * The filters are options by design ("-dusage=50 -musage=50"), so
     * they are split into words the way a shell would -- without one --
     * and each passed as a word of its own; only the mount point is a
     * value that must not look like an option.
     */
    stderr_buf = NULL;
    {
        GPtrArray  *words;
        gchar     **filter_words = NULL;
        gint        n_filter_words = 0;
        GError     *lex_error = NULL;
        gint        i;

        if (filters != NULL && filters[0] != '\0' &&
            !g_shell_parse_argv(filters, &n_filter_words, &filter_words,
                                &lex_error))
        {
            stderr_buf = g_strdup_printf("cannot parse filters '%s': %s",
                                         filters, lex_error->message);
            g_error_free(lex_error);
            success = FALSE;
        }
        else
        {
            words = g_ptr_array_new();
            g_ptr_array_add(words, (gpointer)"btrfs");
            g_ptr_array_add(words, (gpointer)"balance");
            g_ptr_array_add(words, (gpointer)"start");
            for (i = 0; i < n_filter_words; i++)
                g_ptr_array_add(words, filter_words[i]);
            g_ptr_array_add(words, (gpointer)mountpoint);
            g_ptr_array_add(words, NULL);

            g_free(run_argv(self, (const gchar *const *)words->pdata,
                            words->len - 2, &stderr_buf, &success));
            g_ptr_array_unref(words);
            g_strfreev(filter_words);
        }
    }

    if (result != NULL)
    {
        gchar *errmsg;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(success));

        if (!success)
        {
            errmsg = make_error_string(stderr_buf, "balance start failed");
            g_variant_builder_add(&rb, "{sv}", "error",
                                  pod_variant_new_string_lossy(errmsg));
            g_free(errmsg);
        }
        else
        {
            g_free(stderr_buf);
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string(""));
        }

        *result = g_variant_builder_end(&rb);
    }
    else
    {
        g_free(stderr_buf);
    }

    return success;
}

/* ------------------------------------------------------------------ */
/* Handler: defrag                                                    */
/* ------------------------------------------------------------------ */

static gboolean
handle_defrag(PodFsBtrfsModule *self,
                       GVariant  *params,
              GVariant **result)
{
    const gchar     *path;
    gchar           *stderr_buf;
    gboolean         success;
    GVariantBuilder  rb;

    path = pod_params_get_string(params, "path", 0);
    if (path == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string(
                                      "missing required parameter: path"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    stderr_buf = NULL;
    g_free(run_words(self, 3, &stderr_buf, &success,
                     "btrfs", "filesystem", "defragment", path, NULL));

    if (result != NULL)
    {
        gchar *errmsg;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(success));

        if (!success)
        {
            errmsg = make_error_string(stderr_buf, "defrag failed");
            g_variant_builder_add(&rb, "{sv}", "error",
                                  pod_variant_new_string_lossy(errmsg));
            g_free(errmsg);
        }
        else
        {
            g_free(stderr_buf);
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string(""));
        }

        *result = g_variant_builder_end(&rb);
    }
    else
    {
        g_free(stderr_buf);
    }

    return success;
}

/* ------------------------------------------------------------------ */
/* Handler: get_property                                              */
/* ------------------------------------------------------------------ */

static gboolean
handle_get_property(PodFsBtrfsModule *self,
                       GVariant  *params,
                    GVariant **result)
{
    const gchar     *path;
    const gchar     *property;
    gchar           *output;
    gboolean         success;
    GVariantBuilder  rb;

    path     = pod_params_get_string(params, "path", 0);
    property = pod_params_get_string(params, "property", 1);

    if (path == NULL || property == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "value",
                                  g_variant_new_string(""));
            g_variant_builder_add(&rb, "{sv}", "found",
                                  g_variant_new_boolean(FALSE));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    output = run_words(self, 3, NULL, &success,
                       "btrfs", "property", "get", path, property, NULL);

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "value",
                              pod_variant_new_string_lossy(
                                  output != NULL ? g_strstrip(output) : ""));
        g_variant_builder_add(&rb, "{sv}", "found",
                              g_variant_new_boolean(success));
        *result = g_variant_builder_end(&rb);
    }

    g_free(output);
    return success;
}

/* ------------------------------------------------------------------ */
/* Handler: set_property                                              */
/* ------------------------------------------------------------------ */

static gboolean
handle_set_property(PodFsBtrfsModule *self,
                       GVariant  *params,
                    GVariant **result)
{
    const gchar     *path;
    const gchar     *property;
    const gchar     *value;
    gchar           *stderr_buf;
    gboolean         success;
    GVariantBuilder  rb;

    path     = pod_params_get_string(params, "path", 0);
    property = pod_params_get_string(params, "property", 1);
    value    = pod_params_get_string(params, "value", 2);

    if (path == NULL || property == NULL || value == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string(
                                      "missing required parameter: "
                                      "path, property, and value"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    stderr_buf = NULL;
    g_free(run_words(self, 3, &stderr_buf, &success,
                     "btrfs", "property", "set", path, property, value,
                     NULL));

    if (result != NULL)
    {
        gchar *errmsg;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(success));

        if (!success)
        {
            errmsg = make_error_string(stderr_buf, "set property failed");
            g_variant_builder_add(&rb, "{sv}", "error",
                                  pod_variant_new_string_lossy(errmsg));
            g_free(errmsg);
        }
        else
        {
            g_free(stderr_buf);
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string(""));
        }

        *result = g_variant_builder_end(&rb);
    }
    else
    {
        g_free(stderr_buf);
    }

    return success;
}

/* ------------------------------------------------------------------ */
/* Handler: get_usage                                                 */
/* ------------------------------------------------------------------ */

static gboolean
handle_get_usage(PodFsBtrfsModule *self,
                       GVariant  *params,
                 GVariant **result)
{
    const gchar     *mountpoint;
    gchar           *output;
    gboolean         success;
    guint64          data_used   = 0;
    guint64          data_total  = 0;
    guint32          capacity_pct = 0;
    GVariantBuilder  rb;

    mountpoint = pod_params_get_string(params, "mountpoint", 0);
    if (mountpoint == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "data_used_bytes",
                                  g_variant_new_uint64(0));
            g_variant_builder_add(&rb, "{sv}", "data_total_bytes",
                                  g_variant_new_uint64(0));
            g_variant_builder_add(&rb, "{sv}", "capacity_percent",
                                  g_variant_new_uint32(0));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    output = run_words(self, 4, NULL, &success,
                       "btrfs", "filesystem", "usage", "-b", mountpoint,
                       NULL);

    if (output != NULL)
    {
        gchar **lines;
        guint   i;

        lines = g_strsplit(output, "\n", -1);
        for (i = 0; lines[i] != NULL; i++)
        {
            gchar *line;
            gchar *colon;

            line = g_strstrip(lines[i]);

            if (g_str_has_prefix(line, "Used:"))
            {
                colon = strchr(line, ':');
                if (colon != NULL)
                    data_used = (guint64)g_ascii_strtoull(
                        g_strstrip(colon + 1), NULL, 10);
            }
            else if (g_str_has_prefix(line, "Device size:"))
            {
                colon = strchr(line, ':');
                if (colon != NULL)
                    data_total = (guint64)g_ascii_strtoull(
                        g_strstrip(colon + 1), NULL, 10);
            }
        }
        g_strfreev(lines);

        if (data_total > 0)
            capacity_pct = (guint32)((data_used * 100) / data_total);
    }

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "data_used_bytes",
                              g_variant_new_uint64(data_used));
        g_variant_builder_add(&rb, "{sv}", "data_total_bytes",
                              g_variant_new_uint64(data_total));
        g_variant_builder_add(&rb, "{sv}", "capacity_percent",
                              g_variant_new_uint32(capacity_pct));
        *result = g_variant_builder_end(&rb);
    }

    g_free(output);
    return success;
}

/* ------------------------------------------------------------------ */
/* Handler: list_subvolumes                                           */
/* ------------------------------------------------------------------ */

static gboolean
handle_list_subvolumes(PodFsBtrfsModule *self,
                       GVariant  *params,
                       GVariant **result)
{
    const gchar     *mountpoint;
    gchar           *output;
    gboolean         success;
    GVariantBuilder  rb;
    GVariantBuilder  arr;
    guint32          count;

    mountpoint = pod_params_get_string(params, "mountpoint", 0);
    if (mountpoint == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_init(&arr, G_VARIANT_TYPE("aa{sv}"));
            g_variant_builder_add(&rb, "{sv}", "subvolumes",
                                  g_variant_builder_end(&arr));
            g_variant_builder_add(&rb, "{sv}", "count",
                                  g_variant_new_uint32(0));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    output = run_words(self, 3, NULL, &success,
                       "btrfs", "subvolume", "list", mountpoint, NULL);

    count = 0;

    if (result != NULL)
    {
        g_variant_builder_init(&arr, G_VARIANT_TYPE("aa{sv}"));

        if (output != NULL)
        {
            gchar **lines;
            guint   i;

            lines = g_strsplit(output, "\n", -1);
            for (i = 0; lines[i] != NULL; i++)
            {
                gchar           *line;
                gchar          **tokens;
                guint            t;
                const gchar     *path_val = "";
                gint64           id_val = 0;
                gint64           gen_val = 0;
                GVariantBuilder  entry;

                line = g_strstrip(lines[i]);
                if (line[0] == '\0')
                    continue;

                /*
                 * Parse output of 'btrfs subvolume list':
                 *   ID NNN gen NNN top level NNN path PATH
                 */
                tokens = g_strsplit(line, " ", -1);
                for (t = 0; tokens[t] != NULL; t++)
                {
                    if (g_strcmp0(tokens[t], "ID") == 0 &&
                        tokens[t + 1] != NULL)
                    {
                        id_val = g_ascii_strtoll(tokens[t + 1], NULL, 10);
                    }
                    else if (g_strcmp0(tokens[t], "gen") == 0 &&
                             tokens[t + 1] != NULL)
                    {
                        gen_val = g_ascii_strtoll(tokens[t + 1], NULL, 10);
                    }
                    else if (g_strcmp0(tokens[t], "path") == 0 &&
                             tokens[t + 1] != NULL)
                    {
                        path_val = tokens[t + 1];
                    }
                }

                g_variant_builder_init(&entry, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&entry, "{sv}", "path",
                                      pod_variant_new_string_lossy(path_val));
                g_variant_builder_add(&entry, "{sv}", "id",
                                      g_variant_new_uint32((guint32)id_val));
                g_variant_builder_add(&entry, "{sv}", "gen",
                                      g_variant_new_uint32((guint32)gen_val));

                g_variant_builder_add(&arr, "a{sv}", &entry);

                g_strfreev(tokens);
                count++;
            }
            g_strfreev(lines);
        }

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "subvolumes",
                              g_variant_builder_end(&arr));
        g_variant_builder_add(&rb, "{sv}", "count",
                              g_variant_new_uint32(count));
        *result = g_variant_builder_end(&rb);
    }

    g_free(output);
    return success;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_fs_btrfs_module_handle_event(PodEventHandler  *handler,
                                 const gchar      *event_name,
                                 GVariant         *event_data,
                                 GVariant         *params,
                                 GVariant        **result)
{
    PodFsBtrfsModule *self = POD_FS_BTRFS_MODULE(handler);

    (void)event_data;

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "create_snapshot") == 0)
        return handle_create_snapshot(self, params, result);
    if (g_strcmp0(event_name, "delete_snapshot") == 0)
        return handle_delete_snapshot(self, params, result);
    if (g_strcmp0(event_name, "list_snapshots") == 0)
        return handle_list_snapshots(self, params, result);
    if (g_strcmp0(event_name, "start_scrub") == 0)
        return handle_start_scrub(self, params, result);
    if (g_strcmp0(event_name, "start_balance") == 0)
        return handle_start_balance(self, params, result);
    if (g_strcmp0(event_name, "defrag") == 0)
        return handle_defrag(self, params, result);
    if (g_strcmp0(event_name, "get_property") == 0)
        return handle_get_property(self, params, result);
    if (g_strcmp0(event_name, "set_property") == 0)
        return handle_set_property(self, params, result);
    if (g_strcmp0(event_name, "get_usage") == 0)
        return handle_get_usage(self, params, result);
    if (g_strcmp0(event_name, "list_subvolumes") == 0)
        return handle_list_subvolumes(self, params, result);

    return FALSE;
}

static const gchar *const *
pod_fs_btrfs_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

static const PodHandlerParamInfo *
pod_fs_btrfs_module_get_handler_params(PodEventHandler *self,
                                       const gchar     *handler_name,
                                       guint           *n_params)
{
    (void)self;

    if (g_strcmp0(handler_name, "create_snapshot") == 0)
    {
        *n_params = G_N_ELEMENTS(create_snapshot_params);
        return create_snapshot_params;
    }
    if (g_strcmp0(handler_name, "delete_snapshot") == 0)
    {
        *n_params = G_N_ELEMENTS(delete_snapshot_params);
        return delete_snapshot_params;
    }
    if (g_strcmp0(handler_name, "list_snapshots") == 0)
    {
        *n_params = G_N_ELEMENTS(list_snapshots_params);
        return list_snapshots_params;
    }
    if (g_strcmp0(handler_name, "start_scrub") == 0)
    {
        *n_params = G_N_ELEMENTS(start_scrub_params);
        return start_scrub_params;
    }
    if (g_strcmp0(handler_name, "start_balance") == 0)
    {
        *n_params = G_N_ELEMENTS(start_balance_params);
        return start_balance_params;
    }
    if (g_strcmp0(handler_name, "defrag") == 0)
    {
        *n_params = G_N_ELEMENTS(defrag_params);
        return defrag_params;
    }
    if (g_strcmp0(handler_name, "get_property") == 0)
    {
        *n_params = G_N_ELEMENTS(get_property_params);
        return get_property_params;
    }
    if (g_strcmp0(handler_name, "set_property") == 0)
    {
        *n_params = G_N_ELEMENTS(set_property_params);
        return set_property_params;
    }
    if (g_strcmp0(handler_name, "get_usage") == 0)
    {
        *n_params = G_N_ELEMENTS(get_usage_params);
        return get_usage_params;
    }
    if (g_strcmp0(handler_name, "list_subvolumes") == 0)
    {
        *n_params = G_N_ELEMENTS(list_subvolumes_params);
        return list_subvolumes_params;
    }

    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_fs_btrfs_module_get_handler_return_fields(PodEventHandler *handler,
                                              const gchar     *handler_name,
                                              guint           *n_fields)
{
    (void)handler;

    if (g_strcmp0(handler_name, "create_snapshot") == 0)
    {
        *n_fields = G_N_ELEMENTS(create_snapshot_returns);
        return create_snapshot_returns;
    }
    if (g_strcmp0(handler_name, "delete_snapshot") == 0)
    {
        *n_fields = G_N_ELEMENTS(delete_snapshot_returns);
        return delete_snapshot_returns;
    }
    if (g_strcmp0(handler_name, "list_snapshots") == 0)
    {
        *n_fields = G_N_ELEMENTS(list_snapshots_returns);
        return list_snapshots_returns;
    }
    if (g_strcmp0(handler_name, "start_scrub") == 0)
    {
        *n_fields = G_N_ELEMENTS(start_scrub_returns);
        return start_scrub_returns;
    }
    if (g_strcmp0(handler_name, "start_balance") == 0)
    {
        *n_fields = G_N_ELEMENTS(start_balance_returns);
        return start_balance_returns;
    }
    if (g_strcmp0(handler_name, "defrag") == 0)
    {
        *n_fields = G_N_ELEMENTS(defrag_returns);
        return defrag_returns;
    }
    if (g_strcmp0(handler_name, "get_property") == 0)
    {
        *n_fields = G_N_ELEMENTS(get_property_returns);
        return get_property_returns;
    }
    if (g_strcmp0(handler_name, "set_property") == 0)
    {
        *n_fields = G_N_ELEMENTS(set_property_returns);
        return set_property_returns;
    }
    if (g_strcmp0(handler_name, "get_usage") == 0)
    {
        *n_fields = G_N_ELEMENTS(get_usage_returns);
        return get_usage_returns;
    }
    if (g_strcmp0(handler_name, "list_subvolumes") == 0)
    {
        *n_fields = G_N_ELEMENTS(list_subvolumes_returns);
        return list_subvolumes_returns;
    }

    *n_fields = 0;
    return NULL;
}

void
pod_fs_btrfs_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_fs_btrfs_module_handle_event;
    iface->get_supported_handlers    = pod_fs_btrfs_module_get_supported_handlers;
    iface->get_handler_params        = pod_fs_btrfs_module_get_handler_params;
    iface->get_handler_return_fields = pod_fs_btrfs_module_get_handler_return_fields;
}
