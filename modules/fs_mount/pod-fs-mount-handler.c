/*
 * pod-fs-mount-handler.c - Filesystem mount PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Handles mount/unmount operations and mount info queries using
 * mount(2), umount2(2), and statvfs(2) syscalls -- on FreeBSD, nmount(2)
 * and unmount(2) (see pod_fs_unmount and pod_fs_bind_mount below).
 */

#include <podomation.h>
#include <string.h>
#include <errno.h>
#include <sys/mount.h>
#include <sys/statvfs.h>
#if defined(__FreeBSD__)
#include <sys/param.h>
#include <sys/uio.h>
#endif

#include "pod-fs-mount-private.h"

/*
 * The two direct syscalls differ between Linux and FreeBSD:
 *
 *   - Unmounting is umount2(2) on Linux and unmount(2) on FreeBSD. Both
 *     take MNT_FORCE. FreeBSD has no lazy detach (MNT_DETACH): the kernel
 *     cannot leave a busy filesystem attached to nothing, so lazy_unmount
 *     fails there with ENOTSUP rather than quietly becoming a plain unmount.
 *   - A bind mount is mount(2) with MS_BIND on Linux and a nullfs mount on
 *     FreeBSD, made with nmount(2).
 */
#if defined(__FreeBSD__)
#define POD_FS_MNT_DETACH (-1)
#else
#define POD_FS_MNT_DETACH MNT_DETACH
#endif

/*
 * pod_fs_unmount:
 * @mountpoint: the mount point
 * @flags: 0, MNT_FORCE or POD_FS_MNT_DETACH
 *
 * Unmounts @mountpoint with the platform's syscall.
 *
 * Returns: 0 on success, or -1 with errno set
 */
static gint
pod_fs_unmount(const gchar *mountpoint,
               gint         flags)
{
#if defined(__FreeBSD__)
    if (flags == POD_FS_MNT_DETACH)
    {
        errno = ENOTSUP;
        return -1;
    }
    return unmount(mountpoint, flags);
#else
    return umount2(mountpoint, flags);
#endif
}

/*
 * pod_fs_bind_mount:
 * @source_path: the directory to make visible
 * @target: where to make it visible
 *
 * Makes @source_path visible at @target: MS_BIND on Linux, nullfs on
 * FreeBSD.
 *
 * Returns: 0 on success, or -1 with errno set
 */
static gint
pod_fs_bind_mount(const gchar *source_path,
                  const gchar *target)
{
#if defined(__FreeBSD__)
    gchar        key_fstype[] = "fstype";
    gchar        val_fstype[] = "nullfs";
    gchar        key_fspath[] = "fspath";
    gchar        key_target[] = "target";
    g_autofree gchar *val_fspath = g_strdup(target);
    g_autofree gchar *val_target = g_strdup(source_path);
    struct iovec iov[6];

    /* nmount(2) takes name/value pairs, each NUL-terminated string
     * counted with its terminator: mount_nullfs(8) builds the same. */
    iov[0].iov_base = key_fstype;
    iov[0].iov_len  = sizeof(key_fstype);
    iov[1].iov_base = val_fstype;
    iov[1].iov_len  = sizeof(val_fstype);
    iov[2].iov_base = key_fspath;
    iov[2].iov_len  = sizeof(key_fspath);
    iov[3].iov_base = val_fspath;
    iov[3].iov_len  = strlen(val_fspath) + 1;
    iov[4].iov_base = key_target;
    iov[4].iov_len  = sizeof(key_target);
    iov[5].iov_base = val_target;
    iov[5].iov_len  = strlen(val_target) + 1;

    return nmount(iov, (guint)G_N_ELEMENTS(iov), 0);
#else
    return mount(source_path, target, NULL, MS_BIND, NULL);
#endif
}

static const gchar *handler_events[] = {
    "mount", "unmount", "lazy_unmount", "force_unmount",
    "remount", "bind_mount", "is_mounted", "get_info", "get_usage",
    NULL
};

/* --- Parameter extraction helpers --- */

static const gchar *
get_string_param(GVariant *params, const gchar *name)
{
    const gchar *val = NULL;

    if (params == NULL)
        return NULL;

    if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        g_variant_lookup(params, name, "&s", &val);
        return val;
    }

    return NULL;
}

