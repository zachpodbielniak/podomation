/* pod-fileio-module.c -- File I/O handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Handler-only module providing file operations (read, write, copy, move,
 * delete, list), data format parsing (CSV, JSON, XML), and encoding
 * utilities (base64, checksums).
 */

/* O_PATH */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <podomation.h>

#include <json-glib/json-glib.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

#include "core/pod-key-cost-private.h"
#include "pod-fileio-module.h"

/* ------------------------------------------------------------------ */
/* Constants                                                           */
/* ------------------------------------------------------------------ */

#define DEFAULT_MAX_FILE_SIZE  (50ULL * 1024 * 1024)  /* 50 MB */
#define FILE_COPY_PIECE        (256 * 1024)

/* ------------------------------------------------------------------ */
/* Config                                                              */
/* ------------------------------------------------------------------ */

typedef struct _PodFileioConfig {
    gboolean  enabled;
    gchar    *base_path;       /* optional: restrict operations to this dir */
    guint64   max_file_size;   /* max readable file size in bytes */
} PodFileioConfig;

/* ------------------------------------------------------------------ */
/* Instance structure                                                  */
/* ------------------------------------------------------------------ */

struct _PodFileioModule
{
    PodModule        parent_instance;

    PodFileioConfig  config;
};

/* ------------------------------------------------------------------ */
/* Supported handlers (NULL-terminated)                                */
/* ------------------------------------------------------------------ */

static const gchar *fileio_handler_names[] = {
    "read_file",
    "write_file",
    "append_file",
    "delete_file",
    "copy_file",
    "move_file",
    "file_exists",
    "list_directory",
    "read_csv",
    "write_csv",
    "parse_json",
    "to_json",
    "parse_xml",
    "base64_encode",
    "base64_decode",
    "checksum",
    NULL
};

/* ------------------------------------------------------------------ */
/* Forward declarations                                                */
/* ------------------------------------------------------------------ */

static void pod_fileio_module_event_handler_init (PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (PodFileioModule,
                                pod_fileio_module,
                                POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE (POD_TYPE_EVENT_HANDLER,
                           pod_fileio_module_event_handler_init))

/* ------------------------------------------------------------------ */
/* Helpers: parameter extraction                                       */
/* ------------------------------------------------------------------ */

static const gchar *
param_string (GVariant *params, gsize idx)
{
    GVariant    *child;
    const gchar *val;

    if (params == NULL ||
        !g_variant_is_of_type (params, G_VARIANT_TYPE_TUPLE))
        return NULL;

    if (idx >= g_variant_n_children (params))
        return NULL;

    child = g_variant_get_child_value (params, idx);
    if (g_variant_is_of_type (child, G_VARIANT_TYPE_STRING))
        val = g_variant_get_string (child, NULL);
    else
        val = NULL;
    g_variant_unref (child);
    return val;
}

/* ------------------------------------------------------------------ */
/* Helpers: path resolution                                            */
/* ------------------------------------------------------------------ */

/*
 * real_path:
 *
 * The path with "." and "..", and every link in the part of it that
 * exists, resolved. The last names may not exist yet (a file about to be
 * written), so the longest existing leading part is resolved and the rest
 * put back.
 */
static gchar *
real_path (const gchar *path)
{
    g_autofree gchar *head = g_canonicalize_filename (path, NULL);
    g_autofree gchar *tail = g_strdup ("");

    for (;;)
    {
        g_autofree gchar *parent = NULL;
        g_autofree gchar *name   = NULL;
        gchar            *joined;
        char             *found;

        found = realpath (head, NULL);
        if (found != NULL)
        {
            gchar *result;

            result = (*tail != '\0') ? g_build_filename (found, tail, NULL)
                                     : g_strdup (found);
            free (found);
            return result;
        }

        /*
         * Only a name that is not there may be left as it is. A link that
         * leads nowhere is there, and a write through it would make its
         * target.
         */
        if (errno != ENOENT ||
            g_file_test (head, G_FILE_TEST_IS_SYMLINK) ||
            g_strcmp0 (head, "/") == 0)
            return NULL;

        name   = g_path_get_basename (head);
        parent = g_path_get_dirname (head);
        joined = (*tail != '\0') ? g_build_filename (name, tail, NULL)
                                 : g_strdup (name);
        g_free (tail);
        tail = joined;
        g_free (head);
        head = g_steal_pointer (&parent);
    }
}

/*
 * FilePlace:
 *
 * Where a handler works: a name in a directory held open. With a base_path
 * the directory was reached from the base one name at a time and through
 * no link, so whatever is swapped for a link after the path was looked at,
 * nothing outside the base is reached. With none it is the working
 * directory and the path as it was given.
 */
typedef struct
{
    gint     dir;       /* AT_FDCWD, or a descriptor of our own */
    gchar   *name;
    gboolean beneath;   /* the name itself may not be a link */
} FilePlace;

static void
file_place_clear (FilePlace *place)
{
    if (place->dir >= 0)
        close (place->dir);
    place->dir = AT_FDCWD;
    g_clear_pointer (&place->name, g_free);
}

G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC (FilePlace, file_place_clear)

#define FILE_PLACE_INIT { AT_FDCWD, NULL, FALSE }

static gboolean
file_failed (GError      **error,
             const gchar  *name)
{
    gint saved = errno;

    g_set_error (error, G_FILE_ERROR, g_file_error_from_errno (saved),
                 "%s: %s", name, g_strerror (saved));
    return FALSE;
}

/*
 * file_place_walk:
 * @base: the directory to stay in
 * @inside: a path below it, without "." and ".."
 *
 * Opens the directory of @inside. This is what holds: the names were
 * resolved a moment ago, and one that has become a link since is refused
 * by the kernel, not followed.
 */
static gboolean
file_place_walk (FilePlace    *place,
                 const gchar  *base,
                 const gchar  *inside,
                 GError      **error)
{
    g_auto(GStrv) names = g_strsplit (inside, "/", -1);
    const gchar  *name = NULL;
    gint          dir;
    guint         i;

    dir = open (base, O_PATH | O_DIRECTORY | O_CLOEXEC);
    if (dir < 0)
        return file_failed (error, base);

    for (i = 0; names[i] != NULL; i++)
    {
        gint next;

        if (*names[i] == '\0')
            continue;

        if (name != NULL)
        {
            next = openat (dir, name,
                           O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            if (next < 0)
            {
                file_failed (error, name);
                close (dir);
                return FALSE;
            }
            close (dir);
            dir = next;
        }
        name = names[i];
    }

    place->dir     = dir;
    place->name    = g_strdup (name != NULL ? name : ".");
    place->beneath = TRUE;
    return TRUE;
}

/*
 * find_place:
 * @itself: work on @path itself when it is a link, not on what it leads to
 *
 * Finds @path, which with a base_path has to be in it. A link on the way is
 * followed as long as it stays inside.
 */
static gboolean
find_place (PodFileioModule *self,
            const gchar     *path,
            gboolean         itself,
            FilePlace       *place)
{
    g_autofree gchar  *base     = NULL;
    g_autofree gchar  *joined   = NULL;
    g_autofree gchar  *resolved = NULL;
    g_autoptr(GError)  error    = NULL;
    gsize              len;

    if (path == NULL)
        return FALSE;

    if (self->config.base_path == NULL || self->config.base_path[0] == '\0')
    {
        place->name = g_strdup (path);
        return TRUE;
    }

    joined = g_path_is_absolute (path)
        ? g_strdup (path)
        : g_build_filename (self->config.base_path, path, NULL);

    base = real_path (self->config.base_path);
    if (itself)
    {
        g_autofree gchar *whole  = g_canonicalize_filename (joined, NULL);
        g_autofree gchar *parent = g_path_get_dirname (whole);
        g_autofree gchar *name   = g_path_get_basename (whole);
        g_autofree gchar *real   = real_path (parent);

        if (real != NULL)
            resolved = g_build_filename (real, name, NULL);
    }
    else
        resolved = real_path (joined);

    /* Inside means the directory itself or below it: "/data" is not "/database". */
    len = (base != NULL) ? strlen (base) : 0;
    if (base == NULL || resolved == NULL ||
        !g_str_has_prefix (resolved, base) ||
        (len > 1 && resolved[len] != '\0' && resolved[len] != '/'))
    {
        g_info ("FileioModule: path '%s' escapes base_path '%s'",
                path, self->config.base_path);
        return FALSE;
    }

    if (!file_place_walk (place, self->config.base_path, resolved + len,
                          &error))
    {
        g_info ("FileioModule: %s", error->message);
        return FALSE;
    }
    return TRUE;
}

/* Opens @place, which has to be the thing itself when it is in a base. */
static gint
file_place_open (const FilePlace *place,
                 gint             flags)
{
    return openat (place->dir, place->name,
                   flags | O_CLOEXEC | (place->beneath ? O_NOFOLLOW : 0),
                   0666);
}

static gboolean
file_place_stat (const FilePlace *place,
                 struct stat     *st)
{
    return fstatat (place->dir, place->name, st,
                    place->beneath ? AT_SYMLINK_NOFOLLOW : 0) == 0;
}

/*
 * file_place_read:
 * @limit: how much there may be, or 0 for any amount
 *
 * Reads the whole file, with a NUL after it.
 */
static gboolean
file_place_read (const FilePlace  *place,
                 guint64           limit,
                 gchar           **contents,
                 gsize            *length,
                 GError          **error)
{
    g_autoptr(GString) text = NULL;
    struct stat        st;
    gchar              chunk[16384];
    gssize             got;
    gint               fd;

    fd = file_place_open (place, O_RDONLY);
    if (fd < 0)
        return file_failed (error, place->name);

    text = g_string_new (NULL);
    if (fstat (fd, &st) == 0 && limit > 0 && st.st_size > 0 &&
        (guint64) st.st_size > limit)
        goto too_large;

    while ((got = read (fd, chunk, sizeof (chunk))) != 0)
    {
        if (got < 0)
        {
            if (errno == EINTR)
                continue;
            file_failed (error, place->name);
            close (fd);
            return FALSE;
        }
        /* Counted as it comes: not every file says how long it is. */
        if (limit > 0 && text->len + (gsize) got > limit)
            goto too_large;
        g_string_append_len (text, chunk, got);
    }

    close (fd);
    *length   = text->len;
    *contents = g_string_free (g_steal_pointer (&text), FALSE);
    return TRUE;

too_large:
    close (fd);
    g_set_error (error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE,
                 "'%s' exceeds max size (%" G_GUINT64_FORMAT " bytes)",
                 place->name, limit);
    return FALSE;
}

static gboolean
write_all (gint         fd,
           const gchar *data,
           gsize        length)
{
    while (length > 0)
    {
        gssize put = write (fd, data, length);

        if (put < 0)
        {
            if (errno == EINTR)
                continue;
            return FALSE;
        }
        data   += put;
        length -= (gsize) put;
    }
    return TRUE;
}

/*
 * file_place_begin:
 * @like: (nullable): the file whose mode the new one gets; with none it is
 *   the umask's to say
 * @temporary: (out): the new file's name until file_place_finish()
 *
 * Makes the file that is to take @place, beside it. Its mode is right
 * before anything is in it: what is private must not be readable for a
 * moment either.
 */
static gint
file_place_begin (const FilePlace    *place,
                  const struct stat  *like,
                  gchar             **temporary,
                  GError            **error)
{
    struct stat made;
    gint        fd = -1;
    guint       i;

    for (i = 0; fd < 0 && i < 100; i++)
    {
        g_free (*temporary);
        *temporary = g_strdup_printf ("%s.%08x", place->name,
                                      g_random_int ());
        fd = openat (place->dir, *temporary,
                     O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
                     like != NULL ? 0600 : 0666);
        if (fd < 0 && errno != EEXIST)
            break;
    }
    if (fd < 0)
    {
        file_failed (error, place->name);
        return -1;
    }

    /* A file system without modes refuses, and has the same for all. */
    if (like != NULL && fchmod (fd, like->st_mode & 07777) != 0)
    {
        gint saved = errno;

        if (fstat (fd, &made) != 0 ||
            (made.st_mode & 0777 & ~like->st_mode) != 0)
        {
            errno = saved;
            file_failed (error, place->name);
            close (fd);
            unlinkat (place->dir, *temporary, 0);
            return -1;
        }
    }
    return fd;
}

/*
 * file_place_finish:
 * @ok: whether @fd, which this closes, has everything in it; errno says
 *   why not
 *
 * Has the new file appear at @place, or takes it away again. No reader sees
 * half of one, and a link there is replaced, not written through.
 */
static gboolean
file_place_finish (const FilePlace  *place,
                   gint              fd,
                   const gchar      *temporary,
                   gboolean          ok,
                   GError          **error)
{
    struct stat old;
    gint        saved;

    /* The old contents are only given up for new ones that are there. */
    if (ok && file_place_stat (place, &old) && old.st_size > 0)
        ok = fsync (fd) == 0;

    saved = errno;
    if (close (fd) != 0)
        ok = FALSE;
    else
        errno = saved;

    if (ok)
        ok = renameat (place->dir, temporary, place->dir, place->name) == 0;

    if (!ok)
    {
        file_failed (error, place->name);
        unlinkat (place->dir, temporary, 0);
    }
    return ok;
}

/* Writes a whole file. One that is there already keeps its mode, and gets
 * the owner and group of a new file, as g_file_set_contents() has it. */
static gboolean
file_place_write (const FilePlace  *place,
                  const gchar      *data,
                  gsize             length,
                  GError          **error)
{
    g_autofree gchar *temporary = NULL;
    struct stat       old;
    gboolean          replaces;
    gint              fd;

    replaces = file_place_stat (place, &old) && S_ISREG (old.st_mode);
    fd = file_place_begin (place, replaces ? &old : NULL, &temporary, error);
    if (fd < 0)
        return FALSE;

    return file_place_finish (place, fd, temporary,
                              write_all (fd, data, length), error);
}

/* Copies what is left of one file to another, a piece at a time: it may be
 * larger than the memory there is. */
static gboolean
copy_all (gint from,
          gint to)
{
    g_autofree gchar *piece = g_malloc (FILE_COPY_PIECE);

    for (;;)
    {
        gssize got = read (from, piece, FILE_COPY_PIECE);

        if (got == 0)
            return TRUE;
        if (got < 0 && errno == EINTR)
            continue;
        if (got < 0 || !write_all (to, piece, (gsize) got))
            return FALSE;
    }
}

/* Copies one file to another, with its mode and time. */
static gboolean
file_place_copy (const FilePlace  *from,
                 const FilePlace  *to,
                 GError          **error)
{
    g_autofree gchar *temporary = NULL;
    struct timespec   times[2];
    struct stat       st;
    gboolean          ok;
    gint              source;
    gint              fd;

    /* Looked at first, since opening a pipe waits for its other end. */
    if (!file_place_stat (from, &st))
        return file_failed (error, from->name);
    if (!S_ISREG (st.st_mode))
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_REGULAR_FILE,
                     "'%s' is not a file", from->name);
        return FALSE;
    }
    source = file_place_open (from, O_RDONLY);
    if (source < 0)
        return file_failed (error, from->name);
    if (fstat (source, &st) != 0)
    {
        file_failed (error, from->name);
        close (source);
        return FALSE;
    }
    st.st_mode &= ~(mode_t) 07000;

    fd = file_place_begin (to, &st, &temporary, error);
    if (fd < 0)
    {
        close (source);
        return FALSE;
    }

    ok = copy_all (source, fd);
    if (ok)
    {
        times[0] = st.st_atim;
        times[1] = st.st_mtim;
        futimens (fd, times);
    }
    ok = file_place_finish (to, fd, temporary, ok, error);
    close (source);
    return ok;
}

