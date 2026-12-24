/*
 * test-bacon-module.c - Unit tests for PodBaconModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <glib/gstdio.h>
#include <string.h>

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/bacon/pod-bacon-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_bacon_module_type_registration(void)
{
	GType type;

	type = pod_bacon_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodBaconModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_IS_BACON_MODULE and interface type macros work            */
/* ------------------------------------------------------------------ */

static void
test_bacon_module_type_macro(void)
{
	PodBaconModule *m;

	m = pod_bacon_module_new();
	g_assert_true(POD_IS_BACON_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_bacon_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_BACON_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "bacon"                                      */
/* ------------------------------------------------------------------ */

static void
test_bacon_module_get_name(void)
{
	PodBaconModule *m;
	const gchar    *name;

	m    = pod_bacon_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "bacon");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL, non-empty string            */
/* ------------------------------------------------------------------ */

static void
test_bacon_module_get_description(void)
{
	PodBaconModule *m;
	const gchar    *desc;

	m    = pod_bacon_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers enumerates all three expected handlers */
/* ------------------------------------------------------------------ */

static void
test_bacon_module_supported_handlers(void)
{
	PodBaconModule     *m;
	const gchar *const *handlers;
	gboolean found_run_file   = FALSE;
	gboolean found_run_fn     = FALSE;
	gboolean found_run_inline = FALSE;
	guint i;

	m        = pod_bacon_module_new();
	handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "run_file") == 0)
			found_run_file = TRUE;
		else if (g_strcmp0(handlers[i], "run_fn") == 0)
			found_run_fn = TRUE;
		else if (g_strcmp0(handlers[i], "run_inline") == 0)
			found_run_inline = TRUE;
	}

	g_assert_true(found_run_file);
	g_assert_true(found_run_fn);
	g_assert_true(found_run_inline);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count == 3                                            */
/* ------------------------------------------------------------------ */

static void
test_bacon_module_handler_count(void)
{
	PodBaconModule     *m;
	const gchar *const *handlers;
	guint               count = 0;

	m        = pod_bacon_module_new();
	handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 3);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_bacon_module_event_kind(void)
{
	PodBaconModule *m;
	PodEventKind    kind;

	m    = pod_bacon_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL, non-empty string                   */
/* ------------------------------------------------------------------ */

static void
test_bacon_module_help_text(void)
{
	PodBaconModule *m;
	const gchar    *help;

	m    = pod_bacon_module_new();
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL, non-empty string         */
/* ------------------------------------------------------------------ */

static void
test_bacon_module_config_example(void)
{
	PodBaconModule *m;
	const gchar    *example;

	m       = pod_bacon_module_new();
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE (should succeed in normal build env)    */
/* ------------------------------------------------------------------ */

static void
test_bacon_module_activate(void)
{
	PodBaconModule *m;

	m = pod_bacon_module_new();

	g_assert_true(pod_module_activate(POD_MODULE(m)));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_bacon_module_unref(void)
{
	PodBaconModule *m;

	m = pod_bacon_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler logs a warning and returns FALSE              */
/* ------------------------------------------------------------------ */

static void
test_bacon_module_unknown_handler(void)
{
	PodBaconModule  *m;
	PodEventHandler *handler;
	GVariant        *result = NULL;
	gboolean         ret;

	m       = pod_bacon_module_new();
	handler = POD_EVENT_HANDLER(m);

	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*");
	ret = pod_event_handler_handle_event(handler, "nonexistent",
	                                     NULL, NULL, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent objects                    */
/* ------------------------------------------------------------------ */

static void
test_bacon_module_multiple_instances(void)
{
	PodBaconModule *m1;
	PodBaconModule *m2;

	m1 = pod_bacon_module_new();
	m2 = pod_bacon_module_new();
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_BACON_MODULE(m1));
	g_assert_true(POD_IS_BACON_MODULE(m2));

	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_bacon_module_parent_type(void)
{
	GType type;
	GType parent;

	type   = pod_bacon_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — run_file has path(required)                  */
/* ------------------------------------------------------------------ */

static void
test_bacon_module_handler_params_run_file(void)
{
	PodBaconModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n_params = 0;
	gboolean                   found_path = FALSE;
	guint                      i;

	m      = pod_bacon_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "run_file", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, >=, 1);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "path") == 0)
		{
			found_path = TRUE;
			g_assert_true(params[i].required);
		}
	}

	g_assert_true(found_path);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — run_fn has path(required), function(required)*/
/* ------------------------------------------------------------------ */

static void
test_bacon_module_handler_params_run_fn(void)
{
	PodBaconModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n_params = 0;
	gboolean                   found_path     = FALSE;
	gboolean                   found_function = FALSE;
	guint                      i;

	m      = pod_bacon_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "run_fn", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, >=, 2);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "path") == 0)
		{
			found_path = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "function") == 0)
		{
			found_function = TRUE;
			g_assert_true(params[i].required);
		}
	}

	g_assert_true(found_path);
	g_assert_true(found_function);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — run_inline has code(required)                */
/* ------------------------------------------------------------------ */

static void
test_bacon_module_handler_params_run_inline(void)
{
	PodBaconModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n_params = 0;
	gboolean                   found_code = FALSE;
	guint                      i;

	m      = pod_bacon_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "run_inline", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, >=, 1);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "code") == 0)
		{
			found_code = TRUE;
			g_assert_true(params[i].required);
		}
	}

	g_assert_true(found_code);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params — unknown handler yields NULL / count=0        */