/*
 * get_positional_string:
 *
 * Extract a positional string from a tuple variant at the given index.
 */
static const gchar *
get_positional_string(GVariant *params, gsize index)
{
    GVariant *child;
    const gchar *val;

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

    val = g_variant_get_string(child, NULL);
    g_variant_unref(child);
    return val;
}

/*
 * resolve_param:
 *
 * Try to get a parameter by name from a{sv} dict, or by positional
 * index from a tuple.
 */
static const gchar *
resolve_param(GVariant *params, const gchar *name, gsize pos_index)
{
    const gchar *val;

    val = get_string_param(params, name);
    if (val != NULL)
        return val;

    return get_positional_string(params, pos_index);
}

/* --- Handler: mount --- */

static gboolean
handle_mount(PodEventHandler  *handler,
             GVariant         *params,
             GVariant        **result)
{
    const gchar *device;
    const gchar *mountpoint;
    const gchar *fstype;
    const gchar *options;
    gchar       *argv[8];
    gint         argc;
    gchar       *std_out = NULL;
    gchar       *std_err = NULL;
    gint         exit_status;
    GError      *error = NULL;
    gboolean     ok;
    GVariantBuilder rb;

    (void)handler;

    device     = resolve_param(params, "device",     0);
    mountpoint = resolve_param(params, "mountpoint", 1);
    fstype     = resolve_param(params, "fstype",     2);
    options    = resolve_param(params, "options",    3);

    if (device == NULL || mountpoint == NULL)
    {
        g_warning("FsMountModule: mount requires device and mountpoint");
        return FALSE;
    }

    if (fstype == NULL)
        fstype = "auto";

    /*
     * Use /usr/bin/mount rather than mount(2) directly because
     * mount(2) requires CAP_SYS_ADMIN and /usr/bin/mount may be
     * setuid or use helper programs.
     */
    argc = 0;
    argv[argc++] = "/usr/bin/mount";
    argv[argc++] = "-t";
    argv[argc++] = (gchar *)fstype;
    if (options != NULL && options[0] != '\0')
    {
        argv[argc++] = "-o";
        argv[argc++] = (gchar *)options;
    }
    argv[argc++] = (gchar *)device;
    argv[argc++] = (gchar *)mountpoint;
    argv[argc]   = NULL;

    {
        PodFsMountModule  *self = POD_FS_MOUNT_MODULE(handler);
        gchar            **wrapped;

        /* Run on the pod's host when one is configured. */
        wrapped = pod_fs_mount_wrap_argv(self, (const gchar *const *)argv);

        /* Bounded: mount(8) can block on a dead NFS server, and ssh on an
         * unreachable host; handlers run on the engine main loop. */
        ok = pod_subprocess_run_sync((const gchar *const *)wrapped, NULL,
                                     FS_MOUNT_COMMAND_TIMEOUT_MS,
                                     &std_out, &std_err, &exit_status,
                                     &error);
        g_strfreev(wrapped);
    }

    if (!ok)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                pod_variant_new_string_lossy(error != NULL ? error->message :
                                     "spawn failed"));
            *result = g_variant_builder_end(&rb);
        }
        g_free(std_out);
        g_free(std_err);
        g_clear_error(&error);
        return FALSE;
    }

    if (exit_status != 0)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                pod_variant_new_string_lossy((std_err != NULL && std_err[0] != '\0')
                                     ? std_err : "mount failed"));
            *result = g_variant_builder_end(&rb);
        }
        g_free(std_out);
        g_free(std_err);
        g_clear_error(&error);
        return FALSE;
    }

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
            g_variant_new_boolean(TRUE));
        *result = g_variant_builder_end(&rb);
    }

    g_free(std_out);
    g_free(std_err);
    return TRUE;
}

/* --- Handler: unmount --- */

static gboolean
handle_unmount_impl(PodEventHandler  *handler,
                    GVariant         *params,
                    GVariant        **result,
                    gint              flags)
{
    const gchar *mountpoint;
    gint         ret;
    GVariantBuilder rb;

    (void)handler;

    mountpoint = resolve_param(params, "mountpoint", 0);

    if (mountpoint == NULL)
    {
        g_warning("FsMountModule: unmount requires mountpoint");
        return FALSE;
    }

    ret = pod_fs_unmount(mountpoint, flags);

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));

        if (ret == 0)
        {
            g_variant_builder_add(&rb, "{sv}", "success",
                g_variant_new_boolean(TRUE));
        }
        else
        {
            g_variant_builder_add(&rb, "{sv}", "success",
                g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                pod_variant_new_string_lossy(g_strerror(errno)));
        }

        *result = g_variant_builder_end(&rb);
    }

    return ret == 0;
}