/* Moves @from, itself if it is a link, over @to. */
static gboolean
file_place_move (const FilePlace  *from,
                 const FilePlace  *to,
                 GError          **error)
{
    struct stat st;

    if (file_place_stat (to, &st) && S_ISDIR (st.st_mode))
    {
        errno = EISDIR;
        return file_failed (error, to->name);
    }
    if (renameat (from->dir, from->name, to->dir, to->name) == 0)
        return TRUE;
    if (errno != EXDEV)
        return file_failed (error, from->name);

    /* Another file system is mounted inside the base. */
    if (!file_place_copy (from, to, error))
        return FALSE;
    if (unlinkat (from->dir, from->name, 0) != 0)
        return file_failed (error, from->name);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Helpers: result builder                                             */
/* ------------------------------------------------------------------ */

static GVariant *
make_success_result (gboolean success)
{
    GVariantBuilder b;
    g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
    g_variant_builder_add (&b, "{sv}", "success",
                           g_variant_new_boolean (success));
    return g_variant_builder_end (&b);
}

/* ------------------------------------------------------------------ */
/* Handler: read_file                                                  */
/* ------------------------------------------------------------------ */

static gboolean
handler_read_file (PodFileioModule *self,
                   GVariant        *params,
                   GVariant       **result)
{
    const gchar *path_param;
    g_auto(FilePlace) place = FILE_PLACE_INIT;
    gchar       *contents = NULL;
    gsize        length   = 0;
    GError      *error    = NULL;
    GVariantBuilder b;

    path_param = param_string (params, 0);
    if (path_param == NULL)
    {
        g_info ("FileioModule: read_file requires 'path' parameter");
        if (result) *result = NULL;
        return FALSE;
    }

    if (!find_place (self, path_param, FALSE, &place))
    {
        if (result) *result = NULL;
        return FALSE;
    }

    g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));

    if (file_place_read (&place, self->config.max_file_size, &contents,
                         &length, &error))
    {
        g_variant_builder_add (&b, "{sv}", "content",
                               pod_variant_new_string_lossy (contents));
        g_variant_builder_add (&b, "{sv}", "size",
                               g_variant_new_int64 ((gint64) length));
        g_variant_builder_add (&b, "{sv}", "exists",
                               g_variant_new_boolean (TRUE));
        g_free (contents);
    }
    else if (g_error_matches (error, G_IO_ERROR,
                              G_IO_ERROR_MESSAGE_TOO_LARGE))
    {
        g_info ("FileioModule: %s", error->message);
        g_clear_error (&error);
        g_variant_builder_clear (&b);
        if (result) *result = NULL;
        return FALSE;
    }
    else
    {
        g_variant_builder_add (&b, "{sv}", "content",
                               g_variant_new_string (""));
        g_variant_builder_add (&b, "{sv}", "size",
                               g_variant_new_int64 (0));
        g_variant_builder_add (&b, "{sv}", "exists",
                               g_variant_new_boolean (FALSE));
        g_clear_error (&error);
        if (result) *result = g_variant_builder_end (&b);
        return FALSE;
    }

    if (result) *result = g_variant_builder_end (&b);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: write_file                                                 */
/* ------------------------------------------------------------------ */