/* ------------------------------------------------------------------ */

static void
test_bacon_module_handler_params_unknown(void)
{
	PodBaconModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n_params = 99;

	m      = pod_bacon_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "nonexistent_handler", &n_params);

	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: a script gets an event's text as it is                        */
/* ------------------------------------------------------------------ */

/*
 * Strings went through g_variant_print(), so one with an apostrophe came
 * with double quotes around it, and a newline, tab or backslash came as
 * the two characters that spell it (VENTURE #1019).  run_file and
 * run_inline each had their own copy; a positional param, the way a rule
 * passes one, reached neither.
 */
static void
test_bacon_module_strings_are_verbatim(void)
{
	static const gchar *const texts[] = {
		"plain",
		"it's broken\nsecond line",
		"'quoted'",
		"say \"it's\"",
		"tab\there, back\\slash",
		"caf\xc3\xa9",
		"",
	};
	g_autofree gchar *dir = g_dir_make_tmp("podomation-bacon-XXXXXX", NULL);
	g_autofree gchar *script = g_build_filename(dir, "script.bacon", NULL);
	g_autofree gchar *out = g_build_filename(dir, "out", NULL);
	g_autofree gchar *code = NULL;
	guint i;
	guint inline_code;

	code = g_strdup_printf(
		"printf '%%s|%%s|%%s' \"$POD_EVENT_DATA_TEXT\" \"$POD_PARAM_1\" "
		"\"$POD_EVENT_DATA_N\" > '%s'\n", out);
	g_assert_true(g_file_set_contents(script, code, -1, NULL));

	for (i = 0; i < G_N_ELEMENTS(texts); i++)
	{
		for (inline_code = 0; inline_code < 2; inline_code++)
		{
			g_autoptr(PodBaconModule) m = pod_bacon_module_new();
			g_autoptr(GVariant) event = NULL;
			g_autoptr(GVariant) params = NULL;
			g_autoptr(GVariant) result = NULL;
			g_autofree gchar *expect = NULL;
			g_autofree gchar *got = NULL;
			GVariantDict dict;

			g_variant_dict_init(&dict, NULL);
			g_variant_dict_insert(&dict, "text", "s", texts[i]);
			g_variant_dict_insert(&dict, "n", "i", 7);
			event = g_variant_ref_sink(g_variant_dict_end(&dict));
			params = g_variant_ref_sink(g_variant_new(
				"(ss)", inline_code ? code : script, texts[i]));

			g_assert_true(pod_event_handler_handle_event(
				POD_EVENT_HANDLER(m),
				inline_code ? "run_inline" : "run_file",
				event, params, &result));
			g_assert_true(g_file_get_contents(out, &got, NULL, NULL));
			expect = g_strdup_printf("%s|%s|7", texts[i], texts[i]);
			g_assert_cmpstr(got, ==, expect);
			g_unlink(out);
		}
	}

	g_unlink(script);
	g_rmdir(dir);
}

