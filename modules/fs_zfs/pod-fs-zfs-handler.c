/*
 * pod-fs-zfs-handler.c - ZFS PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Handles ZFS management operations: "create_snapshot", "destroy_snapshot",
 * "list_snapshots", "rollback_snapshot", "start_scrub", "get_property",
 * "set_property", "get_pool_status", "import_pool", "export_pool".
 */

#include <podomation.h>

#include <string.h>
#include <stdlib.h>
#include <stdarg.h>

#include "pod-fs-zfs-private.h"

static const gchar *handler_events[] = {
    "create_snapshot", "destroy_snapshot", "list_snapshots",
    "rollback_snapshot", "start_scrub", "get_property",
    "set_property", "get_pool_status", "import_pool", "export_pool",
    NULL
};

/* --- Parameter info arrays for each handler --- */

static const PodHandlerParamInfo create_snapshot_params[] = {
    { "dataset", "string", "ZFS dataset to snapshot (e.g. pool/data)", TRUE },
    { "name",    "string", "Snapshot name suffix",                     TRUE }
};

static const PodHandlerParamInfo destroy_snapshot_params[] = {
    { "name", "string", "Full snapshot name (dataset@name)", TRUE }
};

static const PodHandlerParamInfo list_snapshots_params[] = {
    { "dataset", "string", "Dataset to list snapshots for (omit for all)", FALSE }
};

static const PodHandlerParamInfo rollback_snapshot_params[] = {
    { "name", "string", "Full snapshot name to rollback to (dataset@name)", TRUE }
};

static const PodHandlerParamInfo start_scrub_params[] = {
    { "pool", "string", "Pool name to scrub", TRUE }
};

static const PodHandlerParamInfo get_property_params[] = {
    { "dataset",  "string", "Dataset or pool name",  TRUE },
    { "property", "string", "Property name to read", TRUE }
};

static const PodHandlerParamInfo set_property_params[] = {
    { "dataset",  "string", "Dataset or pool name",  TRUE },
    { "property", "string", "Property name to set",  TRUE },
    { "value",    "string", "Property value to set",  TRUE }
};

static const PodHandlerParamInfo get_pool_status_params[] = {
    { "pool", "string", "Pool name (uses module pool_name if omitted)", FALSE }
};

static const PodHandlerParamInfo import_pool_params[] = {
    { "pool", "string", "Pool name to import", TRUE }
};

static const PodHandlerParamInfo export_pool_params[] = {
    { "pool", "string", "Pool name to export", TRUE }
};

/* --- Return field info arrays --- */

static const PodHandlerReturnInfo create_snapshot_return_fields[] = {
    { "success",       "boolean", "Whether the snapshot was created" },
    { "snapshot_name", "string",  "Full snapshot name that was created" },
    { "error",         "string",  "Error message on failure" }
};

static const PodHandlerReturnInfo destroy_snapshot_return_fields[] = {
    { "success", "boolean", "Whether the snapshot was destroyed" },
    { "error",   "string",  "Error message on failure" }
};

static const PodHandlerReturnInfo list_snapshots_return_fields[] = {
    { "snapshots", "array",  "Array of snapshot name strings" },
    { "count",     "uint32", "Number of snapshots found" }
};

static const PodHandlerReturnInfo rollback_snapshot_return_fields[] = {
    { "success", "boolean", "Whether the rollback succeeded" },
    { "error",   "string",  "Error message on failure" }
};

static const PodHandlerReturnInfo start_scrub_return_fields[] = {
    { "success", "boolean", "Whether the scrub was started" },
    { "error",   "string",  "Error message on failure" }
};

static const PodHandlerReturnInfo get_property_return_fields[] = {
    { "value", "string",  "Property value" },
    { "found", "boolean", "Whether the property was found" }
};

static const PodHandlerReturnInfo set_property_return_fields[] = {
    { "success", "boolean", "Whether the property was set" },
    { "error",   "string",  "Error message on failure" }
};

