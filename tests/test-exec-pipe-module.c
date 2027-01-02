/*
 * test-exec-pipe-module.c - Unit tests for PodExecPipeModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>

#include <glib/gstdio.h>
#include <string.h>
#include <sys/resource.h>

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/exec_pipe/pod-exec-pipe-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_type_registration(void)
{
	GType type;

	type = pod_exec_pipe_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodExecPipeModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_TYPE_EXEC_PIPE_MODULE macro matches get_type()            */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_type_macro(void)
{
	g_assert_true(POD_TYPE_EXEC_PIPE_MODULE == pod_exec_pipe_module_get_type());
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_EXEC_PIPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: constructor creates a valid object with correct type casts     */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_new_basic(void)
{
	PodExecPipeModule *m;

	m = pod_exec_pipe_module_new("echo hello");
	g_assert_nonnull(m);
	g_assert_true(POD_IS_EXEC_PIPE_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: constructor with NULL command does not crash                   */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_new_null_command(void)
{
	PodExecPipeModule *m;

	m = pod_exec_pipe_module_new(NULL);
	g_assert_nonnull(m);
	g_assert_true(POD_IS_EXEC_PIPE_MODULE(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "exec_pipe"                                  */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_get_name(void)
{
	PodExecPipeModule *m;
	const gchar *name;

	m = pod_exec_pipe_module_new("echo test");
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "exec_pipe");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL string                       */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_get_description(void)
{
	PodExecPipeModule *m;
	const gchar *desc;

	m = pod_exec_pipe_module_new(NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events includes "on_line" and "on_exit"         */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_supported_events(void)
{
	PodExecPipeModule *m;
	const gchar *const *events;
	gboolean found_on_line = FALSE;
	gboolean found_on_exit = FALSE;
	gint i;

	m = pod_exec_pipe_module_new(NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_line") == 0)
			found_on_line = TRUE;
		if (g_strcmp0(events[i], "on_exit") == 0)
			found_on_exit = TRUE;
	}

	g_assert_true(found_on_line);
	g_assert_true(found_on_exit);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events list has exactly 2 entries                    */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_supported_events_count(void)
{
	PodExecPipeModule *m;
	const gchar *const *events;
	gint count = 0;

	m = pod_exec_pipe_module_new(NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 2);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_STREAM                   */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_event_kind(void)
{
	PodExecPipeModule *m;
	PodEventKind kind;

	m = pod_exec_pipe_module_new(NULL);
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_STREAM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: command property round-trip via g_object_get                   */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_property_command(void)
{
	PodExecPipeModule *m;
	gchar *val = NULL;

	m = pod_exec_pipe_module_new("tail -f /var/log/syslog");

	g_object_get(m, "command", &val, NULL);
	g_assert_cmpstr(val, ==, "tail -f /var/log/syslog");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: command property is NULL when constructed with NULL            */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_property_null_command(void)
{
	PodExecPipeModule *m;
	gchar *val = NULL;

	m = pod_exec_pipe_module_new(NULL);

	g_object_get(m, "command", &val, NULL);
	g_assert_null(val);
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: module is not an event handler                                */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_not_event_handler(void)
{
	PodExecPipeModule *m;

	m = pod_exec_pipe_module_new(NULL);
	g_assert_false(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE                                         */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_activate(void)
{
	PodExecPipeModule *m;
	gboolean result;

	m = pod_exec_pipe_module_new(NULL);
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: repeated get_type calls return the same GType                 */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_type_stable(void)
{
	GType a, b;

	a = pod_exec_pipe_module_get_type();
	b = pod_exec_pipe_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_exec_pipe_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: empty string command is stored correctly                       */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_empty_command(void)
{
	PodExecPipeModule *m;
	gchar *val = NULL;

	m = pod_exec_pipe_module_new("");

	g_object_get(m, "command", &val, NULL);
	g_assert_cmpstr(val, ==, "");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: command with special characters is preserved                   */
/* ------------------------------------------------------------------ */

static void
test_exec_pipe_module_command_with_special_chars(void)
{
	PodExecPipeModule *m;
	gchar *val = NULL;

	m = pod_exec_pipe_module_new("grep -E 'foo|bar' /tmp/test.log");

	g_object_get(m, "command", &val, NULL);
	g_assert_cmpstr(val, ==, "grep -E 'foo|bar' /tmp/test.log");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Bounded lines: a child that withholds the newline                   */
/* ------------------------------------------------------------------ */

/*
 * Far under the 64 MiB the child writes (base RSS growth was 262400 KB),
 * far over the prefix that is kept (at most 1 MiB). ASan's quarantine of
 * that prefix measured 17236 KB, so 16 MiB is too tight there. 64 MiB
 * stays clear of both. ru_maxrss on Linux is kilobytes.
 */
#define EXEC_PIPE_GROWTH_LIMIT_KB (64 * 1024)

typedef struct
{
	gboolean got_good;
	guint32  good_number;
	guint    lines;
	gboolean exited;
	guint    cut_warnings;
} ExecLineLog;

static void
exec_on_event(PodEventSource *source,
              const gchar    *name,
              GVariant       *data,
              gpointer        user_data)
{
	ExecLineLog *log = user_data;
	const gchar *line = NULL;
	guint32      number = 0;

	(void)source;
	if (g_strcmp0(name, "on_exit") == 0)
	{
		log->exited = TRUE;
		return;
	}
	if (g_strcmp0(name, "on_line") != 0)
		return;
	log->lines++;
	g_variant_lookup(data, "line", "&s", &line);
	g_variant_lookup(data, "line_number", "u", &number);
	if (g_strcmp0(line, "POD-GOOD-LINE") == 0)
	{
		log->got_good = TRUE;
		log->good_number = number;
	}
}

static void
exec_on_cut_warning(const gchar    *domain,
                    GLogLevelFlags  level,
                    const gchar    *message,
                    gpointer        user_data)
{
	ExecLineLog *log = user_data;

	if ((level & G_LOG_LEVEL_MASK) == G_LOG_LEVEL_WARNING &&
	    message != NULL && strstr(message, "longer than") != NULL)
		log->cut_warnings++;
	g_log_default_handler(domain, level, message, NULL);
}

static glong
exec_peak_kb(void)
{
	struct rusage usage;

	g_assert_cmpint(getrusage(RUSAGE_SELF, &usage), ==, 0);
	return usage.ru_maxrss;
}

/*
 * A stand-in child on PATH. @mode is flood (64 MiB, no newline, then the
 * tail file), last (the tail file and exit) or stop (the tail file, no
 * newline, then sleep). The tail is written with dd so it is not stuck
 * in the shell's stdio buffer.
 */
static gchar *
exec_child_install(const gchar *mode,
                   const gchar *tail,
                   gsize        tail_len)
{
	g_autofree gchar *script_path = NULL;
	g_autofree gchar *tail_path = NULL;
	g_autofree gchar *script = NULL;
	g_autofree gchar *new_path = NULL;
	gchar            *dir;
	GError           *error = NULL;

	dir = g_dir_make_tmp("pod-exec-line-XXXXXX", &error);
	g_assert_no_error(error);
	tail_path = g_build_filename(dir, "tail", NULL);
	script_path = g_build_filename(dir, "pod-line-child", NULL);
	g_assert_true(g_file_set_contents(tail_path, tail, (gssize)tail_len,
	                                  NULL));
	script = g_strdup_printf(
		"#!/bin/sh\n"
		"set -eu\n"
		"mode=\"${POD_LINE_MODE:-flood}\"\n"
		"case \"$mode\" in\n"
		"    flood)\n"
		"        dd if=/dev/zero bs=1048576 count=64 status=none | tr '\\0' 'x'\n"
		"        dd if=\"$POD_LINE_TAIL\" bs=4096 status=none\n"
		"        exec sleep 60\n"
		"        ;;\n"
		"    last)\n"
		"        dd if=\"$POD_LINE_TAIL\" bs=4096 status=none\n"
		"        exit 0\n"
		"        ;;\n"
		"    stop)\n"
		"        dd if=\"$POD_LINE_TAIL\" bs=4096 status=none\n"
		"        exec sleep 60\n"
		"        ;;\n"
		"    hold)\n"
		"        printf 'OLD-LINE\\n'\n"
		"        exec 1>&-\n"
		"        exec sleep 30\n"
		"        ;;\n"
		"    anew)\n"
		"        printf 'NEW-LINE\\n'\n"
		"        exit 0\n"
		"        ;;\n"
		"esac\n"
		"exit 0\n");
	g_assert_true(g_file_set_contents(script_path, script, -1, NULL));
	g_assert_cmpint(g_chmod(script_path, 0755), ==, 0);
	g_setenv("POD_LINE_MODE", mode, TRUE);
	g_setenv("POD_LINE_TAIL", tail_path, TRUE);
	new_path = g_strdup_printf("%s:%s", dir, g_getenv("PATH"));
	g_setenv("PATH", new_path, TRUE);
	return dir;
}

static void
exec_child_remove(gchar *dir, const gchar *path_was)
{
	g_autofree gchar *script_path = NULL;
	g_autofree gchar *tail_path = NULL;

	g_setenv("PATH", path_was, TRUE);
	g_unsetenv("POD_LINE_MODE");
	g_unsetenv("POD_LINE_TAIL");
	script_path = g_build_filename(dir, "pod-line-child", NULL);
	tail_path = g_build_filename(dir, "tail", NULL);
	g_unlink(script_path);
	g_unlink(tail_path);
	g_rmdir(dir);
	g_free(dir);
}

static gboolean
exec_arm(gpointer data)
{
	*(gboolean *)data = TRUE;
	return G_SOURCE_REMOVE;
}

static gboolean
exec_pump(gboolean *flag, gint64 budget_ms)
{
	gint64 end = g_get_monotonic_time() + budget_ms * G_TIME_SPAN_MILLISECOND;

	while (!*flag && g_get_monotonic_time() < end)
		g_main_context_iteration(NULL, TRUE);
	return *flag;
}

static void
exec_drain(void)
{
	while (g_main_context_iteration(NULL, FALSE))
		;
}

/* 64 MiB with no newline must not stick, and the next line still fires. */
static void
test_exec_pipe_line_no_end(void)
{
	g_autofree gchar *path_was = g_strdup(g_getenv("PATH"));
	gchar            *dir;
	PodExecPipeModule *m;
	ExecLineLog       log;
	glong             before;
	glong             after;
	guint             handler;
	GLogLevelFlags    fatal_was;
	GError           *error = NULL;
	const gchar       tail[] = "\nPOD-GOOD-LINE\n";

	memset(&log, 0, sizeof(log));
	dir = exec_child_install("flood", tail, sizeof(tail) - 1);
	m = pod_exec_pipe_module_new("pod-line-child");
	g_signal_connect(m, "event-fired", G_CALLBACK(exec_on_event), &log);
	handler = g_log_set_handler("Podomation", G_LOG_LEVEL_WARNING,
	                            exec_on_cut_warning, &log);
	/*
	 * g_test_init makes warnings fatal, and the fatal bit is delivered
	 * to the log handler on its own, so a fatal-handler that only
	 * matches the warning bit still aborts. Drop that for this read.
	 * The handler still counts the one cut warning.
	 */
	fatal_was = g_log_set_always_fatal(G_LOG_FATAL_MASK);
	before = exec_peak_kb();
	g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
	g_assert_no_error(error);
	g_assert_true(exec_pump(&log.got_good, 60000));
	after = exec_peak_kb();
	g_test_message("exec_pipe rss %ld -> %ld (%ld KB), lines %u, warnings %u",
	               before, after, after - before, log.lines, log.cut_warnings);
	pod_event_source_stop(POD_EVENT_SOURCE(m));
	exec_drain();
	g_object_unref(m);
	exec_drain();
	g_log_remove_handler("Podomation", handler);
	g_log_set_always_fatal(fatal_was);
	exec_child_remove(dir, path_was);

	g_assert_cmpuint(log.good_number, ==, 2);
	g_assert_cmpint(after - before, <, EXEC_PIPE_GROWTH_LIMIT_KB);
	g_assert_cmpuint(log.cut_warnings, ==, 1);
}

/* The last line of a child that exits without a newline is still a line. */
static void
test_exec_pipe_line_last(void)
{
	g_autofree gchar *path_was = g_strdup(g_getenv("PATH"));
	gchar            *dir;
	PodExecPipeModule *m;
	ExecLineLog       log;
	GError           *error = NULL;
	const gchar       tail[] = "POD-GOOD-LINE";

	memset(&log, 0, sizeof(log));
	dir = exec_child_install("last", tail, sizeof(tail) - 1);
	m = pod_exec_pipe_module_new("pod-line-child");
	g_signal_connect(m, "event-fired", G_CALLBACK(exec_on_event), &log);
	g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
	g_assert_no_error(error);
	g_assert_true(exec_pump(&log.exited, 5000));
	g_assert_true(log.got_good);
	g_assert_cmpuint(log.lines, ==, 1);
	pod_event_source_stop(POD_EVENT_SOURCE(m));
	exec_drain();
	g_object_unref(m);
	exec_drain();
	exec_child_remove(dir, path_was);
}

/* stop() while a line has no end: no event, and nothing touches a freed module. */
static void
test_exec_pipe_line_stop_pending(void)
{
	g_autofree gchar *path_was = g_strdup(g_getenv("PATH"));
	gchar            *dir;
	PodExecPipeModule *m;
	ExecLineLog       log;
	gboolean          armed = FALSE;
	GError           *error = NULL;
	const gchar       tail[] = "PARTIAL";

	memset(&log, 0, sizeof(log));
	dir = exec_child_install("stop", tail, sizeof(tail) - 1);
	m = pod_exec_pipe_module_new("pod-line-child");
	g_signal_connect(m, "event-fired", G_CALLBACK(exec_on_event), &log);
	g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
	g_assert_no_error(error);
	/* Let the child write and the read arm, without completing a line. */
	g_timeout_add(150, exec_arm, &armed);
	while (!armed)
		g_main_context_iteration(NULL, TRUE);
	pod_event_source_stop(POD_EVENT_SOURCE(m));
	exec_drain();
	g_object_unref(m);
	exec_drain();
	exec_child_remove(dir, path_was);
	g_assert_cmpuint(log.lines, ==, 0);
	g_assert_false(log.exited);
	g_assert_false(log.got_good);
}

/* ------------------------------------------------------------------ */
/* max_line_length, which exec_pipe_keep() turns into the reader max   */
/* ------------------------------------------------------------------ */

typedef struct
{
	gchar   *line[4];
	guint32  number[4];
	guint    n_lines;
	guint    n_exit;
	gint32   exit_code;
	guint32  total_lines;
	guint    criticals;
} ExecKeepLog;

static void
exec_keep_event(PodEventSource *source,
                const gchar    *name,
                GVariant       *data,
                gpointer        user_data)
{
	ExecKeepLog *log = user_data;
	const gchar *line = NULL;
	guint32      number = 0;

	(void)source;
	if (g_strcmp0(name, "on_exit") == 0)
	{
		log->n_exit++;
		g_variant_lookup(data, "exit_code", "i", &log->exit_code);
		g_variant_lookup(data, "total_lines", "u", &log->total_lines);
		return;
	}
	if (g_strcmp0(name, "on_line") != 0)
		return;
	if (log->n_lines >= G_N_ELEMENTS(log->line))
		return;
	g_variant_lookup(data, "line", "&s", &line);
	g_variant_lookup(data, "line_number", "u", &number);
	log->line[log->n_lines] = g_strdup(line);
	log->number[log->n_lines] = number;
	log->n_lines++;
}

static void
exec_keep_critical(const gchar    *domain,
                   GLogLevelFlags  level,
                   const gchar    *message,
                   gpointer        user_data)
{
	ExecKeepLog *log = user_data;

	(void)domain;
	(void)message;
	if ((level & G_LOG_LEVEL_CRITICAL) != 0)
		log->criticals++;
	g_log_default_handler(domain, level, message, NULL);
}

static void
exec_keep_free(ExecKeepLog *log)
{
	guint i;

	for (i = 0; i < log->n_lines; i++)
		g_free(log->line[i]);
}

static gboolean
exec_keep_until(ExecKeepLog *log,
                guint        lines,
                guint        exits,
                gint64       budget_ms)
{
	gint64 end = g_get_monotonic_time() + budget_ms * G_TIME_SPAN_MILLISECOND;

	while ((log->n_lines < lines || log->n_exit < exits) &&
	       g_get_monotonic_time() < end)
		g_main_context_iteration(NULL, TRUE);
	return log->n_lines >= lines && log->n_exit >= exits;
}

/*
 * @tail is the child's whole stdout. max_line_length is what configure
 * writes, and exec_pipe_keep() is what the reader is given.
 */
static void
exec_keep_run(guint         max_line,
              const gchar  *tail,
              gsize         tail_len,
              ExecKeepLog  *log)
{
	g_autofree gchar *path_was = g_strdup(g_getenv("PATH"));
	gchar            *dir;
	PodExecPipeModule *m;
	GLogLevelFlags    fatal_was;
	guint             handler = 0;
	GError           *error = NULL;

	memset(log, 0, sizeof(*log));
	dir = exec_child_install("last", tail, tail_len);
	m = pod_exec_pipe_module_new("pod-line-child");
	m->max_line_length = max_line;
	g_signal_connect(m, "event-fired", G_CALLBACK(exec_keep_event), log);
	handler = g_log_set_handler("GLib", G_LOG_LEVEL_CRITICAL,
	                            exec_keep_critical, log);
	/* A cut is a warning. Criticals stay fatal. */
	fatal_was = g_log_set_always_fatal(G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);
	g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
	g_assert_no_error(error);
	g_assert_true(exec_keep_until(log, 2, 1, 10000));
	pod_event_source_stop(POD_EVENT_SOURCE(m));
	exec_drain();
	g_object_unref(m);
	exec_drain();
	g_log_set_always_fatal(fatal_was);
	g_log_remove_handler("GLib", handler);
	exec_child_remove(dir, path_was);
}

/* 20 bytes, keep 8: the prefix, then the next line whole. */
static void
test_exec_pipe_keep_8(void)
{
	ExecKeepLog   log;
	const gchar   tail[] = "xxxxxxxxxxxxxxxxxxxx\nNEXT\n";

	exec_keep_run(8, tail, sizeof(tail) - 1, &log);
	g_assert_cmpuint(log.n_lines, ==, 2);
	g_assert_cmpstr(log.line[0], ==, "xxxxxxxx");
	g_assert_cmpuint(log.number[0], ==, 1);
	g_assert_cmpstr(log.line[1], ==, "NEXT");
	g_assert_cmpuint(log.number[1], ==, 2);
	g_assert_cmpuint(log.criticals, ==, 0);
	exec_keep_free(&log);
}

/*
 * A 3-byte character starts at byte 7, so byte 8 is its middle.
 * The event string is still valid UTF-8, and nothing is critical.
 */
static void
test_exec_pipe_keep_utf8(void)
{
	ExecKeepLog log;
	gchar       tail[20 + 1 + 10];
	gsize       n;

	memset(tail, 'a', 7);
	tail[7] = (gchar)0xE2;
	tail[8] = (gchar)0x82;
	tail[9] = (gchar)0xAC;
	memset(tail + 10, 'b', 10);
	memcpy(tail + 20, "\nNEXT\n", 6);
	n = 20 + 6;

	exec_keep_run(8, tail, n, &log);
	g_assert_cmpuint(log.n_lines, ==, 2);
	g_assert_true(g_utf8_validate(log.line[0], -1, NULL));
	g_assert_true(g_str_has_prefix(log.line[0], "aaaaaaa"));
	g_assert_cmpuint(strlen(log.line[0]), <, 20);
	g_assert_cmpuint(log.number[0], ==, 1);
	g_assert_cmpstr(log.line[1], ==, "NEXT");
	g_assert_cmpuint(log.number[1], ==, 2);
	g_assert_cmpuint(log.criticals, ==, 0);
	exec_keep_free(&log);
}

/* 1 MiB + 100 bytes. 0 and a max above 1 MiB both cut at 1 MiB. */
static void
exec_keep_ceiling(guint max_line)
{
	ExecKeepLog     log;
	const gsize     mib = (gsize)1024 * 1024;
	gchar          *tail;
	gsize           n;

	tail = g_malloc(mib + 100 + 8);
	memset(tail, 'x', mib);
	memset(tail + mib, 'y', 100);
	memcpy(tail + mib + 100, "\nSECOND\n", 8);
	n = mib + 100 + 8;

	exec_keep_run(max_line, tail, n, &log);
	g_free(tail);
	g_assert_cmpuint(log.n_lines, ==, 2);
	g_assert_cmpuint(strlen(log.line[0]), ==, mib);
	g_assert_cmpint(log.line[0][0], ==, 'x');
	g_assert_cmpint(log.line[0][mib - 1], ==, 'x');
	g_assert_cmpuint(log.number[0], ==, 1);
	g_assert_cmpstr(log.line[1], ==, "SECOND");
	g_assert_cmpuint(log.number[1], ==, 2);
	exec_keep_free(&log);
}

static void
test_exec_pipe_keep_above(void)
{
	exec_keep_ceiling((guint)EXEC_PIPE_LINE_MAX + 100);
}

static void
test_exec_pipe_keep_zero(void)
{
	exec_keep_ceiling(0);
}

/*
 * Stop, then start at once, while the old child's stdout read has
 * reached EOF and its wait is still pending (it sleeps after closing
 * stdout). Nothing from that child may show up in the new run.
 */
static void
test_exec_pipe_restart_pending(void)
{
	g_autofree gchar *path_was = g_strdup(g_getenv("PATH"));
	gchar            *dir;
	PodExecPipeModule *m;
	ExecKeepLog       log;
	gboolean          armed = FALSE;
	GError           *error = NULL;

	memset(&log, 0, sizeof(log));
	dir = exec_child_install("hold", "", 0);
	m = pod_exec_pipe_module_new("pod-line-child");
	g_signal_connect(m, "event-fired", G_CALLBACK(exec_keep_event), &log);
	g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
	g_assert_no_error(error);
	g_assert_true(exec_keep_until(&log, 1, 0, 5000));
	g_assert_cmpstr(log.line[0], ==, "OLD-LINE");

	/* EOF queues the wait. The child is still asleep, so on_exit is not yet. */
	g_timeout_add(200, exec_arm, &armed);
	while (!armed)
		g_main_context_iteration(NULL, TRUE);
	g_assert_cmpuint(log.n_exit, ==, 0);

	pod_event_source_stop(POD_EVENT_SOURCE(m));
	g_setenv("POD_LINE_MODE", "anew", TRUE);
	g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
	g_assert_no_error(error);
	g_assert_true(exec_keep_until(&log, 2, 1, 5000));

	g_assert_cmpuint(log.n_lines, ==, 2);
	g_assert_cmpstr(log.line[1], ==, "NEW-LINE");
	g_assert_cmpuint(log.number[1], ==, 1);
	g_assert_cmpuint(log.n_exit, ==, 1);
	g_assert_cmpint(log.exit_code, ==, 0);
	g_assert_cmpuint(log.total_lines, ==, 1);

	pod_event_source_stop(POD_EVENT_SOURCE(m));
	exec_drain();
	g_object_unref(m);
	exec_drain();
	exec_child_remove(dir, path_was);
	exec_keep_free(&log);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/exec-pipe-module/type-registration",
	                test_exec_pipe_module_type_registration);
	g_test_add_func("/exec-pipe-module/type-macro",
	                test_exec_pipe_module_type_macro);
	g_test_add_func("/exec-pipe-module/register",
	                test_exec_pipe_module_register);
	g_test_add_func("/exec-pipe-module/new-basic",
	                test_exec_pipe_module_new_basic);
	g_test_add_func("/exec-pipe-module/new-null-command",
	                test_exec_pipe_module_new_null_command);
	g_test_add_func("/exec-pipe-module/get-name",
	                test_exec_pipe_module_get_name);
	g_test_add_func("/exec-pipe-module/get-description",
	                test_exec_pipe_module_get_description);
	g_test_add_func("/exec-pipe-module/supported-events",
	                test_exec_pipe_module_supported_events);
	g_test_add_func("/exec-pipe-module/supported-events-count",
	                test_exec_pipe_module_supported_events_count);
	g_test_add_func("/exec-pipe-module/event-kind",
	                test_exec_pipe_module_event_kind);
	g_test_add_func("/exec-pipe-module/property-command",
	                test_exec_pipe_module_property_command);
	g_test_add_func("/exec-pipe-module/property-null-command",
	                test_exec_pipe_module_property_null_command);
	g_test_add_func("/exec-pipe-module/not-event-handler",
	                test_exec_pipe_module_not_event_handler);
	g_test_add_func("/exec-pipe-module/activate",
	                test_exec_pipe_module_activate);
	g_test_add_func("/exec-pipe-module/type-stable",
	                test_exec_pipe_module_type_stable);
	g_test_add_func("/exec-pipe-module/parent-type",
	                test_exec_pipe_module_parent_type);
	g_test_add_func("/exec-pipe-module/empty-command",
	                test_exec_pipe_module_empty_command);
	g_test_add_func("/exec-pipe-module/command-with-special-chars",
	                test_exec_pipe_module_command_with_special_chars);
	g_test_add_func("/exec-pipe-module/lines/no-end",
	                test_exec_pipe_line_no_end);
	g_test_add_func("/exec-pipe-module/lines/last-without-newline",
	                test_exec_pipe_line_last);
	g_test_add_func("/exec-pipe-module/lines/stop-pending",
	                test_exec_pipe_line_stop_pending);
	g_test_add_func("/exec-pipe-module/lines/keep-8",
	                test_exec_pipe_keep_8);
	g_test_add_func("/exec-pipe-module/lines/keep-utf8",
	                test_exec_pipe_keep_utf8);
	g_test_add_func("/exec-pipe-module/lines/keep-above",
	                test_exec_pipe_keep_above);
	g_test_add_func("/exec-pipe-module/lines/keep-zero",
	                test_exec_pipe_keep_zero);
	g_test_add_func("/exec-pipe-module/lines/restart-pending",
	                test_exec_pipe_restart_pending);

	return g_test_run();
}