/* ------------------------------------------------------------------ */
/* Tests: what becomes of a script                                     */
/* ------------------------------------------------------------------ */

/* Runs @code as run_inline or, from a file, as run_file. */
static gboolean
run_code(PodBaconModule  *m,
         const gchar     *code,
         gboolean         from_file,
         GVariant       **result)
{
	g_autoptr(GVariant)  params = NULL;
	g_autofree gchar    *dir = NULL;
	g_autofree gchar    *script = NULL;
	gboolean             ok;

	if (from_file)
	{
		dir = g_dir_make_tmp("podomation-bacon-XXXXXX", NULL);
		script = g_build_filename(dir, "script.bacon", NULL);
		g_assert_true(g_file_set_contents(script, code, -1, NULL));
	}
	params = g_variant_ref_sink(g_variant_new("(ss)",
		from_file ? script : code, "it's"));
	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
		from_file ? "run_file" : "run_inline", NULL, params, result);
	if (*result != NULL)
		g_variant_ref_sink(*result);
	if (from_file)
	{
		g_unlink(script);
		g_rmdir(dir);
	}
	return ok;
}

/*
 * The shell had no builtins at all, what a script printed went to the
 * engine's output, and POD_* was not in the environment of its programs.
 */
static void
test_bacon_module_output(void)
{
	static const struct {
		const gchar *code;
		const gchar *std_out;
		const gchar *std_err;
	} scripts[] = {
		{ "echo a; /bin/echo b; echo c >&2", "a\nb\n", "c\n" },
		{ "cd /; pwd; export X=1; /bin/sh -c 'echo $X'", "/\n1\n", "" },
		{ "read x <<< hi; if [ \"$x\" = hi ]; then echo yes; fi", "yes\n", "" },
		{ "/bin/sh -c 'echo \"$POD_PARAM_1\"'", "it's\n", "" },
		{ "n=0\nwhile [ $n -lt 2 ]\ndo\n\techo $n | /bin/cat\n\tn=$((n + 1))\ndone", "0\n1\n", "" },
		{ "/bin/false\ntrue", "", "" },
	};
	g_autoptr(PodBaconModule)  m = pod_bacon_module_new();
	g_autofree gchar          *before = g_get_current_dir();
	g_autofree gchar          *after = NULL;
	guint                      i;

	for (i = 0; i < 2 * G_N_ELEMENTS(scripts); i++)
	{
		g_autoptr(GVariant)  result = NULL;
		const gchar         *text;
		gint                 exit_code = -1;

		g_assert_true(run_code(m, scripts[i / 2].code, i % 2, &result));
		g_assert_true(g_variant_lookup(result, "stdout", "&s", &text));
		g_assert_cmpstr(text, ==, scripts[i / 2].std_out);
		g_assert_true(g_variant_lookup(result, "stderr", "&s", &text));
		g_assert_cmpstr(text, ==, scripts[i / 2].std_err);
		g_assert_true(g_variant_lookup(result, "exit_code", "i", &exit_code));
		g_assert_cmpint(exit_code, ==, 0);
	}

	/* The script's own `cd` and `export` */
	after = g_get_current_dir();
	g_assert_cmpstr(after, ==, before);
	g_assert_null(g_getenv("X"));
}