static const PodHandlerReturnInfo get_pool_status_return_fields[] = {
    { "name",             "string", "Pool name" },
    { "health",           "string", "Pool health status" },
    { "size",             "string", "Total pool size" },
    { "allocated",        "string", "Allocated space" },
    { "free",             "string", "Free space" },
    { "capacity_percent", "uint32", "Capacity usage percentage" },
    { "dedup_ratio",      "string", "Deduplication ratio" },
    { "fragmentation",    "string", "Fragmentation percentage" }
};

static const PodHandlerReturnInfo import_pool_return_fields[] = {
    { "success", "boolean", "Whether the pool was imported" },
    { "error",   "string",  "Error message on failure" }
};

static const PodHandlerReturnInfo export_pool_return_fields[] = {
    { "success", "boolean", "Whether the pool was exported" },
    { "error",   "string",  "Error message on failure" }
};

/* --- Helper: run a command and capture stdout --- */

static gchar *
run_command(PodFsZfsModule *self,
            const gchar    *cmdline,
            gint           *exit_status,
            gchar         **stderr_out)
{
    gchar       *stdout_buf = NULL;
    gchar       *stderr_buf = NULL;
    gchar       *wrapped    = NULL;
    const gchar *argv[4];
    GError      *error  = NULL;
    gint         status = -1;

    /*
     * Redirect to the pod's host when one is configured. A local instance
     * gets the command back unchanged.
     */
    wrapped = pod_fs_zfs_wrap_cmdline(self, cmdline);

    argv[0] = "/bin/sh";
    argv[1] = "-c";
    argv[2] = wrapped;
    argv[3] = NULL;

    /*
     * Bounded: zfs can block indefinitely on an unresponsive pool, and ssh
     * on an unreachable host. Either would otherwise wedge the engine main
     * loop, since handlers run on it.
     */
    if (!pod_subprocess_run_sync(argv, NULL, FS_ZFS_COMMAND_TIMEOUT_MS,
                                 &stdout_buf, &stderr_buf, &status, &error))
    {
        g_warning("FsZfsHandler: command failed on %s: '%s': %s",
                  pod_remote_describe(self->host), cmdline, error->message);
        g_error_free(error);
        g_free(stderr_buf);
        g_free(wrapped);
        if (exit_status != NULL)
            *exit_status = -1;
        if (stderr_out != NULL)
            *stderr_out = NULL;
        return NULL;
    }

    g_free(wrapped);

    if (exit_status != NULL)
        *exit_status = status;

    if (stderr_out != NULL)
        *stderr_out = stderr_buf;
    else
        g_free(stderr_buf);

    return stdout_buf;
}

/*
 * run_words:
 * @self: the module
 * @n_fixed: how many of the leading words are the module's own (the
 *   program, its subcommand and flags); the rest are values
 * @exit_status: (out): the exit status, 2 for a refused value
 * @stderr_out: (out) (optional): stderr, or the refusal
 * @...: the words, %NULL-terminated
 *
 * Runs one zfs/zpool command built from words rather than printf. The
 * dataset, snapshot, property and pool names are handler parameters,
 * so they can be interpolated event data, and they used to be pasted
 * into a `/bin/sh -c` line unquoted: a snapshot name of
 * `x; rm -rf /tank/data` ran the rm as the engine's user, locally or
 * over ssh (VENTURE #856). Every word is quoted now, and a value that
 * starts with `-` -- which zfs would read as an option, and which no
 * ZFS name can begin with -- is refused before anything runs.
 */
static gchar *
run_words(PodFsZfsModule *self,
          guint           n_fixed,
          gint           *exit_status,
          gchar         **stderr_out,
          ...)
{
    GPtrArray   *words;
    va_list      ap;
    const gchar *word;
    gchar       *cmdline;
    gchar       *output;

    words = g_ptr_array_new();

    va_start(ap, stderr_out);
    while ((word = va_arg(ap, const gchar *)) != NULL)
    {
        if (words->len >= n_fixed && pod_shell_word_is_option(word))
        {
            va_end(ap);
            g_warning("FsZfsHandler: refused value '%s': it would be read "
                      "as an option", word);
            if (exit_status != NULL)
                *exit_status = 2;
            if (stderr_out != NULL)
                *stderr_out = g_strdup_printf(
                    "refused: '%s' starts with '-' and would be read as "
                    "an option", word);
            g_ptr_array_unref(words);
            return NULL;
        }
        g_ptr_array_add(words, (gpointer)word);
    }
    va_end(ap);
    g_ptr_array_add(words, NULL);

    cmdline = pod_shell_join_argv((const gchar *const *)words->pdata);
    g_ptr_array_unref(words);

    output = run_command(self, cmdline, exit_status, stderr_out);
    g_free(cmdline);

    return output;
}

