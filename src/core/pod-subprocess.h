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
 * These wrappers add a hard time budget and, when it is exceeded, kill
 * the child together with everything it started: each child is spawned
 * as the leader of its own process group, and the deadline kills the
 * group and cancels the pipe reads, then reaps the child before the
 * call returns. Use the async form on anything reached from a main-loop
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
 * POD_SUBPROCESS_NO_TIMEOUT:
 *
 * A @timeout_ms that sets no deadline at all: the call waits for the
 * child however long it takes. For a caller that is handed its budget
 * by somebody else and was told "none" (0 already means the default).
 * The child is still spawned in a group of its own.
 */
#define POD_SUBPROCESS_NO_TIMEOUT (G_MAXUINT)

/**
 * pod_subprocess_run_sync:
 * @argv: (array zero-terminated=1): NULL-terminated command and arguments
 * @stdin_text: (nullable): text to write to the child's stdin, or %NULL
 * @timeout_ms: time budget in milliseconds; 0 uses
 *   %POD_SUBPROCESS_DEFAULT_TIMEOUT_MS, %POD_SUBPROCESS_NO_TIMEOUT waits
 *   for ever
 * @stdout_text: (out) (optional) (nullable): child stdout, or %NULL to discard
 * @stderr_text: (out) (optional) (nullable): child stderr, or %NULL to discard
 * @exit_status: (out) (optional): child exit status, or -1 if it was
 *   terminated by a signal; %NULL to ignore
 * @error: (out) (optional): return location for a #GError
 *
 * Runs @argv to completion, bounded by @timeout_ms. On expiry the
 * child's process group is killed -- the child and every descendant
 * that did not leave the group -- the pipe reads are cancelled, the
 * child is reaped, and the call fails with %POD_ERROR_SUBPROCESS_TIMEOUT.
 *
 * Output that is not valid UTF-8 fails the call; see
 * pod_subprocess_run_sync_full() to repair it instead.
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
 * pod_subprocess_run_sync_full:
 * @argv: (array zero-terminated=1): NULL-terminated command and arguments
 * @stdin_text: (nullable): text to write to the child's stdin, or %NULL
 * @timeout_ms: time budget in milliseconds; 0 uses
 *   %POD_SUBPROCESS_DEFAULT_TIMEOUT_MS, %POD_SUBPROCESS_NO_TIMEOUT waits
 *   for ever
 * @repair_utf8: %TRUE to replace invalid UTF-8 in the output with
 *   U+FFFD rather than failing the call
 * @stdout_text: (out) (optional) (nullable): child stdout, or %NULL to discard
 * @stderr_text: (out) (optional) (nullable): child stderr, or %NULL to discard
 * @exit_status: (out) (optional): child exit status, or -1 if it was
 *   terminated by a signal; %NULL to ignore
 * @error: (out) (optional): return location for a #GError
 *
 * pod_subprocess_run_sync() for a command whose output is whatever it
 * happens to be -- a command line somebody else wrote, run in a box --
 * where bytes that are not UTF-8 are still the answer. Everything else,
 * the process group and the deadline included, is the same.
 *
 * Returns: %TRUE if the child ran to completion within the budget
 */
gboolean pod_subprocess_run_sync_full(const gchar *const  *argv,
                                      const gchar         *stdin_text,
                                      guint                timeout_ms,
                                      gboolean             repair_utf8,
                                      gchar              **stdout_text,
                                      gchar              **stderr_text,
                                      gint                *exit_status,
                                      GError             **error);

