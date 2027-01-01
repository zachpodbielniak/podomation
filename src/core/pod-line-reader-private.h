/*
 * pod-line-reader-private.h - Lines of a stream, of which none is too long
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation. It is neither installed nor
 * introspected.
 *
 * g_data_input_stream_read_line_async() keeps a line in memory until it has
 * the end of it, and somebody who can write into a log can make one of many
 * megabytes. This keeps the beginning and reads past the rest.
 */

#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

typedef struct _PodLineReader PodLineReader;

/*
 * pod_line_reader_new:
 * @max: how many bytes of a line to keep
 *
 * Returns: (transfer full): a reader of @stream
 */
PodLineReader *pod_line_reader_new(GInputStream *stream,
                                   gsize         max);

/* A read that is under way goes on, and keeps what it needs. */
void           pod_line_reader_unref(PodLineReader *reader);

/*
 * pod_line_reader_read_async:
 * @source: (nullable): what @callback is called for; kept alive until then
 *
 * Reads the next line, one at a time. @callback is never called from here.
 */
void           pod_line_reader_read_async(PodLineReader       *reader,
                                          gpointer             source,
                                          GCancellable        *cancellable,
                                          GAsyncReadyCallback  callback,
                                          gpointer             user_data);

/*
 * pod_line_reader_read_finish:
 * @cut: (out): whether the line was longer than what is kept of it
 *
 * Returns: (transfer full) (nullable): the line without its end, or %NULL
 *   with @error set, or without it at the end of the stream
 */
gchar         *pod_line_reader_read_finish(GAsyncResult  *result,
                                           gboolean      *cut,
                                           GError       **error);

G_END_DECLS