/* --- Handler: create_snapshot --- */

static gboolean
handle_create_snapshot(PodFsZfsModule *self,
                       GVariant  *params,
                       GVariant **result)
{
    const gchar    *dataset;
    const gchar    *name;
    gchar          *snap_name;
    gchar          *output;
    gchar          *stderr_buf;
    gint            exit_status;
    GVariantBuilder rb;

    dataset = pod_params_get_string(params, "dataset", 0);
    name    = pod_params_get_string(params, "name", 1);

    if (dataset == NULL || name == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "snapshot_name",
                                  g_variant_new_string(""));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string("missing required parameter: dataset and name"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    snap_name = g_strdup_printf("%s@%s", dataset, name);
    output    = run_words(self, 2, &exit_status, &stderr_buf,
                          "zfs", "snapshot", snap_name, NULL);

    if (exit_status != 0)
    {
        if (result != NULL)
        {
            gchar *errmsg;

            errmsg = g_strdup_printf("zfs snapshot failed (exit %d): %s",
                                      exit_status,
                                      stderr_buf != NULL ? g_strstrip(stderr_buf) : "");
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "snapshot_name",
                                  g_variant_new_string(""));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  pod_variant_new_string_lossy(errmsg));
            *result = g_variant_builder_end(&rb);
            g_free(errmsg);
        }
        g_free(output);
        g_free(stderr_buf);
        g_free(snap_name);
        return FALSE;
    }

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "snapshot_name",
                              pod_variant_new_string_lossy(snap_name));
        g_variant_builder_add(&rb, "{sv}", "error",
                              g_variant_new_string(""));
        *result = g_variant_builder_end(&rb);
    }

    g_free(output);
    g_free(stderr_buf);
    g_free(snap_name);
    return TRUE;
}

/* --- Handler: destroy_snapshot --- */

static gboolean
handle_destroy_snapshot(PodFsZfsModule *self,
                       GVariant  *params,
                       GVariant **result)
{
    const gchar    *name;
    gchar          *output;
    gchar          *stderr_buf;
    gint            exit_status;
    GVariantBuilder rb;

    name = pod_params_get_string(params, "name", 0);
    if (name == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string("missing required parameter: name"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    output  = run_words(self, 2, &exit_status, &stderr_buf,
                        "zfs", "destroy", name, NULL);

    if (exit_status != 0)
    {
        if (result != NULL)
        {
            gchar *errmsg;

            errmsg = g_strdup_printf("zfs destroy failed (exit %d): %s",
                                      exit_status,
                                      stderr_buf != NULL ? g_strstrip(stderr_buf) : "");
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  pod_variant_new_string_lossy(errmsg));
            *result = g_variant_builder_end(&rb);
            g_free(errmsg);
        }
        g_free(output);
        g_free(stderr_buf);
        return FALSE;
    }

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "error",
                              g_variant_new_string(""));
        *result = g_variant_builder_end(&rb);
    }

    g_free(output);
    g_free(stderr_buf);
    return TRUE;
}

/* --- Handler: list_snapshots --- */