/* --- Handler: remount --- */

static gboolean
handle_remount(PodEventHandler  *handler,
               GVariant         *params,
               GVariant        **result)
{
    const gchar *mountpoint;
    const gchar *options;
    gchar       *argv[6];
    gint         argc;
    gchar       *std_out = NULL;
    gchar       *std_err = NULL;
    gint         exit_status;
    GError      *error = NULL;
    gboolean     ok;
    GVariantBuilder rb;

    (void)handler;

    mountpoint = resolve_param(params, "mountpoint", 0);
    options    = resolve_param(params, "options",    1);

    if (mountpoint == NULL || options == NULL)
    {
        g_warning("FsMountModule: remount requires mountpoint and options");
        return FALSE;
    }

    argc = 0;
    argv[argc++] = "/usr/bin/mount";
    argv[argc++] = "-o";
    /* Prepend "remount," to the options */
    argv[argc]   = g_strdup_printf("remount,%s", options);
    argc++;
    argv[argc++] = (gchar *)mountpoint;
    argv[argc]   = NULL;

    {
        PodFsMountModule  *self = POD_FS_MOUNT_MODULE(handler);
        gchar            **wrapped;

        wrapped = pod_fs_mount_wrap_argv(self, (const gchar *const *)argv);

        ok = pod_subprocess_run_sync((const gchar *const *)wrapped, NULL,
                                     FS_MOUNT_COMMAND_TIMEOUT_MS,
                                     &std_out, &std_err, &exit_status,
                                     &error);
        g_strfreev(wrapped);
    }

    if (ok)
        ok = (exit_status == 0);

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));

        if (!ok)
        {
            g_variant_builder_add(&rb, "{sv}", "success",
                g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                pod_variant_new_string_lossy(std_err != NULL ? std_err :
                    (error != NULL ? error->message : "remount failed")));
        }
        else
        {
            g_variant_builder_add(&rb, "{sv}", "success",
                g_variant_new_boolean(TRUE));
        }

        *result = g_variant_builder_end(&rb);
    }

    g_free(argv[2]); /* the g_strdup_printf'd remount string */
    g_free(std_out);
    g_free(std_err);
    g_clear_error(&error);

    return ok;
}

/* --- Handler: bind_mount --- */

static gboolean
handle_bind_mount(PodEventHandler  *handler,
                  GVariant         *params,
                  GVariant        **result)
{
    const gchar *source_path;
    const gchar *target;
    gint         ret;
    GVariantBuilder rb;

    (void)handler;

    source_path = resolve_param(params, "source", 0);
    target      = resolve_param(params, "target", 1);

    if (source_path == NULL || target == NULL)
    {
        g_warning("FsMountModule: bind_mount requires source and target");
        return FALSE;
    }

    ret = pod_fs_bind_mount(source_path, target);

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));

        if (ret == 0)
        {
            g_variant_builder_add(&rb, "{sv}", "success",
                g_variant_new_boolean(TRUE));
        }
        else
        {
            g_variant_builder_add(&rb, "{sv}", "success",
                g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                pod_variant_new_string_lossy(g_strerror(errno)));
        }

        *result = g_variant_builder_end(&rb);
    }

    return ret == 0;
}

/* --- Handler: is_mounted --- */

