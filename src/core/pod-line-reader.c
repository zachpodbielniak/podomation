/*
 * pod-line-reader.c - Lines of a stream, of which none is too long
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <string.h>

#include "pod-line-reader-private.h"

#define CHUNK (64 * 1024)

struct _PodLineReader
{
    gint          refs;
    GInputStream *stream;
    gsize         max;

    gchar         chunk[CHUNK];  /* read, and not yet looked at from... */
    gsize         at;            /* ...here... */
    gsize         end;           /* ...to here */

    GString      *line;          /* what there is of the next line */
    gboolean      cut;           /* whether some of it was left out */
};

static void line_reader_fill(GTask *task);

PodLineReader *
pod_line_reader_new(GInputStream *stream,
                    gsize         max)
{
    PodLineReader *reader = g_new0(PodLineReader, 1);

    reader->refs   = 1;
    reader->stream = g_object_ref(stream);
    reader->max    = max;
    reader->line   = g_string_new(NULL);
    return reader;
}

void
pod_line_reader_unref(PodLineReader *reader)
{
    if (!g_atomic_int_dec_and_test(&reader->refs))
        return;
    g_object_unref(reader->stream);
    g_string_free(reader->line, TRUE);
    g_free(reader);
}

/*
 * line_reader_take:
 *
 * Moves what the chunk has of the line into it, up to what is kept.
 *
 * Returns: whether the end of the line was there
 */
static gboolean
line_reader_take(PodLineReader *reader)
{
    const gchar *from = reader->chunk + reader->at;
    gsize        left = reader->end - reader->at;
    const gchar *newline = memchr(from, '\n', left);
    gsize        length = newline != NULL ? (gsize)(newline - from) : left;
    gsize        room = reader->max - reader->line->len;

    g_string_append_len(reader->line, from, (gssize)MIN(length, room));
    if (length > room)
        reader->cut = TRUE;
    reader->at += length + (newline != NULL ? 1 : 0);
    return newline != NULL;
}

/* Ends @task (transfer full) with the line, and begins a new one. */
static void
line_reader_done(GTask *task)
{
    PodLineReader *reader = g_task_get_task_data(task);
    gchar         *line = g_string_free(reader->line, FALSE);

    reader->line = g_string_new(NULL);
    g_task_return_pointer(task, line, g_free);
    g_object_unref(task);
}

static void
line_reader_filled(GObject      *source,
                   GAsyncResult *result,
                   gpointer      user_data)
{
    GTask         *task = user_data;
    PodLineReader *reader = g_task_get_task_data(task);
    GError        *error = NULL;
    gssize         got;

    got = g_input_stream_read_finish(G_INPUT_STREAM(source), result, &error);
    if (got < 0)
    {
        g_task_return_error(task, error);
        g_object_unref(task);
        return;
    }
    reader->at  = 0;
    reader->end = (gsize)got;

    if (got == 0)
    {
        /* The last line may have no end. */
        if (reader->line->len > 0)
        {
            line_reader_done(task);
            return;
        }
        g_task_return_pointer(task, NULL, NULL);
        g_object_unref(task);
        return;
    }
    line_reader_fill(task);
}

/* Goes on with @task (transfer full): hands out a line that is there, or
 * reads more of it. */
static void
line_reader_fill(GTask *task)
{
    PodLineReader *reader = g_task_get_task_data(task);

    if (line_reader_take(reader))
        line_reader_done(task);
    else
        g_input_stream_read_async(reader->stream, reader->chunk, CHUNK,
                                  g_task_get_priority(task),
                                  g_task_get_cancellable(task),
                                  line_reader_filled, task);
}

void
pod_line_reader_read_async(PodLineReader       *reader,
                           gpointer             source,
                           GCancellable        *cancellable,
                           GAsyncReadyCallback  callback,
                           gpointer             user_data)
{
    GTask *task = g_task_new(source, cancellable, callback, user_data);

    g_atomic_int_inc(&reader->refs);
    g_task_set_task_data(task, reader, (GDestroyNotify)pod_line_reader_unref);
    line_reader_fill(task);
}

gchar *
pod_line_reader_read_finish(GAsyncResult  *result,
                            gboolean      *cut,
                            GError       **error)
{
    PodLineReader *reader = g_task_get_task_data(G_TASK(result));

    *cut        = reader->cut;
    reader->cut = FALSE;
    return g_task_propagate_pointer(G_TASK(result), error);
}
