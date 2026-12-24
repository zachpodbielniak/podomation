/*
 * test-bacon-threads.c - The bacon module in a process with other threads
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <gmodule.h>
#include <unistd.h>
#include <bacon.h>

/*
 * The built module itself is loaded, as an engine loads it: what is tested
 * is that the `bacon` program it needs was built beside it and is found.
 */
typedef BaconShell *(*ShellNewFunc)(BaconFlags flags);
typedef void (*ExecuteLinesFunc)(BaconShell *shell, gchar **lines);
typedef gint (*ExitCodeFunc)(BaconShell *shell);

static gint stop_churning;

/* Takes and drops the locks a forked child would find held. */
static gpointer
churn(gpointer data)
{
	(void)data;

	while (!g_atomic_int_get(&stop_churning)) {
		GObject *object = g_object_new(G_TYPE_OBJECT, NULL);

		g_object_set_data(object, "pod-test", object);
		g_intern_string("pod-test");
		g_object_unref(object);
	}
	return NULL;
}

static gchar *
module_path(void)
{
	g_autofree gchar *exe = g_file_read_link("/proc/self/exe", NULL);
	g_autofree gchar *tests = g_path_get_dirname(exe);

	return g_build_filename(tests, "..", "modules",
	                        "libpod-module-bacon.so", NULL);
}

/*
 * A `$( )` in the module's shell runs in a program of its own. Told by the
 * name the kernel has for the parent of a command in it: a copy that was
 * only forked has this test's name, and hangs now and then instead.
 */
static void
test_a_copy_is_a_program(void)
{
	g_autofree gchar *path = module_path();
	GModule          *module = g_module_open(path, G_MODULE_BIND_LAZY);
	ShellNewFunc      shell_new;
	ExecuteLinesFunc  execute;
	ExitCodeFunc      exit_code;
	BaconShell       *shell;
	GThread          *threads[3];
	guint             i;

	if (module == NULL)
		g_error("%s: %s", path, g_module_error());
	g_assert_true(g_module_symbol(module, "bacon_shell_new",
	                              (gpointer *)&shell_new));
	g_assert_true(g_module_symbol(module, "bacon_shell_execute_lines",
	                              (gpointer *)&execute));
	g_assert_true(g_module_symbol(module, "bacon_shell_get_last_exit_code",
	                              (gpointer *)&exit_code));

	for (i = 0; i < G_N_ELEMENTS(threads); i++)
		threads[i] = g_thread_new("churn", churn, NULL);

	shell = shell_new(BACON_FLAG_NONE);
	for (i = 0; i < 50; i++) {
		/* Its own each time: the shell trims the lines where they are. */
		g_auto(GStrv) lines = g_strsplit(
			"name=$(/bin/sh -c 'read -r n < /proc/$PPID/comm; echo $n'; "
			"/bin/true)\n"
			"/usr/bin/test \"$name\" = bacon", "\n", -1);

		execute(shell, lines);
		g_assert_cmpint(exit_code(shell), ==, 0);
	}

	g_atomic_int_set(&stop_churning, TRUE);
	for (i = 0; i < G_N_ELEMENTS(threads); i++)
		g_thread_join(threads[i]);
	g_object_unref(shell);
	/* The module's types are registered now, so it stays loaded. */
}

int
main(int argc, char *argv[])
{
	/* Nothing on the PATH may stand in for the program beside the module. */
	g_setenv("PATH", "/nonexistent", TRUE);

	/* A hang is a failure, not a wait. */
	alarm(60);

	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/bacon-module/threads/a-copy-is-a-program",
	                test_a_copy_is_a_program);
	return g_test_run();
}