/* A script that failed was a success, so no retry ever ran. */
static void
test_bacon_module_failure(void)
{
	static const gchar *const scripts[] = {
		"echo why >&2; exit 3",
		"echo why >&2\n/bin/sh -c 'exit 3'",
		"f() { return 3; }; echo why >&2; f",
	};
	g_autoptr(PodBaconModule) m = pod_bacon_module_new();
	guint                     i;

	for (i = 0; i < 2 * G_N_ELEMENTS(scripts); i++)
	{
		g_autoptr(GVariant) result = NULL;

		g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
		                      "*exited with code 3*why*");
		g_assert_false(run_code(m, scripts[i / 2], i % 2, &result));
		g_test_assert_expected_messages();
		g_assert_null(result);
	}
}

/* Nothing ended a script that did not end, and the engine waited for it. */
static void
test_bacon_module_script_is_bounded(void)
{
	static const gchar *const scripts[] = {
		"sleep 21",
		"while true; do :; done",
		"sleep 21 | cat",
		"x=$(sleep 21); echo \"$x\"",
		"sleep 21 & wait",
	};
	g_autoptr(PodConfig)      config = pod_config_new();
	g_autoptr(PodBaconModule) template = pod_bacon_module_new();
	g_autoptr(PodBaconModule) m = NULL;
	guint                     i;

	/* As libreclaw embeds the engine: nothing else bounds a handler. */
	pod_config_set_handler_timeout_seconds(config, 0);
	config->modules.process.timeout_seconds = 1;

	/* The engine configures the template; a rule has an instance. */
	pod_module_configure(POD_MODULE(template), config);
	m = POD_BACON_MODULE(pod_module_create_instance(POD_MODULE(template),
	                                                "new", NULL));

	for (i = 0; i < G_N_ELEMENTS(scripts); i++)
	{
		g_autoptr(GVariant) result = NULL;
		gint64              began = g_get_monotonic_time();

		g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
		                      "*exceeded its time budget*");
		g_assert_false(run_code(m, scripts[i], FALSE, &result));
		g_test_assert_expected_messages();
		g_assert_null(result);
		g_assert_cmpint(g_get_monotonic_time() - began, <,
		                15 * G_USEC_PER_SEC);
	}
}

/* And what it had started in the background went on after it was killed. */
static void
test_bacon_module_background_is_bounded(void)
{
	static const gchar *const scripts[] = {
		"/bin/sh -c 'echo $$ > \"$POD_TEST_PID\"; exec sleep 21' & wait",
		"/bin/sh -c 'echo $$ > \"$POD_TEST_PID\"; exec sleep 21' | /bin/cat & wait",
		"(/bin/sh -c 'echo $$ > \"$POD_TEST_PID\"; exec sleep 21'; true) & wait",
	};
	g_autoptr(PodConfig)      config = pod_config_new();
	g_autoptr(PodBaconModule) m = pod_bacon_module_new();
	g_autofree gchar         *dir = g_dir_make_tmp("podomation-bacon-XXXXXX", NULL);
	g_autofree gchar         *path = g_build_filename(dir, "pid", NULL);
	guint                     i;

	pod_config_set_handler_timeout_seconds(config, 0);
	config->modules.process.timeout_seconds = 1;
	pod_module_configure(POD_MODULE(m), config);
	g_setenv("POD_TEST_PID", path, TRUE);

	for (i = 0; i < G_N_ELEMENTS(scripts); i++)
	{
		g_autoptr(GVariant) result = NULL;
		g_autofree gchar   *text = NULL;
		guint               waits;
		pid_t               pid;

		g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
		                      "*exceeded its time budget*");
		g_assert_false(run_code(m, scripts[i], FALSE, &result));
		g_test_assert_expected_messages();

		g_assert_true(g_file_get_contents(path, &text, NULL, NULL));
		pid = (pid_t)g_ascii_strtoll(text, NULL, 10);
		g_assert_cmpint(pid, >, 1);
		/* It is dead; who inherits it has to reap it. */
		for (waits = 0; waits < 300 && kill(pid, 0) == 0; waits++)
			g_usleep(10000);
		g_assert_cmpint(kill(pid, 0), !=, 0);
		g_unlink(path);
	}
	g_unsetenv("POD_TEST_PID");
	g_rmdir(dir);
}

