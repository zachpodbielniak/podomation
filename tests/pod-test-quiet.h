/*
 * pod-test-quiet.h - Run a call that is meant to log, and read what it said
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * g_test_init() makes every warning and critical fatal, which is right:
 * a module that logs one during a test has something wrong with it. But
 * a test whose subject is a *refusal* -- "this call must reach the
 * module and then fail for the honest reason" -- asks for the warning on
 * purpose, and the warning's text is the evidence.
 *
 * g_test_expect_message() is the usual answer and does not fit: it makes
 * every *other* message fatal too, and these paths log several. So
 * bracket the call, keep what was logged, and put the fatal mask back
 * afterwards -- a warning outside the bracket is still a finding.
 *
 * Reading the log rather than the return value matters for the
 * marshalling tests in particular. Several modules refuse a missing
 * argument with a g_warning() and no result variant at all, so the
 * refusal that says "you did not pass X" exists nowhere else.
 */

#pragma once

#include <glib.h>

typedef struct {
    GLogFunc       prev_handler;
    GLogLevelFlags prev_fatal;
    GString       *log;
} PodTestQuiet;

/* Only one bracket can be open at a time; these tests are serial. */
static PodTestQuiet *pod_test_quiet_current = NULL;

/* Other threads log too: GIO's own, and the server a test runs. */
G_LOCK_DEFINE_STATIC(pod_test_quiet);

G_GNUC_UNUSED static void
pod_test_quiet_collect(const gchar    *domain,
                       GLogLevelFlags  level,
                       const gchar    *message,
                       gpointer        user_data)
{
    (void)level;
    (void)user_data;

    G_LOCK(pod_test_quiet);
    if (pod_test_quiet_current != NULL)
        g_string_append_printf(pod_test_quiet_current->log, "%s: %s\n",
                               domain != NULL ? domain : "",
                               message != NULL ? message : "");
    G_UNLOCK(pod_test_quiet);
}

G_GNUC_UNUSED static void
pod_test_quiet_begin(PodTestQuiet *q)
{
    q->log          = g_string_new(NULL);
    q->prev_handler = g_log_set_default_handler(pod_test_quiet_collect, NULL);
    q->prev_fatal   = g_log_set_always_fatal((GLogLevelFlags)G_LOG_FATAL_MASK);

    pod_test_quiet_current = q;
}

/*
 * Ends the bracket and hands back everything that was logged inside it.
 * Transfer full.
 */
G_GNUC_UNUSED static gchar *
pod_test_quiet_end(PodTestQuiet *q)
{
    G_LOCK(pod_test_quiet);
    pod_test_quiet_current = NULL;
    G_UNLOCK(pod_test_quiet);

    g_log_set_always_fatal(q->prev_fatal);
    g_log_set_default_handler(q->prev_handler, NULL);

    return g_string_free(q->log, FALSE);
}