static gboolean
handle_is_mounted(PodEventHandler  *handler,
                  GVariant         *params,
                  GVariant        **result)
{
    const gchar    *mountpoint;
    GHashTable     *mounts;
    GHashTableIter  iter;
    gpointer        key;
    gpointer        value;
    MountEntry     *entry;
    gboolean        found;
    GVariantBuilder rb;

    (void)handler;

    mountpoint = resolve_param(params, "mountpoint", 0);

    if (mountpoint == NULL)
    {
        g_warning("FsMountModule: is_mounted requires mountpoint");
        return FALSE;
    }

    mounts = parse_mountinfo();
    found = FALSE;

    g_hash_table_iter_init(&iter, mounts);
    while (g_hash_table_iter_next(&iter, &key, &value))
    {
        entry = value;
        if (g_strcmp0(entry->mountpoint, mountpoint) == 0)
        {
            found = TRUE;
            break;
        }
    }

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "mounted",
            g_variant_new_boolean(found));

        if (found)
        {
            g_variant_builder_add(&rb, "{sv}", "device",
                pod_variant_new_string_lossy(entry->device));
            g_variant_builder_add(&rb, "{sv}", "fstype",
                pod_variant_new_string_lossy(entry->fstype));
            g_variant_builder_add(&rb, "{sv}", "options",
                pod_variant_new_string_lossy(entry->options));
        }

        *result = g_variant_builder_end(&rb);
    }

    g_hash_table_destroy(mounts);
    return TRUE;
}

/* --- Handler: get_info --- */

static gboolean
handle_get_info(PodEventHandler  *handler,
                GVariant         *params,
                GVariant        **result)
{
    const gchar    *mountpoint;
    GHashTable     *mounts;
    GHashTableIter  iter;
    gpointer        key;
    gpointer        value;
    MountEntry     *entry;
    gboolean        found;
    GVariantBuilder rb;

    (void)handler;

    mountpoint = resolve_param(params, "mountpoint", 0);

    if (mountpoint == NULL)
    {
        g_warning("FsMountModule: get_info requires mountpoint");
        return FALSE;
    }

    mounts = parse_mountinfo();
    found = FALSE;

    g_hash_table_iter_init(&iter, mounts);
    while (g_hash_table_iter_next(&iter, &key, &value))
    {
        entry = value;
        if (g_strcmp0(entry->mountpoint, mountpoint) == 0)
        {
            found = TRUE;
            break;
        }
    }

    if (!found)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "found",
                g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                g_variant_new_string("mountpoint not found"));
            *result = g_variant_builder_end(&rb);
        }
        g_hash_table_destroy(mounts);
        return FALSE;
    }

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "found",
            g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "mount_id",
            pod_variant_new_string_lossy(entry->mount_id));
        g_variant_builder_add(&rb, "{sv}", "device",
            pod_variant_new_string_lossy(entry->device));
        g_variant_builder_add(&rb, "{sv}", "mountpoint",
            pod_variant_new_string_lossy(entry->mountpoint));
        g_variant_builder_add(&rb, "{sv}", "fstype",
            pod_variant_new_string_lossy(entry->fstype));
        g_variant_builder_add(&rb, "{sv}", "options",
            pod_variant_new_string_lossy(entry->options));
        *result = g_variant_builder_end(&rb);
    }

    g_hash_table_destroy(mounts);
    return TRUE;
}

/* --- Handler: get_usage --- */

