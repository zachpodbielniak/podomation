/*
 * test-line-reader.c - Lines of a stream, of which none is too long
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

#include "core/pod-line-reader-private.h"

typedef struct
{
	gchar    *line;
	gboolean  cut;
	GError   *error;
	gboolean  done;
} Read;

static void
on_read(GObject      *source,
        GAsyncResult *result,
        gpointer      user_data)
{
	Read *read = user_data;

	(void)source;
	read->line = pod_line_reader_read_finish(result, &read->cut,
	                                         &read->error);
	read->done = TRUE;
}

static Read
next_line(PodLineReader *reader,
          GCancellable  *cancellable)
{
	Read read = { NULL, FALSE, NULL, FALSE };

	pod_line_reader_read_async(reader, NULL, cancellable, on_read, &read);
	g_assert_false(read.done);
	while (!read.done)
		g_main_context_iteration(NULL, TRUE);
	return read;
}

/* Breaks if a line is lost, joined with another or not cut where it is to
 * be, wherever it lies in what was read at a time. */
static void
test_lines(void)
{
	guint round;

	for (round = 0; round < 60; round++)
	{
		const gsize             max = 70000;
		g_autoptr(GString)      text = g_string_new(NULL);
		g_autoptr(GInputStream) stream = NULL;
		g_auto(GStrv)           want = NULL;
		PodLineReader          *reader;
		guint                   n = 0;
		guint                   i;
		gint                    k;

		for (k = g_test_rand_int_range(0, 30); k > 0; k--)
		{
			gint length = g_test_rand_bit()
				? g_test_rand_int_range(0, 20)
				: g_test_rand_int_range(0, 150000);

			/* Often just at the end of a chunk, or at the limit. */
			if (length % 5 == 0)
				length = 65536 - (gint)(text->len % 65536) -
					g_test_rand_int_range(0, 3);
			else if (length % 7 == 0)
				length = (gint)max - 1 +
					g_test_rand_int_range(0, 3);
			for (; length > 0; length--)
				g_string_append_c(text, 'a' + length % 26);
			if (k > 1 || g_test_rand_bit())
				g_string_append_c(text, '\n');
		}

		want   = g_strsplit(text->str, "\n", -1);
		n      = g_strv_length(want);
		if (n > 0 && *want[n - 1] == '\0')
			n--;
		stream = g_memory_input_stream_new_from_data(
			text->str, (gssize)text->len, NULL);
		reader = pod_line_reader_new(stream, max);
		for (i = 0; i <= n; i++)
		{
			Read read = next_line(reader, NULL);

			g_assert_no_error(read.error);
			if (i == n)
			{
				g_assert_null(read.line);
				break;
			}
			g_assert_cmpint(read.cut, ==, strlen(want[i]) > max);
			if (read.cut)
				want[i][max] = '\0';
			g_assert_cmpstr(read.line, ==, want[i]);
			g_free(read.line);
		}
		pod_line_reader_unref(reader);
	}
}

/* Breaks if a read that is under way when the reader goes uses what is
 * freed, or ends as anything but cancelled. */
static void
test_cancelled(void)
{
	g_autoptr(GInputStream)  stream = NULL;
	g_autoptr(GCancellable)  cancellable = g_cancellable_new();
	PodLineReader           *reader;
	Read                     read = { NULL, FALSE, NULL, FALSE };

	stream = g_memory_input_stream_new_from_data("a\nb\n", 4, NULL);
	reader = pod_line_reader_new(stream, 10);
	pod_line_reader_read_async(reader, NULL, cancellable, on_read, &read);
	g_cancellable_cancel(cancellable);
	pod_line_reader_unref(reader);
	while (!read.done)
		g_main_context_iteration(NULL, TRUE);
	g_assert_null(read.line);
	g_assert_error(read.error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
	g_clear_error(&read.error);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/line-reader/lines", test_lines);
	g_test_add_func("/line-reader/cancelled", test_cancelled);

	return g_test_run();
}