static gboolean
handle_list_snapshots(PodFsZfsModule *self,
                       GVariant  *params,
                       GVariant **result)
{
    const gchar    *dataset;
    gchar          *output;
    gint            exit_status;
    gchar         **lines;
    guint           i;
    guint32         count;
    GVariantBuilder rb;
    GVariantBuilder arr;

    dataset = pod_params_get_string(params, "dataset", 0);

    if (dataset != NULL)
        output = run_words(self, 8, &exit_status, NULL,
                           "zfs", "list", "-Hp", "-t", "snapshot",
                           "-o", "name,creation", "-r", dataset, NULL);
    else
        output = run_words(self, 7, &exit_status, NULL,
                           "zfs", "list", "-Hp", "-t", "snapshot",
                           "-o", "name,creation", NULL);

    if (exit_status != 0)
    {
        g_free(output);
        return FALSE;
    }

    if (result != NULL)
    {
        g_variant_builder_init(&arr, G_VARIANT_TYPE("as"));
        count = 0;

        if (output != NULL && output[0] != '\0')
        {
            lines = g_strsplit(g_strstrip(output), "\n", -1);
            for (i = 0; lines[i] != NULL && lines[i][0] != '\0'; i++)
            {
                gchar **fields;

                fields = g_strsplit(lines[i], "\t", -1);
                if (fields[0] != NULL)
                {
                    g_variant_builder_add(&arr, "@s", pod_variant_new_string_lossy(fields[0]));
                    count++;
                }
                g_strfreev(fields);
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
    return TRUE;
}

/* --- Handler: rollback_snapshot --- */

static gboolean
handle_rollback_snapshot(PodFsZfsModule *self,
                       GVariant  *params,
                       GVariant **result)
{
    const gchar    *name;
    gchar          *output;
    gchar          *stderr_buf;
    gint            exit_status;
    GVariantBuilder rb;

    name = pod_params_get_string(params, "name", 0);
    if (name == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string("missing required parameter: name"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    output  = run_words(self, 2, &exit_status, &stderr_buf,
                        "zfs", "rollback", name, NULL);

    if (exit_status != 0)
    {
        if (result != NULL)
        {
            gchar *errmsg;

            errmsg = g_strdup_printf("zfs rollback failed (exit %d): %s",
                                      exit_status,
                                      stderr_buf != NULL ? g_strstrip(stderr_buf) : "");
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  pod_variant_new_string_lossy(errmsg));
            *result = g_variant_builder_end(&rb);
            g_free(errmsg);
        }
        g_free(output);
        g_free(stderr_buf);
        return FALSE;
    }

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "error",
                              g_variant_new_string(""));
        *result = g_variant_builder_end(&rb);
    }

    g_free(output);
    g_free(stderr_buf);
    return TRUE;
}

/* --- Handler: start_scrub --- */

static gboolean
handle_start_scrub(PodFsZfsModule *self,
                       GVariant  *params,
                       GVariant **result)
{
    const gchar    *pool;
    gchar          *output;
    gchar          *stderr_buf;
    gint            exit_status;
    GVariantBuilder rb;

    pool = pod_params_get_string(params, "pool", 0);
    if (pool == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string("missing required parameter: pool"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    output  = run_words(self, 2, &exit_status, &stderr_buf,
                        "zpool", "scrub", pool, NULL);

    if (exit_status != 0)
    {
        if (result != NULL)
        {
            gchar *errmsg;

            errmsg = g_strdup_printf("zpool scrub failed (exit %d): %s",
                                      exit_status,
                                      stderr_buf != NULL ? g_strstrip(stderr_buf) : "");
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  pod_variant_new_string_lossy(errmsg));
            *result = g_variant_builder_end(&rb);
            g_free(errmsg);
        }
        g_free(output);
        g_free(stderr_buf);
        return FALSE;
    }

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "error",
                              g_variant_new_string(""));
        *result = g_variant_builder_end(&rb);
    }

    g_free(output);
    g_free(stderr_buf);
    return TRUE;
}

/* --- Handler: get_property --- */

static gboolean
handle_get_property(PodFsZfsModule *self,
                       GVariant  *params,
                       GVariant **result)
{
    const gchar    *dataset;
    const gchar    *property;
    gchar          *output;
    gint            exit_status;
    GVariantBuilder rb;

    dataset  = pod_params_get_string(params, "dataset", 0);
    property = pod_params_get_string(params, "property", 1);

    if (dataset == NULL || property == NULL)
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

    output  = run_words(self, 5, &exit_status, NULL,
                        "zfs", "get", "-Hp", "-o", "value",
                        property, dataset, NULL);

    if (exit_status != 0)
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
        g_free(output);
        return FALSE;
    }

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));

        if (output != NULL)
        {
            g_strstrip(output);
            g_variant_builder_add(&rb, "{sv}", "value",
                                  pod_variant_new_string_lossy(output));
        }
        else
        {
            g_variant_builder_add(&rb, "{sv}", "value",
                                  g_variant_new_string(""));
        }

        g_variant_builder_add(&rb, "{sv}", "found",
                              g_variant_new_boolean(TRUE));
        *result = g_variant_builder_end(&rb);
    }

    g_free(output);
    return TRUE;
}

