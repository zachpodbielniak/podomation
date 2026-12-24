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

/*
 * The built module itself is loaded, as an engine loads it: what is tested
 * is that the `bacon` program it needs was built beside it and is found.
 */
typedef GType (*RegisterFunc)(void);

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
 * A script, and a `$( )` in it, run in the program. Told by the name the
 * kernel has for the parent of a command: a mere fork of this process has
 * this test's name, and hangs now and then instead.
 */
static void
test_a_script_is_a_program(void)
{
	g_autofree gchar *path = module_path();
	GModule          *module = g_module_open(path, G_MODULE_BIND_LAZY);
	RegisterFunc      module_register;
	PodEventHandler  *handler;
	GThread          *threads[3];
	guint             i;

	if (module == NULL)
		g_error("%s: %s", path, g_module_error());
	g_assert_true(g_module_symbol(module, "pod_module_register",
	                              (gpointer *)&module_register));
	handler = g_object_new(module_register(), NULL);

	for (i = 0; i < G_N_ELEMENTS(threads); i++)
		threads[i] = g_thread_new("churn", churn, NULL);

	for (i = 0; i < 50; i++) {
		g_autoptr(GVariant)  params = NULL;
		g_autoptr(GVariant)  result = NULL;
		const gchar         *names = NULL;

		params = g_variant_ref_sink(g_variant_new("(s)",
			"/bin/sh -c 'read -r n < /proc/$PPID/comm; echo $n'\n"
			"name=$(/bin/sh -c 'read -r n < /proc/$PPID/comm; echo $n'; "
			"/bin/true)\necho $name"));
		g_assert_true(pod_event_handler_handle_event(
			handler, "run_inline", NULL, params, &result));
		g_variant_ref_sink(result);
		g_assert_true(g_variant_lookup(result, "stdout", "&s", &names));
		g_assert_cmpstr(names, ==, "bacon\nbacon\n");
	}

	g_atomic_int_set(&stop_churning, TRUE);
	for (i = 0; i < G_N_ELEMENTS(threads); i++)
		g_thread_join(threads[i]);
	g_object_unref(handler);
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
	g_test_add_func("/bacon-module/threads/a-script-is-a-program",
	                test_a_script_is_a_program);
	return g_test_run();
}