/* Without the program there is nothing to run a script with, and it says so. */
static void
test_bacon_module_no_program(void)
{
	g_autoptr(PodBaconModule)  m = pod_bacon_module_new();
	g_autoptr(GVariant)        result = NULL;
	g_autofree gchar          *program = bacon_shell_get_program();

	bacon_shell_set_program("/nonexistent/bacon");
	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
	                      "*`bacon` program*was not found*");
	g_assert_false(run_code(m, "true", FALSE, &result));
	g_test_assert_expected_messages();
	bacon_shell_set_program(program);
}

/*
 * Beside the modules, where make puts it: here the module is a part of the
 * test, so there is no file of its own to look beside.
 */
static void
name_program(void)
{
	g_autofree gchar *exe = g_file_read_link("/proc/self/exe", NULL);
	g_autofree gchar *tests = g_path_get_dirname(exe);
	g_autofree gchar *program = g_build_filename(tests, "..", "modules",
	                                             "bacon", NULL);

	bacon_shell_set_program(program);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);
	name_program();

	g_test_add_func("/bacon-module/type-registration",
	                test_bacon_module_type_registration);
	g_test_add_func("/bacon-module/type-macro",
	                test_bacon_module_type_macro);
	g_test_add_func("/bacon-module/register",
	                test_bacon_module_register);
	g_test_add_func("/bacon-module/get-name",
	                test_bacon_module_get_name);
	g_test_add_func("/bacon-module/get-description",
	                test_bacon_module_get_description);
	g_test_add_func("/bacon-module/supported-handlers",
	                test_bacon_module_supported_handlers);
	g_test_add_func("/bacon-module/handler-count",
	                test_bacon_module_handler_count);
	g_test_add_func("/bacon-module/event-kind",
	                test_bacon_module_event_kind);
	g_test_add_func("/bacon-module/help-text",
	                test_bacon_module_help_text);
	g_test_add_func("/bacon-module/config-example",
	                test_bacon_module_config_example);
	g_test_add_func("/bacon-module/activate",
	                test_bacon_module_activate);
	g_test_add_func("/bacon-module/unref",
	                test_bacon_module_unref);
	g_test_add_func("/bacon-module/unknown-handler",
	                test_bacon_module_unknown_handler);
	g_test_add_func("/bacon-module/multiple-instances",
	                test_bacon_module_multiple_instances);
	g_test_add_func("/bacon-module/parent-type",
	                test_bacon_module_parent_type);
	g_test_add_func("/bacon-module/handler-params-run-file",
	                test_bacon_module_handler_params_run_file);
	g_test_add_func("/bacon-module/handler-params-run-fn",
	                test_bacon_module_handler_params_run_fn);
	g_test_add_func("/bacon-module/handler-params-run-inline",
	                test_bacon_module_handler_params_run_inline);
	g_test_add_func("/bacon-module/handler-params-unknown",
	                test_bacon_module_handler_params_unknown);
	g_test_add_func("/bacon-module/strings-are-verbatim",
	                test_bacon_module_strings_are_verbatim);

	g_test_add_func("/bacon-module/output", test_bacon_module_output);
	g_test_add_func("/bacon-module/failure", test_bacon_module_failure);
	g_test_add_func("/bacon-module/script-is-bounded",
	                test_bacon_module_script_is_bounded);
	g_test_add_func("/bacon-module/background-is-bounded",
	                test_bacon_module_background_is_bounded);
	g_test_add_func("/bacon-module/no-program",
	                test_bacon_module_no_program);
	return g_test_run();
}