/* --- Handler: set_property --- */

static gboolean
handle_set_property(PodFsZfsModule *self,
                       GVariant  *params,
                       GVariant **result)
{
    const gchar    *dataset;
    const gchar    *property;
    const gchar    *value;
    gchar          *assignment;
    gchar          *output;
    gchar          *stderr_buf;
    gint            exit_status;
    GVariantBuilder rb;

    dataset  = pod_params_get_string(params, "dataset", 0);
    property = pod_params_get_string(params, "property", 1);
    value    = pod_params_get_string(params, "value", 2);

    if (dataset == NULL || property == NULL || value == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string("missing required parameter: dataset, property, and value"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    assignment = g_strdup_printf("%s=%s", property, value);
    output  = run_words(self, 2, &exit_status, &stderr_buf,
                        "zfs", "set", assignment, dataset, NULL);
    g_free(assignment);

    if (exit_status != 0)
    {
        if (result != NULL)
        {
            gchar *errmsg;

            errmsg = g_strdup_printf("zfs set failed (exit %d): %s",
                                      exit_status,
                                      stderr_buf != NULL ? g_strstrip(stderr_buf) : "");
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  pod_variant_new_string_lossy(errmsg));
            *result = g_variant_builder_end(&rb);
            g_free(errmsg);
        }
        g_free(output);
        g_free(stderr_buf);
        return FALSE;
    }

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "error",
                              g_variant_new_string(""));
        *result = g_variant_builder_end(&rb);
    }

    g_free(output);
    g_free(stderr_buf);
    return TRUE;
}

/* --- Handler: get_pool_status --- */

static gboolean
handle_get_pool_status(PodFsZfsModule  *self,
                       GVariant        *params,
                       GVariant       **result)
{
    const gchar    *pool;
    gchar          *output;
    gint            exit_status;
    gchar         **fields;
    GVariantBuilder rb;

    pool = pod_params_get_string(params, "pool", 0);

    /* Fall back to the module's configured pool_name */
    if (pool == NULL)
    {
        if (self->pool_name != NULL)
            pool = self->pool_name;
    }

    if (pool == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "name",
                                  g_variant_new_string(""));
            g_variant_builder_add(&rb, "{sv}", "health",
                                  g_variant_new_string("UNKNOWN"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    output = run_words(self, 5, &exit_status, NULL,
                       "zpool", "list", "-Hp", "-o",
                       "name,health,size,alloc,free,cap,dedup,frag",
                       pool, NULL);

    if (exit_status != 0)
    {
        g_free(output);
        return FALSE;
    }

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));

        if (output != NULL)
        {
            g_strstrip(output);
            fields = g_strsplit(output, "\t", -1);

            if (g_strv_length(fields) >= 8)
            {
                guint32 cap_pct;

                g_variant_builder_add(&rb, "{sv}", "name",
                                      pod_variant_new_string_lossy(fields[0]));
                g_variant_builder_add(&rb, "{sv}", "health",
                                      pod_variant_new_string_lossy(fields[1]));
                g_variant_builder_add(&rb, "{sv}", "size",
                                      pod_variant_new_string_lossy(fields[2]));
                g_variant_builder_add(&rb, "{sv}", "allocated",
                                      pod_variant_new_string_lossy(fields[3]));
                g_variant_builder_add(&rb, "{sv}", "free",
                                      pod_variant_new_string_lossy(fields[4]));

                cap_pct = (guint32)strtoul(fields[5], NULL, 10);
                g_variant_builder_add(&rb, "{sv}", "capacity_percent",
                                      g_variant_new_uint32(cap_pct));

                g_variant_builder_add(&rb, "{sv}", "dedup_ratio",
                                      pod_variant_new_string_lossy(fields[6]));
                g_variant_builder_add(&rb, "{sv}", "fragmentation",
                                      pod_variant_new_string_lossy(fields[7]));
            }

            g_strfreev(fields);
        }

        *result = g_variant_builder_end(&rb);
    }

    g_free(output);
    return TRUE;
}