static gboolean
handle_get_usage(PodEventHandler  *handler,
                 GVariant         *params,
                 GVariant        **result)
{
    const gchar    *mountpoint;
    struct statvfs  st;
    guint64         total_bytes;
    guint64         available_bytes;
    guint64         used_bytes;
    gdouble         use_percent;
    guint64         inodes_total;
    guint64         inodes_used;
    GVariantBuilder rb;

    (void)handler;

    mountpoint = resolve_param(params, "mountpoint", 0);

    if (mountpoint == NULL)
    {
        g_warning("FsMountModule: get_usage requires mountpoint");
        return FALSE;
    }

    if (statvfs(mountpoint, &st) != 0)
    {
        if (result != NULL)
        {
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "error",
                pod_variant_new_string_lossy(g_strerror(errno)));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    total_bytes     = (guint64)st.f_frsize * (guint64)st.f_blocks;
    available_bytes = (guint64)st.f_frsize * (guint64)st.f_bavail;
    used_bytes      = total_bytes - ((guint64)st.f_frsize * (guint64)st.f_bfree);
    inodes_total    = (guint64)st.f_files;
    inodes_used     = (guint64)(st.f_files - st.f_ffree);

    if (total_bytes > 0)
        use_percent = (gdouble)used_bytes / (gdouble)total_bytes * 100.0;
    else
        use_percent = 0.0;

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "total_bytes",
            g_variant_new_uint64(total_bytes));
        g_variant_builder_add(&rb, "{sv}", "used_bytes",
            g_variant_new_uint64(used_bytes));
        g_variant_builder_add(&rb, "{sv}", "available_bytes",
            g_variant_new_uint64(available_bytes));
        g_variant_builder_add(&rb, "{sv}", "use_percent",
            g_variant_new_double(use_percent));
        g_variant_builder_add(&rb, "{sv}", "inodes_total",
            g_variant_new_uint64(inodes_total));
        g_variant_builder_add(&rb, "{sv}", "inodes_used",
            g_variant_new_uint64(inodes_used));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

/* --- PodEventHandler interface --- */

static gboolean
pod_fs_mount_module_handle_event(PodEventHandler  *handler,
                                 const gchar      *event_name,
                                 GVariant         *event_data,
                                 GVariant         *params,
                                 GVariant        **result)
{
    (void)event_data;

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "mount") == 0)
        return handle_mount(handler, params, result);

    if (g_strcmp0(event_name, "unmount") == 0)
        return handle_unmount_impl(handler, params, result, 0);

    if (g_strcmp0(event_name, "lazy_unmount") == 0)
        return handle_unmount_impl(handler, params, result, POD_FS_MNT_DETACH);

    if (g_strcmp0(event_name, "force_unmount") == 0)
        return handle_unmount_impl(handler, params, result, MNT_FORCE);

    if (g_strcmp0(event_name, "remount") == 0)
        return handle_remount(handler, params, result);

    if (g_strcmp0(event_name, "bind_mount") == 0)
        return handle_bind_mount(handler, params, result);

    if (g_strcmp0(event_name, "is_mounted") == 0)
        return handle_is_mounted(handler, params, result);

    if (g_strcmp0(event_name, "get_info") == 0)
        return handle_get_info(handler, params, result);

    if (g_strcmp0(event_name, "get_usage") == 0)
        return handle_get_usage(handler, params, result);

    return FALSE;
}

static const gchar *const *
pod_fs_mount_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

/* --- Parameter introspection --- */

static const PodHandlerParamInfo mount_params[] = {
    { "device",     "string", "Device to mount (e.g. /dev/sda1)",          TRUE  },
    { "mountpoint", "string", "Target mountpoint directory",               TRUE  },
    { "fstype",     "string", "Filesystem type (default: auto)",           FALSE },
    { "options",    "string", "Mount options (e.g. ro,noatime)",           FALSE }
};

static const PodHandlerParamInfo unmount_params[] = {
    { "mountpoint", "string", "Mountpoint to unmount", TRUE }
};

static const PodHandlerParamInfo remount_params[] = {
    { "mountpoint", "string", "Mountpoint to remount",          TRUE },
    { "options",    "string", "New mount options (e.g. ro)",    TRUE }
};

static const PodHandlerParamInfo bind_mount_params[] = {
    { "source", "string", "Source path for bind mount",       TRUE },
    { "target", "string", "Target mountpoint for bind mount", TRUE }
};

static const PodHandlerParamInfo is_mounted_params[] = {
    { "mountpoint", "string", "Mountpoint to check", TRUE }
};

static const PodHandlerParamInfo get_info_params[] = {
    { "mountpoint", "string", "Mountpoint to query", TRUE }
};

static const PodHandlerParamInfo get_usage_params[] = {
    { "mountpoint", "string", "Mountpoint to query usage for", TRUE }
};

static const PodHandlerParamInfo *
pod_fs_mount_module_get_handler_params(PodEventHandler *self,
                                       const gchar     *handler_name,
                                       guint           *n_params)
{
    (void)self;

    if (g_strcmp0(handler_name, "mount") == 0)
    {
        *n_params = G_N_ELEMENTS(mount_params);
        return mount_params;
    }

    if (g_strcmp0(handler_name, "unmount") == 0 ||
        g_strcmp0(handler_name, "lazy_unmount") == 0 ||
        g_strcmp0(handler_name, "force_unmount") == 0)
    {
        *n_params = G_N_ELEMENTS(unmount_params);
        return unmount_params;
    }

    if (g_strcmp0(handler_name, "remount") == 0)
    {
        *n_params = G_N_ELEMENTS(remount_params);
        return remount_params;
    }

    if (g_strcmp0(handler_name, "bind_mount") == 0)
    {
        *n_params = G_N_ELEMENTS(bind_mount_params);
        return bind_mount_params;
    }

    if (g_strcmp0(handler_name, "is_mounted") == 0)
    {
        *n_params = G_N_ELEMENTS(is_mounted_params);
        return is_mounted_params;
    }

    if (g_strcmp0(handler_name, "get_info") == 0)
    {
        *n_params = G_N_ELEMENTS(get_info_params);
        return get_info_params;
    }

    if (g_strcmp0(handler_name, "get_usage") == 0)
    {
        *n_params = G_N_ELEMENTS(get_usage_params);
        return get_usage_params;
    }

    *n_params = 0;
    return NULL;
}