static gboolean
handler_write_file (PodFileioModule *self,
                    GVariant        *params,
                    GVariant       **result)
{
    const gchar *path_param;
    const gchar *content;
    const gchar *mode;
    g_auto(FilePlace) place = FILE_PLACE_INIT;
    GError      *error = NULL;
    struct stat  st;
    gboolean     ok;
    GVariantBuilder b;

    path_param = param_string (params, 0);
    content    = param_string (params, 1);
    mode       = param_string (params, 2);

    if (path_param == NULL || content == NULL)
    {
        g_info ("FileioModule: write_file requires 'path' and 'content'");
        if (result) *result = NULL;
        return FALSE;
    }

    if (!find_place (self, path_param, FALSE, &place))
    {
        if (result) *result = NULL;
        return FALSE;
    }

    /* mode "create" — fail if file already exists */
    if (mode != NULL && g_strcmp0 (mode, "create") == 0)
    {
        if (file_place_stat (&place, &st))
        {
            g_info ("FileioModule: write_file mode=create but '%s' exists",
                    path_param);
            if (result)
            {
                g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
                g_variant_builder_add (&b, "{sv}", "success",
                                       g_variant_new_boolean (FALSE));
                g_variant_builder_add (&b, "{sv}", "bytes_written",
                                       g_variant_new_int64 (0));
                *result = g_variant_builder_end (&b);
            }
            return FALSE;
        }
    }

    ok = file_place_write (&place, content, strlen (content), &error);
    if (!ok)
    {
        g_info ("FileioModule: write_file failed: %s", error->message);
        g_clear_error (&error);
    }

    g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
    g_variant_builder_add (&b, "{sv}", "success",
                           g_variant_new_boolean (ok));
    g_variant_builder_add (&b, "{sv}", "bytes_written",
                           g_variant_new_int64 (ok ? (gint64) strlen (content) : 0));

    if (result) *result = g_variant_builder_end (&b);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: append_file                                                */
/* ------------------------------------------------------------------ */

static gboolean
handler_append_file (PodFileioModule *self,
                     GVariant        *params,
                     GVariant       **result)
{
    const gchar *path_param;
    const gchar *content;
    g_auto(FilePlace) place = FILE_PLACE_INIT;
    FILE        *fp;
    gint         fd;
    gsize        written;
    gsize        content_len;
    gboolean     ok;
    GVariantBuilder b;

    path_param = param_string (params, 0);
    content    = param_string (params, 1);

    if (path_param == NULL || content == NULL)
    {
        g_info ("FileioModule: append_file requires 'path' and 'content'");
        if (result) *result = NULL;
        return FALSE;
    }

    if (!find_place (self, path_param, FALSE, &place))
    {
        if (result) *result = NULL;
        return FALSE;
    }

    fd = file_place_open (&place, O_WRONLY | O_APPEND | O_CREAT);
    fp = (fd >= 0) ? fdopen (fd, "a") : NULL;
    if (fp == NULL)
    {
        g_info ("FileioModule: append_file cannot open '%s': %s",
                   path_param, g_strerror (errno));
        if (result)
        {
            g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
            g_variant_builder_add (&b, "{sv}", "success",
                                   g_variant_new_boolean (FALSE));
            g_variant_builder_add (&b, "{sv}", "bytes_written",
                                   g_variant_new_int64 (0));
            *result = g_variant_builder_end (&b);
        }
        return FALSE;
    }

    content_len = strlen (content);
    written     = fwrite (content, 1, content_len, fp);
    ok          = (written == content_len);
    if (fclose (fp) != 0)
        ok = FALSE;

    g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
    g_variant_builder_add (&b, "{sv}", "success",
                           g_variant_new_boolean (ok));
    g_variant_builder_add (&b, "{sv}", "bytes_written",
                           g_variant_new_int64 ((gint64) written));

    if (result) *result = g_variant_builder_end (&b);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: delete_file                                                */
/* ------------------------------------------------------------------ */

static gboolean
handler_delete_file (PodFileioModule *self,
                     GVariant        *params,
                     GVariant       **result)
{
    const gchar *path_param;
    g_auto(FilePlace) place = FILE_PLACE_INIT;
    gboolean     ok;

    path_param = param_string (params, 0);
    if (path_param == NULL)
    {
        g_info ("FileioModule: delete_file requires 'path' parameter");
        if (result) *result = NULL;
        return FALSE;
    }

    if (!find_place (self, path_param, TRUE, &place))
    {
        if (result) *result = NULL;
        return FALSE;
    }

    ok = (unlinkat (place.dir, place.name, 0) == 0);
    if (!ok)
        g_info ("FileioModule: delete_file failed for '%s': %s",
                   path_param, g_strerror (errno));

    if (result) *result = make_success_result (ok);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: copy_file                                                  */
/* ------------------------------------------------------------------ */

static gboolean
handler_copy_file (PodFileioModule *self,
                   GVariant        *params,
                   GVariant       **result)
{
    const gchar *src_param;
    const gchar *dst_param;
    g_auto(FilePlace) src = FILE_PLACE_INIT;
    g_auto(FilePlace) dst = FILE_PLACE_INIT;
    GError      *error = NULL;
    gboolean     ok;

    src_param = param_string (params, 0);
    dst_param = param_string (params, 1);

    if (src_param == NULL || dst_param == NULL)
    {
        g_info ("FileioModule: copy_file requires 'source' and 'destination'");
        if (result) *result = NULL;
        return FALSE;
    }

    if (!find_place (self, src_param, FALSE, &src) ||
        !find_place (self, dst_param, FALSE, &dst))
    {
        if (result) *result = NULL;
        return FALSE;
    }

    if (src.beneath)
    {
        ok = file_place_copy (&src, &dst, &error);
    }
    else
    {
        g_autoptr(GFile) src_file = g_file_new_for_path (src_param);
        g_autoptr(GFile) dst_file = g_file_new_for_path (dst_param);

        ok = g_file_copy (src_file, dst_file, G_FILE_COPY_OVERWRITE,
                          NULL, NULL, NULL, &error);
    }
    if (!ok)
    {
        g_info ("FileioModule: copy_file failed: %s", error->message);
        g_clear_error (&error);
    }

    if (result) *result = make_success_result (ok);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: move_file                                                  */
/* ------------------------------------------------------------------ */

static gboolean
handler_move_file (PodFileioModule *self,
                   GVariant        *params,
                   GVariant       **result)
{
    const gchar *src_param;
    const gchar *dst_param;
    g_auto(FilePlace) src = FILE_PLACE_INIT;
    g_auto(FilePlace) dst = FILE_PLACE_INIT;
    GError      *error = NULL;
    gboolean     ok;

    src_param = param_string (params, 0);
    dst_param = param_string (params, 1);

    if (src_param == NULL || dst_param == NULL)
    {
        g_info ("FileioModule: move_file requires 'source' and 'destination'");
        if (result) *result = NULL;
        return FALSE;
    }

    if (!find_place (self, src_param, TRUE, &src) ||
        !find_place (self, dst_param, TRUE, &dst))
    {
        if (result) *result = NULL;
        return FALSE;
    }

    if (src.beneath)
    {
        ok = file_place_move (&src, &dst, &error);
    }
    else
    {
        g_autoptr(GFile) src_file = g_file_new_for_path (src_param);
        g_autoptr(GFile) dst_file = g_file_new_for_path (dst_param);

        ok = g_file_move (src_file, dst_file, G_FILE_COPY_OVERWRITE,
                          NULL, NULL, NULL, &error);
    }
    if (!ok)
    {
        g_info ("FileioModule: move_file failed: %s", error->message);
        g_clear_error (&error);
    }

    if (result) *result = make_success_result (ok);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: file_exists                                                */
/* ------------------------------------------------------------------ */

static gboolean
handler_file_exists (PodFileioModule *self,
                     GVariant        *params,
                     GVariant       **result)
{
    const gchar *path_param;
    g_auto(FilePlace) place = FILE_PLACE_INIT;
    struct stat  st;
    gboolean     exists;
    gboolean     is_file      = FALSE;
    gboolean     is_directory = FALSE;
    gint64       size         = 0;
    GVariantBuilder b;

    path_param = param_string (params, 0);
    if (path_param == NULL)
    {
        g_info ("FileioModule: file_exists requires 'path' parameter");
        if (result) *result = NULL;
        return FALSE;
    }

    if (!find_place (self, path_param, FALSE, &place))
    {
        if (result) *result = NULL;
        return FALSE;
    }

    exists = file_place_stat (&place, &st);
    if (exists)
    {
        is_file      = S_ISREG (st.st_mode);
        is_directory = S_ISDIR (st.st_mode);
        size         = (gint64) st.st_size;
    }

    g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
    g_variant_builder_add (&b, "{sv}", "exists",
                           g_variant_new_boolean (exists));
    g_variant_builder_add (&b, "{sv}", "is_file",
                           g_variant_new_boolean (is_file));
    g_variant_builder_add (&b, "{sv}", "is_directory",
                           g_variant_new_boolean (is_directory));
    g_variant_builder_add (&b, "{sv}", "size",
                           g_variant_new_int64 (size));

    if (result) *result = g_variant_builder_end (&b);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: list_directory                                             */
/* ------------------------------------------------------------------ */

static gboolean
handler_list_directory (PodFileioModule *self,
                        GVariant        *params,
                        GVariant       **result)
{
    const gchar *path_param;
    const gchar *pattern;
    g_auto(FilePlace) place = FILE_PLACE_INIT;
    DIR         *dir;
    struct dirent *found;
    gint         fd;
    GString     *names;
    gint         count   = 0;
    const gchar *entry;
    GVariantBuilder b;

    path_param = param_string (params, 0);
    pattern    = param_string (params, 1);

    if (path_param == NULL)
    {
        g_info ("FileioModule: list_directory requires 'path' parameter");
        if (result) *result = NULL;
        return FALSE;
    }

    if (!find_place (self, path_param, FALSE, &place))
    {
        if (result) *result = NULL;
        return FALSE;
    }

    fd  = file_place_open (&place, O_RDONLY | O_DIRECTORY);
    dir = (fd >= 0) ? fdopendir (fd) : NULL;
    if (dir == NULL)
    {
        g_info ("FileioModule: list_directory failed: %s",
                g_strerror (errno));
        if (result) *result = NULL;
        return FALSE;
    }

    names = g_string_new ("");

    while ((found = readdir (dir)) != NULL)
    {
        entry = found->d_name;
        if (g_strcmp0 (entry, ".") == 0 || g_strcmp0 (entry, "..") == 0)
            continue;

        /* Apply glob filter if specified */
        if (pattern != NULL && pattern[0] != '\0')
        {
            if (!g_pattern_match_simple (pattern, entry))
                continue;
        }

        if (count > 0)
            g_string_append_c (names, ',');
        g_string_append (names, entry);
        count++;
    }

    closedir (dir);

    g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
    g_variant_builder_add (&b, "{sv}", "count",
                           g_variant_new_int64 ((gint64) count));
    g_variant_builder_add (&b, "{sv}", "names",
                           pod_variant_new_string_lossy (names->str));
    g_string_free (names, TRUE);

    if (result) *result = g_variant_builder_end (&b);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* CSV helpers                                                         */
/* ------------------------------------------------------------------ */

/*
 * csv_parse_line:
 *
 * Parse a single CSV line according to RFC 4180.  Handles quoted fields
 * (including escaped quotes "").  Returns a GPtrArray of gchar* strings.
 * The caller must free the array and its elements.
 */
static GPtrArray *
csv_parse_line (const gchar *line,
                gchar        delimiter)
{
    GPtrArray *fields;
    GString   *field;
    const gchar *p;
    gboolean  in_quotes = FALSE;

    fields = g_ptr_array_new_with_free_func (g_free);
    field  = g_string_new ("");
    p      = line;

    while (*p != '\0')
    {
        if (in_quotes)
        {
            if (*p == '"')
            {
                if (*(p + 1) == '"')
                {
                    /* Escaped quote */
                    g_string_append_c (field, '"');
                    p += 2;
                }
                else
                {
                    /* End of quoted field */
                    in_quotes = FALSE;
                    p++;
                }
            }
            else
            {
                g_string_append_c (field, *p);
                p++;
            }
        }
        else
        {
            if (*p == '"')
            {
                in_quotes = TRUE;
                p++;
            }
            else if (*p == delimiter)
            {
                g_ptr_array_add (fields, g_strdup (field->str));
                g_string_truncate (field, 0);
                p++;
            }
            else if (*p == '\r')
            {
                /* Skip CR */
                p++;
            }
            else
            {
                g_string_append_c (field, *p);
                p++;
            }
        }
    }

    /* Add last field */
    g_ptr_array_add (fields, g_strdup (field->str));
    g_string_free (field, TRUE);

    return fields;
}

/* ------------------------------------------------------------------ */
/* Handler: read_csv                                                   */
/* ------------------------------------------------------------------ */

static gboolean
handler_read_csv (PodFileioModule *self,
                  GVariant        *params,
                  GVariant       **result)
{
    const gchar *path_param;
    const gchar *delim_str;
    const gchar *header_str;
    gchar        delimiter;
    gboolean     has_header;
    g_auto(FilePlace) place = FILE_PLACE_INIT;
    gchar       *contents = NULL;
    gsize        length   = 0;
    GError      *error    = NULL;
    gchar      **lines;
    guint        n_lines;
    guint        i;
    guint        start_row;
    guint        n_cols = 0;
    JsonBuilder *builder;
    JsonGenerator *gen;
    JsonNode    *root_node;
    gchar       *data_json;
    gchar       *headers_str;
    GString     *headers_buf;
    GVariantBuilder b;

    path_param = param_string (params, 0);
    delim_str  = param_string (params, 1);
    header_str = param_string (params, 2);

    if (path_param == NULL)
    {
        g_info ("FileioModule: read_csv requires 'path' parameter");
        if (result) *result = NULL;
        return FALSE;
    }

    delimiter  = (delim_str != NULL && delim_str[0] != '\0')
                 ? delim_str[0] : ',';
    has_header = (header_str == NULL || g_strcmp0 (header_str, "true") == 0);

    if (!find_place (self, path_param, FALSE, &place))
    {
        if (result) *result = NULL;
        return FALSE;
    }

    if (!file_place_read (&place, 0, &contents, &length, &error))
    {
        g_info ("FileioModule: read_csv failed: %s", error->message);
        g_clear_error (&error);
        if (result) *result = NULL;
        return FALSE;
    }

    lines   = g_strsplit (contents, "\n", -1);
    g_free (contents);

    /* Count non-empty lines */
    n_lines = 0;
    for (i = 0; lines[i] != NULL; i++)
    {
        if (lines[i][0] != '\0')
            n_lines++;
    }

    /* Parse headers */
    headers_buf = g_string_new ("");
    start_row   = 0;

    if (has_header && n_lines > 0)
    {
        GPtrArray *hdr_fields;
        guint      j;

        /* Find first non-empty line */
        for (i = 0; lines[i] != NULL && lines[i][0] == '\0'; i++)
            ;

        if (lines[i] != NULL)
        {
            hdr_fields = csv_parse_line (lines[i], delimiter);
            n_cols     = hdr_fields->len;

            for (j = 0; j < hdr_fields->len; j++)
            {
                if (j > 0) g_string_append_c (headers_buf, ',');
                g_string_append (headers_buf,
                                 (const gchar *) g_ptr_array_index (hdr_fields, j));
            }

            g_ptr_array_free (hdr_fields, TRUE);
            start_row = i + 1;
        }
    }

    /* Build JSON array of arrays for data rows */
    builder = json_builder_new ();
    json_builder_begin_array (builder);

    {
        guint row_count = 0;
        for (i = start_row; lines[i] != NULL; i++)
        {
            GPtrArray *fields;
            guint      j;

            if (lines[i][0] == '\0')
                continue;

            fields = csv_parse_line (lines[i], delimiter);

            if (!has_header && row_count == 0)
                n_cols = fields->len;

            json_builder_begin_array (builder);
            for (j = 0; j < fields->len; j++)
            {
                json_builder_add_string_value (
                    builder,
                    (const gchar *) g_ptr_array_index (fields, j));
            }
            json_builder_end_array (builder);

            g_ptr_array_free (fields, TRUE);
            row_count++;
        }
    }

    json_builder_end_array (builder);

    root_node = json_builder_get_root (builder);
    gen       = json_generator_new ();
    json_generator_set_root (gen, root_node);
    data_json = json_generator_to_data (gen, NULL);

    json_node_unref (root_node);
    g_object_unref (gen);
    g_object_unref (builder);

    headers_str = g_string_free (headers_buf, FALSE);

    g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
    g_variant_builder_add (&b, "{sv}", "rows",
                           g_variant_new_int64 (has_header
                               ? (gint64) (n_lines > 0 ? n_lines - 1 : 0)
                               : (gint64) n_lines));
    g_variant_builder_add (&b, "{sv}", "columns",
                           g_variant_new_int64 ((gint64) n_cols));
    g_variant_builder_add (&b, "{sv}", "headers",
                           g_variant_new_string (headers_str));
    g_variant_builder_add (&b, "{sv}", "data",
                           g_variant_new_string (data_json));

    g_free (headers_str);
    g_free (data_json);
    g_strfreev (lines);

    if (result) *result = g_variant_builder_end (&b);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: write_csv                                                  */
/* ------------------------------------------------------------------ */

static gboolean
handler_write_csv (PodFileioModule *self,
                   GVariant        *params,
                   GVariant       **result)
{
    const gchar *path_param;
    const gchar *data_str;
    const gchar *delim_str;
    const gchar *headers_str;
    gchar        delimiter;
    g_auto(FilePlace) place = FILE_PLACE_INIT;
    JsonParser  *parser;
    JsonNode    *root;
    JsonArray   *rows;
    GString     *csv;
    guint        i, j;
    guint        n_rows;
    GError      *error = NULL;
    gboolean     ok;
    GVariantBuilder b;

    path_param  = param_string (params, 0);
    data_str    = param_string (params, 1);
    delim_str   = param_string (params, 2);
    headers_str = param_string (params, 3);

    if (path_param == NULL || data_str == NULL)
    {
        g_info ("FileioModule: write_csv requires 'path' and 'data'");
        if (result) *result = NULL;
        return FALSE;
    }

    delimiter = (delim_str != NULL && delim_str[0] != '\0')
                ? delim_str[0] : ',';

    if (!find_place (self, path_param, FALSE, &place))
    {
        if (result) *result = NULL;
        return FALSE;
    }

    /* Parse JSON array of arrays */
    parser = json_parser_new ();
    if (!json_parser_load_from_data (parser, data_str, -1, &error))
    {
        g_info ("FileioModule: write_csv JSON parse error: %s",
                   error->message);
        g_clear_error (&error);
        g_object_unref (parser);
        if (result) *result = NULL;
        return FALSE;
    }

    root = json_parser_get_root (parser);
    if (root == NULL || JSON_NODE_TYPE (root) != JSON_NODE_ARRAY)
    {
        g_info ("FileioModule: write_csv data must be a JSON array");
        g_object_unref (parser);
        if (result) *result = NULL;
        return FALSE;
    }

    rows   = json_node_get_array (root);
    n_rows = json_array_get_length (rows);
    csv    = g_string_new ("");

    /* Write headers if provided */
    if (headers_str != NULL && headers_str[0] != '\0')
    {
        gchar **hdrs = g_strsplit (headers_str, ",", -1);
        for (i = 0; hdrs[i] != NULL; i++)
        {
            if (i > 0) g_string_append_c (csv, delimiter);
            g_string_append (csv, hdrs[i]);
        }
        g_string_append_c (csv, '\n');
        g_strfreev (hdrs);
    }

    /* Write data rows */
    for (i = 0; i < n_rows; i++)
    {
        JsonNode  *row_node;
        JsonArray *row;
        guint      n_cols_row;

        row_node = json_array_get_element (rows, i);
        if (JSON_NODE_TYPE (row_node) != JSON_NODE_ARRAY)
            continue;

        row       = json_node_get_array (row_node);
        n_cols_row = json_array_get_length (row);

        for (j = 0; j < n_cols_row; j++)
        {
            const gchar *val;
            gboolean     needs_quote;

            if (j > 0) g_string_append_c (csv, delimiter);

            val = json_array_get_string_element (row, j);
            if (val == NULL) val = "";

            /* Quote if contains delimiter, quote, or newline */
            needs_quote = (strchr (val, delimiter) != NULL ||
                           strchr (val, '"') != NULL ||
                           strchr (val, '\n') != NULL);

            if (needs_quote)
            {
                const gchar *p;
                g_string_append_c (csv, '"');
                for (p = val; *p != '\0'; p++)
                {
                    if (*p == '"')
                        g_string_append (csv, "\"\"");
                    else
                        g_string_append_c (csv, *p);
                }
                g_string_append_c (csv, '"');
            }
            else
            {
                g_string_append (csv, val);
            }
        }
        g_string_append_c (csv, '\n');
    }

    ok = file_place_write (&place, csv->str, csv->len, &error);
    if (!ok)
    {
        g_info ("FileioModule: write_csv failed: %s", error->message);
        g_clear_error (&error);
    }

    g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
    g_variant_builder_add (&b, "{sv}", "success",
                           g_variant_new_boolean (ok));
    g_variant_builder_add (&b, "{sv}", "rows_written",
                           g_variant_new_int64 ((gint64) n_rows));

    g_string_free (csv, TRUE);
    g_object_unref (parser);

    if (result) *result = g_variant_builder_end (&b);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: parse_json                                                 */
/* ------------------------------------------------------------------ */

/*
 * json_node_to_type_string:
 *
 * Returns a human-readable type name for a JsonNode.
 */
static const gchar *
json_node_to_type_string (JsonNode *node)
{
    if (node == NULL) return "null";

    switch (JSON_NODE_TYPE (node))
    {
    case JSON_NODE_OBJECT: return "object";
    case JSON_NODE_ARRAY:  return "array";
    case JSON_NODE_VALUE:
        switch (json_node_get_value_type (node))
        {
        case G_TYPE_STRING:  return "string";
        case G_TYPE_INT64:   return "number";
        case G_TYPE_DOUBLE:  return "number";
        case G_TYPE_BOOLEAN: return "boolean";
        default:             return "string";
        }
    case JSON_NODE_NULL:   return "null";
    default:               return "unknown";
    }
}

/*
 * json_node_to_string:
 *
 * Serialises a JsonNode to a string representation.
 * Caller must g_free() the result.
 */
static gchar *
json_node_to_string_value (JsonNode *node)
{
    if (node == NULL)
        return g_strdup ("null");

    switch (JSON_NODE_TYPE (node))
    {
    case JSON_NODE_VALUE:
        switch (json_node_get_value_type (node))
        {
        case G_TYPE_STRING:
            return g_strdup (json_node_get_string (node));
        case G_TYPE_INT64:
            return g_strdup_printf ("%" G_GINT64_FORMAT,
                                    json_node_get_int (node));
        case G_TYPE_DOUBLE:
            return pod_double_to_string (json_node_get_double (node));
        case G_TYPE_BOOLEAN:
            return g_strdup (json_node_get_boolean (node)
                             ? "true" : "false");
        default:
            return g_strdup ("");
        }

    case JSON_NODE_OBJECT:
    case JSON_NODE_ARRAY:
    {
        JsonGenerator *gen = json_generator_new ();
        gchar         *str;
        json_generator_set_root (gen, node);
        str = json_generator_to_data (gen, NULL);
        g_object_unref (gen);
        return str;
    }

    case JSON_NODE_NULL:
        return g_strdup ("null");

    default:
        return g_strdup ("");
    }
}

static gboolean
handler_parse_json (PodFileioModule *self,
                    GVariant        *params,
                    GVariant       **result)
{
    const gchar *input;
    const gchar *json_path;
    JsonParser  *parser;
    GError      *error = NULL;
    JsonNode    *root;
    JsonNode    *target;
    gchar       *value_str;
    const gchar *type_str;
    GVariantBuilder b;

    (void) self;

    input     = param_string (params, 0);
    json_path = param_string (params, 1);

    if (input == NULL)
    {
        g_info ("FileioModule: parse_json requires 'input' parameter");
        if (result) *result = NULL;
        return FALSE;
    }

    parser = json_parser_new ();
    if (!json_parser_load_from_data (parser, input, -1, &error))
    {
        g_info ("FileioModule: parse_json failed: %s", error->message);
        g_clear_error (&error);
        g_object_unref (parser);
        if (result) *result = NULL;
        return FALSE;
    }

    root   = json_parser_get_root (parser);
    target = root;

    /* Navigate dot-notation path (e.g. "data.items") */
    if (json_path != NULL && json_path[0] != '\0' && target != NULL)
    {
        gchar **segments = g_strsplit (json_path, ".", -1);
        guint   i;

        for (i = 0; segments[i] != NULL && target != NULL; i++)
        {
            if (JSON_NODE_TYPE (target) == JSON_NODE_OBJECT)
            {
                JsonObject *obj = json_node_get_object (target);
                if (json_object_has_member (obj, segments[i]))
                    target = json_object_get_member (obj, segments[i]);
                else
                    target = NULL;
            }
            else if (JSON_NODE_TYPE (target) == JSON_NODE_ARRAY)
            {
                gchar     *endp;
                guint64    idx = g_ascii_strtoull (segments[i], &endp, 10);
                JsonArray *arr;

                if (*endp != '\0')
                {
                    target = NULL;
                }
                else
                {
                    arr = json_node_get_array (target);
                    if (idx < json_array_get_length (arr))
                        target = json_array_get_element (arr, (guint) idx);
                    else
                        target = NULL;
                }
            }
            else
            {
                target = NULL;
            }
        }

        g_strfreev (segments);
    }

    if (target == NULL)
    {
        g_object_unref (parser);
        if (result)
        {
            g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
            g_variant_builder_add (&b, "{sv}", "value",
                                   g_variant_new_string (""));
            g_variant_builder_add (&b, "{sv}", "type",
                                   g_variant_new_string ("null"));
            *result = g_variant_builder_end (&b);
        }
        return FALSE;
    }

    value_str = json_node_to_string_value (target);
    type_str  = json_node_to_type_string (target);

    g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
    g_variant_builder_add (&b, "{sv}", "value",
                           g_variant_new_string (value_str));
    g_variant_builder_add (&b, "{sv}", "type",
                           g_variant_new_string (type_str));

    g_free (value_str);
    g_object_unref (parser);

    if (result) *result = g_variant_builder_end (&b);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: to_json                                                    */
/* ------------------------------------------------------------------ */

static gboolean
handler_to_json (PodFileioModule *self,
                 GVariant        *params,
                 GVariant       **result)
{
    const gchar *data;
    gchar      **pairs;
    guint        i;
    JsonBuilder *builder;
    JsonGenerator *gen;
    JsonNode    *root_node;
    gchar       *json_str;
    GVariantBuilder b;

    (void) self;

    data = param_string (params, 0);
    if (data == NULL)
    {
        g_info ("FileioModule: to_json requires 'data' parameter");
        if (result) *result = NULL;
        return FALSE;
    }

    /* Parse key=value pairs separated by newlines or commas */
    {
        /* First normalise: replace newlines with commas */
        gchar *normalised = g_strdup (data);
        gchar *p;
        for (p = normalised; *p != '\0'; p++)
        {
            if (*p == '\n' || *p == '\r')
                *p = ',';
        }
        pairs = g_strsplit (normalised, ",", -1);
        g_free (normalised);
    }

    builder = json_builder_new ();
    json_builder_begin_object (builder);

    for (i = 0; pairs[i] != NULL; i++)
    {
        gchar *trimmed = g_strstrip (g_strdup (pairs[i]));
        gchar *eq;

        if (trimmed[0] == '\0')
        {
            g_free (trimmed);
            continue;
        }

        eq = strchr (trimmed, '=');
        if (eq == NULL)
        {
            g_free (trimmed);
            continue;
        }

        *eq = '\0';
        {
            gchar *key = g_strstrip (trimmed);
            gchar *val = g_strstrip (eq + 1);

            json_builder_set_member_name (builder, key);
            json_builder_add_string_value (builder, val);
        }

        g_free (trimmed);
    }

    json_builder_end_object (builder);
    g_strfreev (pairs);

    root_node = json_builder_get_root (builder);
    gen       = json_generator_new ();
    json_generator_set_root (gen, root_node);
    json_str  = json_generator_to_data (gen, NULL);

    json_node_unref (root_node);
    g_object_unref (gen);
    g_object_unref (builder);

    g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
    g_variant_builder_add (&b, "{sv}", "json",
                           g_variant_new_string (json_str));
    g_free (json_str);

    if (result) *result = g_variant_builder_end (&b);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: parse_xml (simple tag-based extractor)                     */
/* ------------------------------------------------------------------ */

static gboolean
handler_parse_xml (PodFileioModule *self,
                   GVariant        *params,
                   GVariant       **result)
{
    const gchar *input;
    const gchar *tag;
    gchar       *open_tag;
    gchar       *close_tag;
    const gchar *p;
    gchar       *first_value = NULL;
    gint         count       = 0;
    gsize        open_len;
    gsize        close_len;
    GVariantBuilder b;

    (void) self;

    input = param_string (params, 0);
    tag   = param_string (params, 1);

    if (input == NULL || tag == NULL)
    {
        g_info ("FileioModule: parse_xml requires 'input' and 'tag'");
        if (result) *result = NULL;
        return FALSE;
    }

    open_tag  = g_strdup_printf ("<%s>", tag);
    close_tag = g_strdup_printf ("</%s>", tag);
    open_len  = strlen (open_tag);
    close_len = strlen (close_tag);

    p = input;
    while ((p = strstr (p, open_tag)) != NULL)
    {
        const gchar *content_start;
        const gchar *content_end;

        content_start = p + open_len;

        /* Also try open tag with attributes: <tag ...> */
        content_end = strstr (content_start, close_tag);
        if (content_end == NULL)
            break;      /* none closes what comes behind it, either */

        if (first_value == NULL)
            first_value = g_strndup (content_start,
                                     (gsize) (content_end - content_start));

        count++;
        p = content_end + close_len;
    }

    /* Also look for tags with attributes: <tag attr="..."> */
    {
        gchar *open_attr = g_strdup_printf ("<%s ", tag);
        gsize  open_attr_len = strlen (open_attr);

        p = input;
        while ((p = strstr (p, open_attr)) != NULL)
        {
            const gchar *gt;
            const gchar *content_start;
            const gchar *content_end;

            gt = strchr (p + open_attr_len, '>');
            if (gt == NULL)
                break;

            content_start = gt + 1;
            content_end   = strstr (content_start, close_tag);
            if (content_end == NULL)
                break;

            if (first_value == NULL)
                first_value = g_strndup (content_start,
                                         (gsize) (content_end - content_start));

            count++;
            p = content_end + close_len;
        }

        g_free (open_attr);
    }

    g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
    g_variant_builder_add (&b, "{sv}", "value",
                           g_variant_new_string (first_value ? first_value : ""));
    g_variant_builder_add (&b, "{sv}", "count",
                           g_variant_new_int64 ((gint64) count));

    g_free (first_value);
    g_free (open_tag);
    g_free (close_tag);

    if (result) *result = g_variant_builder_end (&b);
    return (count > 0);
}

/* ------------------------------------------------------------------ */
/* Handler: base64_encode                                              */
/* ------------------------------------------------------------------ */

static gboolean
handler_base64_encode (PodFileioModule *self,
                       GVariant        *params,
                       GVariant       **result)
{
    const gchar *input;
    const gchar *file_path_param;
    gchar       *encoded;
    GVariantBuilder b;

    input          = param_string (params, 0);
    file_path_param = param_string (params, 1);

    if (input == NULL && file_path_param == NULL)
    {
        g_info ("FileioModule: base64_encode requires 'input' or 'file_path'");
        if (result) *result = NULL;
        return FALSE;
    }

    if (file_path_param != NULL && file_path_param[0] != '\0')
    {
        g_auto(FilePlace) place = FILE_PLACE_INIT;
        gchar  *contents = NULL;
        gsize   length   = 0;
        GError *error    = NULL;

        if (!find_place (self, file_path_param, FALSE, &place))
        {
            if (result) *result = NULL;
            return FALSE;
        }

        if (!file_place_read (&place, 0, &contents, &length, &error))
        {
            g_info ("FileioModule: base64_encode file read failed: %s",
                       error->message);
            g_clear_error (&error);
            if (result) *result = NULL;
            return FALSE;
        }

        encoded = g_base64_encode ((const guchar *) contents, length);
        g_free (contents);
    }
    else
    {
        encoded = g_base64_encode ((const guchar *) input, strlen (input));
    }

    g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
    g_variant_builder_add (&b, "{sv}", "encoded",
                           g_variant_new_string (encoded));
    g_free (encoded);

    if (result) *result = g_variant_builder_end (&b);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: base64_decode                                              */
/* ------------------------------------------------------------------ */

static gboolean
handler_base64_decode (PodFileioModule *self,
                       GVariant        *params,
                       GVariant       **result)
{
    const gchar *input;
    const gchar *output_path_param;
    guchar      *decoded;
    gsize        decoded_len;
    GVariantBuilder b;

    input             = param_string (params, 0);
    output_path_param = param_string (params, 1);

    if (input == NULL)
    {
        g_info ("FileioModule: base64_decode requires 'input' parameter");
        if (result) *result = NULL;
        return FALSE;
    }

    decoded = g_base64_decode (input, &decoded_len);
    if (decoded == NULL)
    {
        g_info ("FileioModule: base64_decode failed");
        if (result) *result = NULL;
        return FALSE;
    }

    /* Write to file if output_path specified */
    if (output_path_param != NULL && output_path_param[0] != '\0')
    {
        g_auto(FilePlace) place = FILE_PLACE_INIT;
        GError   *error = NULL;
        gboolean  ok;

        if (!find_place (self, output_path_param, FALSE, &place))
        {
            g_free (decoded);
            if (result) *result = NULL;
            return FALSE;
        }

        ok = file_place_write (&place, (const gchar *) decoded,
                               decoded_len, &error);
        if (!ok)
        {
            g_info ("FileioModule: base64_decode write failed: %s",
                       error->message);
            g_clear_error (&error);
        }

        g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
        g_variant_builder_add (&b, "{sv}", "decoded",
                               g_variant_new_string ("(written to file)"));
        g_variant_builder_add (&b, "{sv}", "bytes",
                               g_variant_new_int64 ((gint64) decoded_len));
        g_free (decoded);

        if (result) *result = g_variant_builder_end (&b);
        return ok;
    }

    /* Return as string */
    {
        gchar *decoded_str = g_strndup ((const gchar *) decoded, decoded_len);

        g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
        g_variant_builder_add (&b, "{sv}", "decoded",
                               g_variant_new_string (decoded_str));
        g_variant_builder_add (&b, "{sv}", "bytes",
                               g_variant_new_int64 ((gint64) decoded_len));

        g_free (decoded_str);
        g_free (decoded);
    }

    if (result) *result = g_variant_builder_end (&b);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: checksum                                                   */
/* ------------------------------------------------------------------ */

static gboolean
handler_checksum (PodFileioModule *self,
                  GVariant        *params,
                  GVariant       **result)
{
    const gchar  *path_param;
    const gchar  *algo_str;
    g_auto(FilePlace) place = FILE_PLACE_INIT;
    gchar        *contents = NULL;
    gsize         length   = 0;
    GError       *error    = NULL;
    GChecksumType ctype;
    GChecksum    *checksum;
    const gchar  *checksum_str;
    const gchar  *algo_name;
    GVariantBuilder b;

    path_param = param_string (params, 0);
    algo_str   = param_string (params, 1);

    if (path_param == NULL)
    {
        g_info ("FileioModule: checksum requires 'path' parameter");
        if (result) *result = NULL;
        return FALSE;
    }

    if (!find_place (self, path_param, FALSE, &place))
    {
        if (result) *result = NULL;
        return FALSE;
    }

    /* Determine algorithm */
    if (algo_str != NULL && g_ascii_strcasecmp (algo_str, "md5") == 0)
    {
        ctype     = G_CHECKSUM_MD5;
        algo_name = "md5";
    }
    else if (algo_str != NULL && g_ascii_strcasecmp (algo_str, "sha512") == 0)
    {
        ctype     = G_CHECKSUM_SHA512;
        algo_name = "sha512";
    }
    else
    {
        ctype     = G_CHECKSUM_SHA256;
        algo_name = "sha256";
    }

    if (!file_place_read (&place, 0, &contents, &length, &error))
    {
        g_info ("FileioModule: checksum file read failed: %s",
                   error->message);
        g_clear_error (&error);
        if (result) *result = NULL;
        return FALSE;
    }

    checksum = g_checksum_new (ctype);
    g_checksum_update (checksum, (const guchar *) contents, (gssize) length);
    checksum_str = g_checksum_get_string (checksum);

    g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
    g_variant_builder_add (&b, "{sv}", "checksum",
                           g_variant_new_string (checksum_str));
    g_variant_builder_add (&b, "{sv}", "algorithm",
                           g_variant_new_string (algo_name));

    g_checksum_free (checksum);
    g_free (contents);

    if (result) *result = g_variant_builder_end (&b);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                           */
/* ------------------------------------------------------------------ */

/*
 * pairs_check:
 * @data: what to_json is given
 * @error: return location for a #GError
 *
 * pod_json_check() for the names that to_json makes an object of.
 *
 * Returns: whether that is done in good time
 */
static gboolean
pairs_check (const gchar  *data,
             GError      **error)
{
    g_autoptr(PodKeyCost) cost = pod_key_cost_new (strlen (data));

    pod_key_cost_open (cost, TRUE);
    while (*data != '\0')
    {
        gsize length = strcspn (data, ",\n\r");
        gsize name = strcspn (data, "=,\n\r");

        if (name < length)
        {
            const gchar *from = data;
            const gchar *to = data + name;
            PodKey       key;

            while (from < to && g_ascii_isspace (*from))
                from++;
            while (to > from && g_ascii_isspace (to[-1]))
                to--;
            pod_key_begin (&key);
            while (from < to)
                pod_key_feed (cost, &key, *from++);
            pod_key_cost_add (cost, &key);
        }
        data += length + (data[length] != '\0' ? 1 : 0);
    }
    return pod_key_cost_check (cost, error);
}

/*
 * names_check:
 * @event_name: the handler that is called
 * @event_data: (nullable): what it is given besides @params
 *
 * Whether the handler gets through the names in its text in good time, if it
 * is one that puts them into an object. They may be somebody else's.
 *
 * Returns: %FALSE if the handler is to fail, after saying so
 */
static gboolean
names_check (const gchar *event_name,
             GVariant    *event_data,
             GVariant    *params)
{
    g_autoptr(GError)  error = NULL;
    const gchar       *text = NULL;

    if (g_strcmp0 (event_name, "to_json") == 0)
    {
        text = param_string (params, 0);
        if (text == NULL || pairs_check (text, &error))
            return TRUE;
    }
    else
    {
        if (g_strcmp0 (event_name, "parse_json") == 0)
            text = param_string (params, 0);
        else if (g_strcmp0 (event_name, "write_csv") == 0)
            text = param_string (params, 1);
        if (text == NULL || pod_json_check (text, &error))
            return TRUE;
    }

    g_warning ("FileioModule: %s is undecided: %s", event_name,
               error->message);
    pod_dispatch_undecided (event_data);
    return FALSE;
}

static gboolean
pod_fileio_module_handle_event (PodEventHandler  *handler,
                                const gchar      *event_name,
                                GVariant         *event_data,
                                GVariant         *params,
                                GVariant        **result)
{
    PodFileioModule *self = POD_FILEIO_MODULE (handler);

    g_return_val_if_fail (event_name != NULL, FALSE);

    if (!names_check (event_name, event_data, params))
    {
        if (result) *result = NULL;
        return FALSE;
    }

    if (g_strcmp0 (event_name, "read_file") == 0)
        return handler_read_file (self, params, result);

    if (g_strcmp0 (event_name, "write_file") == 0)
        return handler_write_file (self, params, result);

    if (g_strcmp0 (event_name, "append_file") == 0)
        return handler_append_file (self, params, result);

    if (g_strcmp0 (event_name, "delete_file") == 0)
        return handler_delete_file (self, params, result);

    if (g_strcmp0 (event_name, "copy_file") == 0)
        return handler_copy_file (self, params, result);

    if (g_strcmp0 (event_name, "move_file") == 0)
        return handler_move_file (self, params, result);

    if (g_strcmp0 (event_name, "file_exists") == 0)
        return handler_file_exists (self, params, result);

    if (g_strcmp0 (event_name, "list_directory") == 0)
        return handler_list_directory (self, params, result);

    if (g_strcmp0 (event_name, "read_csv") == 0)
        return handler_read_csv (self, params, result);

    if (g_strcmp0 (event_name, "write_csv") == 0)
        return handler_write_csv (self, params, result);

    if (g_strcmp0 (event_name, "parse_json") == 0)
        return handler_parse_json (self, params, result);

    if (g_strcmp0 (event_name, "to_json") == 0)
        return handler_to_json (self, params, result);

    if (g_strcmp0 (event_name, "parse_xml") == 0)
        return handler_parse_xml (self, params, result);

    if (g_strcmp0 (event_name, "base64_encode") == 0)
        return handler_base64_encode (self, params, result);

    if (g_strcmp0 (event_name, "base64_decode") == 0)
        return handler_base64_decode (self, params, result);

    if (g_strcmp0 (event_name, "checksum") == 0)
        return handler_checksum (self, params, result);

    g_info ("FileioModule: unsupported handler '%s'", event_name);
    if (result) *result = NULL;
    return FALSE;
}

static const gchar *const *
pod_fileio_module_get_supported_handlers (PodEventHandler *handler)
{
    (void) handler;
    return fileio_handler_names;
}

/* ------------------------------------------------------------------ */
/* Handler parameter introspection                                     */
/* ------------------------------------------------------------------ */

static const PodHandlerParamInfo *
pod_fileio_module_get_handler_params (PodEventHandler *handler,
                                      const gchar     *handler_name,
                                      guint           *n_params)
{
    /* --- File Operations --- */
    static const PodHandlerParamInfo read_file_params[] = {
        { "path", "string", "File path to read", TRUE }
    };
    static const PodHandlerParamInfo write_file_params[] = {
        { "path",    "string", "File path to write",                       TRUE  },
        { "content", "string", "Content to write",                         TRUE  },
        { "mode",    "string", "Write mode: overwrite (default) or create", FALSE }
    };
    static const PodHandlerParamInfo append_file_params[] = {
        { "path",    "string", "File path to append to", TRUE },
        { "content", "string", "Content to append",      TRUE }
    };
    static const PodHandlerParamInfo delete_file_params[] = {
        { "path", "string", "File path to delete", TRUE }
    };
    static const PodHandlerParamInfo copy_file_params[] = {
        { "source",      "string", "Source file path",      TRUE },
        { "destination", "string", "Destination file path", TRUE }
    };
    static const PodHandlerParamInfo move_file_params[] = {
        { "source",      "string", "Source file path",      TRUE },
        { "destination", "string", "Destination file path", TRUE }
    };
    static const PodHandlerParamInfo file_exists_params[] = {
        { "path", "string", "File path to check", TRUE }
    };
    static const PodHandlerParamInfo list_directory_params[] = {
        { "path",    "string", "Directory path to list",       TRUE  },
        { "pattern", "string", "Glob pattern to filter names", FALSE }
    };

    /* --- Data Format Operations --- */
    static const PodHandlerParamInfo read_csv_params[] = {
        { "path",       "string", "CSV file path to read",           TRUE  },
        { "delimiter",  "string", "Field delimiter (default ',')",   FALSE },
        { "has_header", "string", "First row is header (default true)", FALSE }
    };
    static const PodHandlerParamInfo write_csv_params[] = {
        { "path",      "string", "CSV file path to write",                   TRUE  },
        { "data",      "string", "JSON array of arrays with row data",       TRUE  },
        { "delimiter", "string", "Field delimiter (default ',')",            FALSE },
        { "headers",   "string", "Comma-separated header names",            FALSE }
    };
    static const PodHandlerParamInfo parse_json_params[] = {
        { "input", "string", "JSON string to parse",                       TRUE  },
        { "path",  "string", "Dot-notation path to extract (e.g. data.items)", FALSE }
    };
    static const PodHandlerParamInfo to_json_params[] = {
        { "data", "string", "Key=value pairs separated by commas or newlines", TRUE }
    };
    static const PodHandlerParamInfo parse_xml_params[] = {
        { "input", "string", "XML string to parse",     TRUE },
        { "tag",   "string", "Tag name to extract from", TRUE }
    };

    /* --- Encoding Operations --- */
    static const PodHandlerParamInfo base64_encode_params[] = {
        { "input",     "string", "String to encode",                 FALSE },
        { "file_path", "string", "File path to encode contents of", FALSE }
    };
    static const PodHandlerParamInfo base64_decode_params[] = {
        { "input",       "string", "Base64 string to decode",           TRUE  },
        { "output_path", "string", "File path to write decoded data to", FALSE }
    };
    static const PodHandlerParamInfo checksum_params[] = {
        { "path",      "string", "File path to compute checksum of",            TRUE  },
        { "algorithm", "string", "Hash algorithm: md5, sha256 (default), sha512", FALSE }
    };

    (void) handler;

    /* File operations */
    if (g_strcmp0 (handler_name, "read_file") == 0)
    {
        *n_params = G_N_ELEMENTS (read_file_params);
        return read_file_params;
    }
    if (g_strcmp0 (handler_name, "write_file") == 0)
    {
        *n_params = G_N_ELEMENTS (write_file_params);
        return write_file_params;
    }
    if (g_strcmp0 (handler_name, "append_file") == 0)
    {
        *n_params = G_N_ELEMENTS (append_file_params);
        return append_file_params;
    }
    if (g_strcmp0 (handler_name, "delete_file") == 0)
    {
        *n_params = G_N_ELEMENTS (delete_file_params);
        return delete_file_params;
    }
    if (g_strcmp0 (handler_name, "copy_file") == 0)
    {
        *n_params = G_N_ELEMENTS (copy_file_params);
        return copy_file_params;
    }
    if (g_strcmp0 (handler_name, "move_file") == 0)
    {
        *n_params = G_N_ELEMENTS (move_file_params);
        return move_file_params;
    }
    if (g_strcmp0 (handler_name, "file_exists") == 0)
    {
        *n_params = G_N_ELEMENTS (file_exists_params);
        return file_exists_params;
    }
    if (g_strcmp0 (handler_name, "list_directory") == 0)
    {
        *n_params = G_N_ELEMENTS (list_directory_params);
        return list_directory_params;
    }

    /* Data format operations */
    if (g_strcmp0 (handler_name, "read_csv") == 0)
    {
        *n_params = G_N_ELEMENTS (read_csv_params);
        return read_csv_params;
    }
    if (g_strcmp0 (handler_name, "write_csv") == 0)
    {
        *n_params = G_N_ELEMENTS (write_csv_params);
        return write_csv_params;
    }
    if (g_strcmp0 (handler_name, "parse_json") == 0)
    {
        *n_params = G_N_ELEMENTS (parse_json_params);
        return parse_json_params;
    }
    if (g_strcmp0 (handler_name, "to_json") == 0)
    {
        *n_params = G_N_ELEMENTS (to_json_params);
        return to_json_params;
    }
    if (g_strcmp0 (handler_name, "parse_xml") == 0)
    {
        *n_params = G_N_ELEMENTS (parse_xml_params);
        return parse_xml_params;
    }

    /* Encoding operations */
    if (g_strcmp0 (handler_name, "base64_encode") == 0)
    {
        *n_params = G_N_ELEMENTS (base64_encode_params);
        return base64_encode_params;
    }
    if (g_strcmp0 (handler_name, "base64_decode") == 0)
    {
        *n_params = G_N_ELEMENTS (base64_decode_params);
        return base64_decode_params;
    }
    if (g_strcmp0 (handler_name, "checksum") == 0)
    {
        *n_params = G_N_ELEMENTS (checksum_params);
        return checksum_params;
    }

    *n_params = 0;
    return NULL;
}

static void
pod_fileio_module_event_handler_init (PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_fileio_module_handle_event;
    iface->get_supported_handlers = pod_fileio_module_get_supported_handlers;
    iface->get_handler_params     = pod_fileio_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual methods                                           */
/* ------------------------------------------------------------------ */

static const gchar *
pod_fileio_module_get_name (PodModule *module)
{
    (void) module;
    return "fileio";
}

static const gchar *
pod_fileio_module_get_description (PodModule *module)
{
    (void) module;
    return "File I/O handlers for reading, writing, copying, and transforming "
           "files with CSV, JSON, XML, and base64 support";
}

static const gchar *
pod_fileio_module_get_config_example (PodModule *module)
{
    (void) module;
    return
        "  fileio:\n"
        "    enabled: true\n"
        "    base_path: \"\"              # Optional: restrict all paths to this dir\n"
        "    max_file_size: 52428800     # Max readable file size in bytes (50MB)\n";
}

static const gchar *
pod_fileio_module_get_help (PodModule *module)
{
    (void) module;
    return
        "CONFIG\n"
        "  fileio:\n"
        "    enabled: true              # Enable module (default false)\n"
        "    base_path: \"/data\"         # Restrict all paths to this directory\n"
        "    max_file_size: 52428800    # Max readable file size in bytes (50MB)\n"
        "\n"
        "HANDLERS — File Operations\n"
        "  read_file(path)\n"
        "    Read entire file contents as a string.\n"
        "    Returns: content (string), size (int64), exists (boolean)\n"
        "\n"
        "  write_file(path, content [, mode])\n"
        "    Write string to file. Mode: \"overwrite\" (default) or \"create\".\n"
        "    In create mode, fails if file already exists.\n"
        "    Returns: success (boolean), bytes_written (int64)\n"
        "\n"
        "  append_file(path, content)\n"
        "    Append string to end of file.\n"
        "    Returns: success (boolean), bytes_written (int64)\n"
        "\n"
        "  delete_file(path)\n"
        "    Delete a file.\n"
        "    Returns: success (boolean)\n"
        "\n"
        "  copy_file(source, destination)\n"
        "    Copy a file, overwriting destination if it exists.\n"
        "    Returns: success (boolean)\n"
        "\n"
        "  move_file(source, destination)\n"
        "    Move or rename a file.\n"
        "    Returns: success (boolean)\n"
        "\n"
        "  file_exists(path)\n"
        "    Check if a file or directory exists.\n"
        "    Returns: exists (boolean), is_file (boolean),\n"
        "             is_directory (boolean), size (int64)\n"
        "\n"
        "  list_directory(path [, pattern])\n"
        "    List directory contents, optionally filtered by glob pattern.\n"
        "    Returns: count (int64), names (comma-separated string)\n"
        "\n"
        "HANDLERS — Data Format Operations\n"
        "  read_csv(path [, delimiter [, has_header]])\n"
        "    Parse a CSV file into structured data.\n"
        "    Returns: rows (int64), columns (int64), headers (string),\n"
        "             data (JSON array of arrays)\n"
        "\n"
        "  write_csv(path, data [, delimiter [, headers]])\n"
        "    Write data as CSV. Data is a JSON array of arrays.\n"
        "    Returns: success (boolean), rows_written (int64)\n"
        "\n"
        "  parse_json(input [, path])\n"
        "    Parse a JSON string and optionally extract a value by\n"
        "    dot-notation path (e.g. \"data.items.0.name\").\n"
        "    Returns: value (string), type (string: string/number/boolean/\n"
        "             array/object/null)\n"
        "\n"
        "  to_json(data)\n"
        "    Convert key=value pairs to a JSON object.\n"
        "    Pairs separated by commas or newlines.\n"
        "    Returns: json (string)\n"
        "\n"
        "  parse_xml(input, tag)\n"
        "    Extract text content from XML elements matching tag name.\n"
        "    Returns: value (first match text), count (int64 total matches)\n"
        "\n"
        "HANDLERS — Encoding Operations\n"
        "  base64_encode([input] [, file_path])\n"
        "    Base64 encode a string or file contents.\n"
        "    Returns: encoded (string)\n"
        "\n"
        "  base64_decode(input [, output_path])\n"
        "    Base64 decode to string, or write to file if output_path given.\n"
        "    Returns: decoded (string), bytes (int64)\n"
        "\n"
        "  checksum(path [, algorithm])\n"
        "    Compute file checksum. Algorithm: md5, sha256 (default), sha512.\n"
        "    Returns: checksum (string), algorithm (string)\n"
        "\n"
        "EXAMPLES\n"
        "  # Read a config file and extract a JSON value\n"
        "  pod watcher = inotify->watch(\"/etc/myapp/config.json\");\n"
        "  watcher->on_change =>\n"
        "      fileio->read_file(\"/etc/myapp/config.json\") as cfg |\n"
        "      fileio->parse_json(\"{cfg->content}\", \"database.host\") as db |\n"
        "      print->string_line(\"DB host changed to: {db->value}\");\n"
        "\n"
        "  # Process CSV data and notify on new rows\n"
        "  pod tick = timer_event->new(60000);\n"
        "  tick->on_tick =>\n"
        "      fileio->read_csv(\"/data/sales.csv\") as csv |\n"
        "      print->string_line(\"Rows: {csv->rows}, Cols: {csv->columns}\");\n"
        "\n"
        "  # Backup a file with checksum verification\n"
        "  pod backup = cron->on_tick(\"0 3 * * *\");\n"
        "  backup => fileio->copy_file(\"/data/db.sqlite\", \"/backup/db.sqlite\") |\n"
        "            fileio->checksum(\"/backup/db.sqlite\") as sum |\n"
        "            print->string_line(\"Backup checksum: {sum->checksum}\");\n"
        "\n"
        "  # Convert key-value data to JSON and write to file\n"
        "  pod tick = timer_event->new(5000);\n"
        "  tick->on_tick =>\n"
        "      fileio->to_json(\"host=localhost,port=5432,db=myapp\") as j |\n"
        "      fileio->write_file(\"/tmp/config.json\", \"{j->json}\");\n"
        "\n"
        "NOTES\n"
        "  - If base_path is set, all paths are resolved relative to it and\n"
        "    operations outside that directory are blocked. A link inside it\n"
        "    is followed only to somewhere inside it.\n"
        "  - delete_file and move_file act on a link itself, never on what it\n"
        "    leads to.\n"
        "  - max_file_size prevents accidentally reading huge files into memory.\n"
        "  - CSV parsing follows RFC 4180: quoted fields, escaped double-quotes,\n"
        "    and CRLF line endings are handled correctly.\n"
        "  - parse_json supports dot-notation for nested access including\n"
        "    numeric indices for arrays (e.g. \"items.0.name\").\n"
        "  - parse_json, write_csv and to_json fail on a text in which thousands\n"
        "    of names of one object repeat or collide. That does not count\n"
        "    against the pod.\n"
        "  - The XML parser is intentionally simple (tag-based extraction only).\n"
        "    For complex XML processing, pipe through shell->exec with xmlstarlet.\n"
        "  - File operations use GLib/GIO for portability across Linux/macOS.\n";
}

static gboolean
pod_fileio_module_activate (PodModule *module)
{
    (void) module;
    return TRUE;
}

static void
pod_fileio_module_deactivate (PodModule *module)
{
    (void) module;
}

static PodModule *
pod_fileio_module_create_instance (PodModule   *self,
                                   const gchar *constructor_name,
                                   GPtrArray   *constructor_args)
{
    (void) constructor_name;
    (void) constructor_args;
    return pod_module_new_instance (self);
}

/* ------------------------------------------------------------------ */
/* GObject lifecycle                                                   */
/* ------------------------------------------------------------------ */

static void
pod_fileio_module_finalize (GObject *object)
{
    PodFileioModule *self = POD_FILEIO_MODULE (object);

    g_free (self->config.base_path);

    G_OBJECT_CLASS (pod_fileio_module_parent_class)->finalize (object);
}

/*
 * The two settings the help lists. Neither had a property, so a base_path
 * in the configuration restricted nothing.
 */
enum
{
    PROP_0,
    PROP_BASE_PATH,
    PROP_MAX_FILE_SIZE
};

static void
pod_fileio_module_get_property (GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
    PodFileioModule *self = POD_FILEIO_MODULE (object);

    switch (prop_id)
    {
    case PROP_BASE_PATH:
        g_value_set_string (value, self->config.base_path);
        break;
    case PROP_MAX_FILE_SIZE:
        g_value_set_uint64 (value, self->config.max_file_size);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
        break;
    }
}

static void
pod_fileio_module_set_property (GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
    PodFileioModule *self = POD_FILEIO_MODULE (object);

    switch (prop_id)
    {
    case PROP_BASE_PATH:
        g_free (self->config.base_path);
        self->config.base_path = g_value_dup_string (value);
        break;
    case PROP_MAX_FILE_SIZE:
        self->config.max_file_size = g_value_get_uint64 (value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
        break;
    }
}

static void
pod_fileio_module_class_init (PodFileioModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS (klass);
    PodModuleClass *module_class = POD_MODULE_CLASS (klass);

    object_class->finalize     = pod_fileio_module_finalize;
    object_class->get_property = pod_fileio_module_get_property;
    object_class->set_property = pod_fileio_module_set_property;

    g_object_class_install_property (object_class, PROP_BASE_PATH,
        g_param_spec_string ("base-path", "Base path",
                             "Directory every path has to stay in "
                             "(empty = anywhere)",
                             NULL,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
    g_object_class_install_property (object_class, PROP_MAX_FILE_SIZE,
        g_param_spec_uint64 ("max-file-size", "Maximum file size",
                             "Largest file read, in bytes",
                             1, G_MAXUINT64, DEFAULT_MAX_FILE_SIZE,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

    module_class->get_name           = pod_fileio_module_get_name;
    module_class->get_description    = pod_fileio_module_get_description;
    module_class->get_config_example = pod_fileio_module_get_config_example;
    module_class->get_help           = pod_fileio_module_get_help;
    module_class->activate           = pod_fileio_module_activate;
    module_class->deactivate         = pod_fileio_module_deactivate;
    module_class->create_instance    = pod_fileio_module_create_instance;
}

static void
pod_fileio_module_init (PodFileioModule *self)
{
    self->config.enabled       = FALSE;
    self->config.base_path     = NULL;
    self->config.max_file_size = DEFAULT_MAX_FILE_SIZE;
}

/* ------------------------------------------------------------------ */
/* Public constructor + module entry point                             */
/* ------------------------------------------------------------------ */

PodFileioModule *
pod_fileio_module_new (void)
{
    return g_object_new (POD_TYPE_FILEIO_MODULE, NULL);
}

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register (void)
{
    return POD_TYPE_FILEIO_MODULE;
}
