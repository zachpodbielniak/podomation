/*
 * pod-subprocess.h - Bounded child-process execution
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * Modules that shell out to external tools must never block the engine
 * main loop indefinitely. g_subprocess_communicate_utf8() has no timeout,
 * so a child that never exits (a Wayland clipboard read waiting on an
 * unresponsive selection owner, a hung network tool, a stuck container
 * runtime) freezes every pod in the engine, not just the caller.
 *
 * These wrappers add a hard time budget and kill the child when it is
 * exceeded. Use the async form on anything reached from a main-loop
 * callback -- a poll timeout, an event source -- so the loop keeps
 * running while the child works. The sync form is for call sites that
 * genuinely need a blocking answer; it still bounds the wait, and it
 * iterates a private #GMainContext so it cannot re-enter unrelated
 * sources belonging to the caller's loop.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <gio/gio.h>

G_BEGIN_DECLS

/**
 * POD_SUBPROCESS_DEFAULT_TIMEOUT_MS:
 *
 * Default time budget for a shell-out, in milliseconds. Chosen to be
 * generous for a local CLI tool while still bounded.
 */
#define POD_SUBPROCESS_DEFAULT_TIMEOUT_MS (5000)

/**
 * pod_subprocess_run_sync:
 * @argv: (array zero-terminated=1): NULL-terminated command and arguments
 * @stdin_text: (nullable): text to write to the child's stdin, or %NULL
 * @timeout_ms: time budget in milliseconds; 0 uses
 *   %POD_SUBPROCESS_DEFAULT_TIMEOUT_MS
 * @stdout_text: (out) (optional) (nullable): child stdout, or %NULL to discard
 * @stderr_text: (out) (optional) (nullable): child stderr, or %NULL to discard
 * @exit_status: (out) (optional): child exit status, or -1 if it was
 *   terminated by a signal; %NULL to ignore
 * @error: (out) (optional): return location for a #GError
 *
 * Runs @argv to completion, bounded by @timeout_ms. On expiry the child
 * is killed and the call fails with %POD_ERROR_SUBPROCESS_TIMEOUT.
 *
 * A non-zero exit status is NOT an error here -- the call succeeds and
 * reports the status through @exit_status. Check it when the child's
 * exit code is meaningful.
 *
 * This blocks the calling thread for up to @timeout_ms. Do not call it
 * from a main-loop callback on a hot path -- use
 * pod_subprocess_run_async() there instead.
 *
 * Returns: %TRUE if the child ran to completion within the budget
 */
gboolean pod_subprocess_run_sync(const gchar *const  *argv,
                                 const gchar         *stdin_text,
                                 guint                timeout_ms,
                                 gchar              **stdout_text,
                                 gchar              **stderr_text,
                                 gint                *exit_status,
                                 GError             **error);

/**
 * pod_subprocess_run_async:
 * @argv: (array zero-terminated=1): NULL-terminated command and arguments
 * @stdin_text: (nullable): text to write to the child's stdin, or %NULL
 * @timeout_ms: time budget in milliseconds; 0 uses
 *   %POD_SUBPROCESS_DEFAULT_TIMEOUT_MS
 * @cancellable: (nullable): a #GCancellable, or %NULL
 * @callback: (scope async): called when the child finishes, is killed on
 *   timeout, or is cancelled
 * @user_data: user data for @callback
 *
 * Starts @argv and returns immediately. The timeout source and the
 * completion callback are attached to the thread-default #GMainContext
 * at call time, so the caller's main loop keeps running throughout.
 *
 * Collect the outcome with pod_subprocess_run_finish().
 */
void pod_subprocess_run_async(const gchar *const  *argv,
                              const gchar         *stdin_text,
                              guint                timeout_ms,
                              GCancellable        *cancellable,
                              GAsyncReadyCallback  callback,
                              gpointer             user_data);

/**
 * pod_subprocess_run_finish:
 * @result: the #GAsyncResult passed to the callback
 * @stdout_text: (out) (optional) (nullable): child stdout, or %NULL to discard
 * @stderr_text: (out) (optional) (nullable): child stderr, or %NULL to discard
 * @exit_status: (out) (optional): child exit status, or -1 if it was
 *   terminated by a signal; %NULL to ignore
 * @error: (out) (optional): return location for a #GError
 *
 * Completes a pod_subprocess_run_async() call. A child killed for
 * exceeding its budget fails with %POD_ERROR_SUBPROCESS_TIMEOUT.
 *
 * As with the sync form, a non-zero exit status is reported through
 * @exit_status rather than as an error.
 *
 * Returns: %TRUE if the child ran to completion within the budget
 */
gboolean pod_subprocess_run_finish(GAsyncResult  *result,
                                   gchar        **stdout_text,
                                   gchar        **stderr_text,
                                   gint          *exit_status,
                                   GError       **error);

G_END_DECLS