/**
 * pod_subprocess_run_sync_capped:
 * @argv: (array zero-terminated=1): NULL-terminated command and arguments
 * @stdin_text: (nullable): text to write to the child's stdin, or %NULL
 * @timeout_ms: as for pod_subprocess_run_sync_full()
 * @repair_utf8: as for pod_subprocess_run_sync_full()
 * @max_output_bytes: the most stdout and stderr together may hold; 0
 *   for no bound
 * @stdout_text: (out) (optional) (nullable): child stdout
 * @stderr_text: (out) (optional) (nullable): child stderr
 * @exit_status: (out) (optional): child exit status, or -1 if it was
 *   terminated by a signal -- including by reaching the bound
 * @truncated: (out) (optional): whether the bound was reached
 * @error: (out) (optional): return location for a #GError
 *
 * pod_subprocess_run_sync_full() with a bound on what is kept. The
 * other forms accumulate everything the child writes, so a command that
 * never stops writing -- `cat /dev/urandom | base64` in somebody's box --
 * grew the caller's heap until the deadline, and with no deadline for
 * ever (VENTURE #910). The bound is checked as the output accumulates:
 * on reaching it the child's process group is killed, the output kept
 * so far is returned cut at the bound, @truncated is set and the exit
 * status is -1. That is still a call that ran: it returns %TRUE.
 *
 * Returns: %TRUE if the child ran to completion within the budget, or
 *   was cut off at the bound
 */
gboolean pod_subprocess_run_sync_capped(const gchar *const  *argv,
                                        const gchar         *stdin_text,
                                        guint                timeout_ms,
                                        gboolean             repair_utf8,
                                        gsize                max_output_bytes,
                                        gchar              **stdout_text,
                                        gchar              **stderr_text,
                                        gint                *exit_status,
                                        gboolean            *truncated,
                                        GError             **error);

/**
 * pod_subprocess_run_sync_environ:
 * @argv: (array zero-terminated=1): NULL-terminated command and arguments
 * @envp: (nullable) (array zero-terminated=1): the child's whole
 *   environment as "NAME=value" strings, or %NULL for the caller's own
 * @timeout_ms: as for pod_subprocess_run_sync_full()
 * @stdout_text: (out) (optional) (nullable): child stdout, or %NULL to discard
 * @stderr_text: (out) (optional) (nullable): child stderr, or %NULL to discard
 * @exit_status: (out) (optional): child exit status, or -1 if it was
 *   terminated by a signal; %NULL to ignore
 * @error: (out) (optional): return location for a #GError
 *
 * pod_subprocess_run_sync_full() for a child that is told things through
 * its environment, as a script handler's is. Output that is not UTF-8 is
 * repaired.
 *
 * Returns: %TRUE if the child ran to completion within the budget
 */
gboolean pod_subprocess_run_sync_environ(const gchar *const  *argv,
                                         const gchar *const  *envp,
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
 *   %POD_SUBPROCESS_DEFAULT_TIMEOUT_MS, %POD_SUBPROCESS_NO_TIMEOUT waits
 *   for ever
 * @cancellable: (nullable): a #GCancellable, or %NULL. Cancelling it,
 *   from any thread, kills the child's process group as the deadline does:
 *   the signal has been sent when g_cancellable_cancel() returns. @callback
 *   is then given %G_IO_ERROR_CANCELLED, once the child has been reaped. A
 *   run that had already timed out or finished keeps that as its answer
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
 * pod_subprocess_run_async_capped:
 * @argv: (array zero-terminated=1): NULL-terminated command and arguments
 * @stdin_text: (nullable): text to write to the child's stdin, or %NULL
 * @timeout_ms: as for pod_subprocess_run_async()
 * @max_output_bytes: the most stdout and stderr together may hold; 0 for
 *   no bound
 * @cancellable: (nullable): as for pod_subprocess_run_async()
 * @callback: (scope async): as for pod_subprocess_run_async()
 * @user_data: user data for @callback
 *
 * pod_subprocess_run_async() with a bound on what is kept. A child that
 * writes more is killed with its process group, and the run fails with
 * %POD_ERROR_SUBPROCESS_OUTPUT: what there was of the answer is not given,
 * as half a list reads like a whole one.
 *
 * Collect the outcome with pod_subprocess_run_finish().
 *
 * Since: 1.13.0
 */
void pod_subprocess_run_async_capped(const gchar *const  *argv,
                                     const gchar         *stdin_text,
                                     guint                timeout_ms,
                                     gsize                max_output_bytes,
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
 * Completes a pod_subprocess_run_async() call, or a
 * pod_subprocess_run_async_capped() one. A child killed for
 * exceeding its budget -- with its process group, and reaped before the
 * callback runs -- fails with %POD_ERROR_SUBPROCESS_TIMEOUT.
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