/* --- Return field introspection --- */

static const PodHandlerReturnInfo mount_return_fields[] = {
    { "success", "boolean", "Whether the mount operation succeeded" },
    { "error",   "string",  "Error message if mount failed" }
};

static const PodHandlerReturnInfo unmount_return_fields[] = {
    { "success", "boolean", "Whether the unmount operation succeeded" },
    { "error",   "string",  "Error message if unmount failed" }
};

static const PodHandlerReturnInfo remount_return_fields[] = {
    { "success", "boolean", "Whether the remount operation succeeded" },
    { "error",   "string",  "Error message if remount failed" }
};

static const PodHandlerReturnInfo bind_mount_return_fields[] = {
    { "success", "boolean", "Whether the bind mount succeeded" },
    { "error",   "string",  "Error message if bind mount failed" }
};

static const PodHandlerReturnInfo is_mounted_return_fields[] = {
    { "mounted", "boolean", "Whether the mountpoint is currently mounted" },
    { "device",  "string",  "Device name (if mounted)" },
    { "fstype",  "string",  "Filesystem type (if mounted)" },
    { "options", "string",  "Mount options (if mounted)" }
};

static const PodHandlerReturnInfo get_info_return_fields[] = {
    { "found",      "boolean", "Whether the mountpoint was found" },
    { "mount_id",   "string",  "Kernel mount ID" },
    { "device",     "string",  "Device name" },
    { "mountpoint", "string",  "Mountpoint path" },
    { "fstype",     "string",  "Filesystem type" },
    { "options",    "string",  "Mount options" }
};

static const PodHandlerReturnInfo get_usage_return_fields[] = {
    { "total_bytes",     "uint64", "Total filesystem size in bytes" },
    { "used_bytes",      "uint64", "Used space in bytes" },
    { "available_bytes", "uint64", "Available space in bytes" },
    { "use_percent",     "double", "Usage percentage (0-100)" },
    { "inodes_total",    "uint64", "Total number of inodes" },
    { "inodes_used",     "uint64", "Number of used inodes" }
};

#define RETURN_FIELDS_CASE(name, arr) \
    if (g_strcmp0(handler_name, #name) == 0) { \
        *n_fields = G_N_ELEMENTS(arr); \
        return arr; \
    }

static const PodHandlerReturnInfo *
pod_fs_mount_module_get_handler_return_fields(PodEventHandler *handler,
                                              const gchar     *handler_name,
                                              guint           *n_fields)
{
    (void)handler;

    RETURN_FIELDS_CASE(mount,        mount_return_fields);
    RETURN_FIELDS_CASE(unmount,      unmount_return_fields);
    RETURN_FIELDS_CASE(lazy_unmount, unmount_return_fields);
    RETURN_FIELDS_CASE(force_unmount, unmount_return_fields);
    RETURN_FIELDS_CASE(remount,      remount_return_fields);
    RETURN_FIELDS_CASE(bind_mount,   bind_mount_return_fields);
    RETURN_FIELDS_CASE(is_mounted,   is_mounted_return_fields);
    RETURN_FIELDS_CASE(get_info,     get_info_return_fields);
    RETURN_FIELDS_CASE(get_usage,    get_usage_return_fields);

    *n_fields = 0;
    return NULL;
}

void
pod_fs_mount_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_fs_mount_module_handle_event;
    iface->get_supported_handlers    = pod_fs_mount_module_get_supported_handlers;
    iface->get_handler_params        = pod_fs_mount_module_get_handler_params;
    iface->get_handler_return_fields = pod_fs_mount_module_get_handler_return_fields;
}