/* --- Handler: import_pool --- */

static gboolean
handle_import_pool(PodFsZfsModule *self,
                       GVariant  *params,
                       GVariant **result)
{
    const gchar    *pool;
    gchar          *output;
    gchar          *stderr_buf;
    gint            exit_status;
    GVariantBuilder rb;

    pool = pod_params_get_string(params, "pool", 0);
    if (pool == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string("missing required parameter: pool"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    output  = run_words(self, 2, &exit_status, &stderr_buf,
                        "zpool", "import", pool, NULL);

    if (exit_status != 0)
    {
        if (result != NULL)
        {
            gchar *errmsg;

            errmsg = g_strdup_printf("zpool import failed (exit %d): %s",
                                      exit_status,
                                      stderr_buf != NULL ? g_strstrip(stderr_buf) : "");
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  pod_variant_new_string_lossy(errmsg));
            *result = g_variant_builder_end(&rb);
            g_free(errmsg);
        }
        g_free(output);
        g_free(stderr_buf);
        return FALSE;
    }

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "error",
                              g_variant_new_string(""));
        *result = g_variant_builder_end(&rb);
    }

    g_free(output);
    g_free(stderr_buf);
    return TRUE;
}

/* --- Handler: export_pool --- */

static gboolean
handle_export_pool(PodFsZfsModule *self,
                       GVariant  *params,
                       GVariant **result)
{
    const gchar    *pool;
    gchar          *output;
    gchar          *stderr_buf;
    gint            exit_status;
    GVariantBuilder rb;

    pool = pod_params_get_string(params, "pool", 0);
    if (pool == NULL)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string("missing required parameter: pool"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    output  = run_words(self, 2, &exit_status, &stderr_buf,
                        "zpool", "export", pool, NULL);

    if (exit_status != 0)
    {
        if (result != NULL)
        {
            gchar *errmsg;

            errmsg = g_strdup_printf("zpool export failed (exit %d): %s",
                                      exit_status,
                                      stderr_buf != NULL ? g_strstrip(stderr_buf) : "");
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  pod_variant_new_string_lossy(errmsg));
            *result = g_variant_builder_end(&rb);
            g_free(errmsg);
        }
        g_free(output);
        g_free(stderr_buf);
        return FALSE;
    }

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "error",
                              g_variant_new_string(""));
        *result = g_variant_builder_end(&rb);
    }

    g_free(output);
    g_free(stderr_buf);
    return TRUE;
}

/* --- PodEventHandler interface --- */

static gboolean
pod_fs_zfs_module_handle_event(PodEventHandler  *handler,
                               const gchar      *event_name,
                               GVariant         *event_data,
                               GVariant         *params,
                               GVariant        **result)
{
    PodFsZfsModule *self = POD_FS_ZFS_MODULE(handler);

    (void)event_data;

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "create_snapshot") == 0)
        return handle_create_snapshot(self, params, result);
    if (g_strcmp0(event_name, "destroy_snapshot") == 0)
        return handle_destroy_snapshot(self, params, result);
    if (g_strcmp0(event_name, "list_snapshots") == 0)
        return handle_list_snapshots(self, params, result);
    if (g_strcmp0(event_name, "rollback_snapshot") == 0)
        return handle_rollback_snapshot(self, params, result);
    if (g_strcmp0(event_name, "start_scrub") == 0)
        return handle_start_scrub(self, params, result);
    if (g_strcmp0(event_name, "get_property") == 0)
        return handle_get_property(self, params, result);
    if (g_strcmp0(event_name, "set_property") == 0)
        return handle_set_property(self, params, result);
    if (g_strcmp0(event_name, "get_pool_status") == 0)
        return handle_get_pool_status(self, params, result);
    if (g_strcmp0(event_name, "import_pool") == 0)
        return handle_import_pool(self, params, result);
    if (g_strcmp0(event_name, "export_pool") == 0)
        return handle_export_pool(self, params, result);

    return FALSE;
}

static const gchar *const *
pod_fs_zfs_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

static const PodHandlerParamInfo *
pod_fs_zfs_module_get_handler_params(PodEventHandler *self,
                                     const gchar     *handler_name,
                                     guint           *n_params)
{
    (void)self;

    if (g_strcmp0(handler_name, "create_snapshot") == 0)
    {
        *n_params = G_N_ELEMENTS(create_snapshot_params);
        return create_snapshot_params;
    }
    if (g_strcmp0(handler_name, "destroy_snapshot") == 0)
    {
        *n_params = G_N_ELEMENTS(destroy_snapshot_params);
        return destroy_snapshot_params;
    }
    if (g_strcmp0(handler_name, "list_snapshots") == 0)
    {
        *n_params = G_N_ELEMENTS(list_snapshots_params);
        return list_snapshots_params;
    }
    if (g_strcmp0(handler_name, "rollback_snapshot") == 0)
    {
        *n_params = G_N_ELEMENTS(rollback_snapshot_params);
        return rollback_snapshot_params;
    }
    if (g_strcmp0(handler_name, "start_scrub") == 0)
    {
        *n_params = G_N_ELEMENTS(start_scrub_params);
        return start_scrub_params;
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
    if (g_strcmp0(handler_name, "get_pool_status") == 0)
    {
        *n_params = G_N_ELEMENTS(get_pool_status_params);
        return get_pool_status_params;
    }
    if (g_strcmp0(handler_name, "import_pool") == 0)
    {
        *n_params = G_N_ELEMENTS(import_pool_params);
        return import_pool_params;
    }
    if (g_strcmp0(handler_name, "export_pool") == 0)
    {
        *n_params = G_N_ELEMENTS(export_pool_params);
        return export_pool_params;
    }

    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_fs_zfs_module_get_handler_return_fields(PodEventHandler *handler,
                                            const gchar     *handler_name,
                                            guint           *n_fields)
{
    (void)handler;

    if (g_strcmp0(handler_name, "create_snapshot") == 0)
    {
        *n_fields = G_N_ELEMENTS(create_snapshot_return_fields);
        return create_snapshot_return_fields;
    }
    if (g_strcmp0(handler_name, "destroy_snapshot") == 0)
    {
        *n_fields = G_N_ELEMENTS(destroy_snapshot_return_fields);
        return destroy_snapshot_return_fields;
    }
    if (g_strcmp0(handler_name, "list_snapshots") == 0)
    {
        *n_fields = G_N_ELEMENTS(list_snapshots_return_fields);
        return list_snapshots_return_fields;
    }
    if (g_strcmp0(handler_name, "rollback_snapshot") == 0)
    {
        *n_fields = G_N_ELEMENTS(rollback_snapshot_return_fields);
        return rollback_snapshot_return_fields;
    }
    if (g_strcmp0(handler_name, "start_scrub") == 0)
    {
        *n_fields = G_N_ELEMENTS(start_scrub_return_fields);
        return start_scrub_return_fields;
    }
    if (g_strcmp0(handler_name, "get_property") == 0)
    {
        *n_fields = G_N_ELEMENTS(get_property_return_fields);
        return get_property_return_fields;
    }
    if (g_strcmp0(handler_name, "set_property") == 0)
    {
        *n_fields = G_N_ELEMENTS(set_property_return_fields);
        return set_property_return_fields;
    }
    if (g_strcmp0(handler_name, "get_pool_status") == 0)
    {
        *n_fields = G_N_ELEMENTS(get_pool_status_return_fields);
        return get_pool_status_return_fields;
    }
    if (g_strcmp0(handler_name, "import_pool") == 0)
    {
        *n_fields = G_N_ELEMENTS(import_pool_return_fields);
        return import_pool_return_fields;
    }
    if (g_strcmp0(handler_name, "export_pool") == 0)
    {
        *n_fields = G_N_ELEMENTS(export_pool_return_fields);
        return export_pool_return_fields;
    }

    *n_fields = 0;
    return NULL;
}

void
pod_fs_zfs_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_fs_zfs_module_handle_event;
    iface->get_supported_handlers    = pod_fs_zfs_module_get_supported_handlers;
    iface->get_handler_params        = pod_fs_zfs_module_get_handler_params;
    iface->get_handler_return_fields = pod_fs_zfs_module_get_handler_return_fields;
}
