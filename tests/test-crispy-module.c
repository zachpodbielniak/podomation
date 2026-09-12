/*
 * test-crispy-module.c - Unit tests for PodCrispyModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/crispy/pod-crispy-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_crispy_module_type_registration(void)
{
	GType type;

	type = pod_crispy_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodCrispyModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_IS_CRISPY_MODULE and interface type macros work           */
/* ------------------------------------------------------------------ */

static void
test_crispy_module_type_macro(void)
{
	PodCrispyModule *m;

	m = pod_crispy_module_new();
	g_assert_true(POD_IS_CRISPY_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_crispy_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_CRISPY_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "crispy"                                     */
/* ------------------------------------------------------------------ */

static void
test_crispy_module_get_name(void)
{
	PodCrispyModule *m;
	const gchar     *name;

	m    = pod_crispy_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "crispy");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL, non-empty string            */
/* ------------------------------------------------------------------ */

static void
test_crispy_module_get_description(void)
{
	PodCrispyModule *m;
	const gchar     *desc;

	m    = pod_crispy_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers enumerates all three expected handlers */
/* ------------------------------------------------------------------ */

static void
test_crispy_module_supported_handlers(void)
{
	PodCrispyModule    *m;
	const gchar *const *handlers;
	gboolean found_run_file   = FALSE;
	gboolean found_run_fn     = FALSE;
	gboolean found_run_inline = FALSE;
	guint i;

	m        = pod_crispy_module_new();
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
test_crispy_module_handler_count(void)
{
	PodCrispyModule    *m;
	const gchar *const *handlers;
	guint               count = 0;

	m        = pod_crispy_module_new();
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
test_crispy_module_event_kind(void)
{
	PodCrispyModule *m;
	PodEventKind     kind;

	m    = pod_crispy_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL, non-empty string                   */
/* ------------------------------------------------------------------ */

static void
test_crispy_module_help_text(void)
{
	PodCrispyModule *m;
	const gchar     *help;

	m    = pod_crispy_module_new();
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL, non-empty string         */
/* ------------------------------------------------------------------ */

static void
test_crispy_module_config_example(void)
{
	PodCrispyModule *m;
	const gchar     *example;

	m       = pod_crispy_module_new();
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE (should succeed in normal build env)    */
/* ------------------------------------------------------------------ */

static void
test_crispy_module_activate(void)
{
	PodCrispyModule *m;

	m = pod_crispy_module_new();

	g_assert_true(pod_module_activate(POD_MODULE(m)));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_crispy_module_unref(void)
{
	PodCrispyModule *m;

	m = pod_crispy_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler logs a warning and returns FALSE              */
/* ------------------------------------------------------------------ */

static void
test_crispy_module_unknown_handler(void)
{
	PodCrispyModule *m;
	PodEventHandler *handler;
	GVariant        *result = NULL;
	gboolean         ret;

	m       = pod_crispy_module_new();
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
test_crispy_module_multiple_instances(void)
{
	PodCrispyModule *m1;
	PodCrispyModule *m2;

	m1 = pod_crispy_module_new();
	m2 = pod_crispy_module_new();
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_CRISPY_MODULE(m1));
	g_assert_true(POD_IS_CRISPY_MODULE(m2));

	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_crispy_module_parent_type(void)
{
	GType type;
	GType parent;

	type   = pod_crispy_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params - run_file has path(required)                  */
/* ------------------------------------------------------------------ */

static void
test_crispy_module_handler_params_run_file(void)
{
	PodCrispyModule           *m;
	const PodHandlerParamInfo *params;
	guint                      n_params = 0;
	gboolean                   found_path = FALSE;
	guint                      i;

	m      = pod_crispy_module_new();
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
/* Test: handler params - run_fn has path(required), function(required)*/
/* ------------------------------------------------------------------ */

static void
test_crispy_module_handler_params_run_fn(void)
{
	PodCrispyModule           *m;
	const PodHandlerParamInfo *params;
	guint                      n_params = 0;
	gboolean                   found_path     = FALSE;
	gboolean                   found_function = FALSE;
	guint                      i;

	m      = pod_crispy_module_new();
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
/* Test: handler params - run_inline has code(required)                */
/* ------------------------------------------------------------------ */

static void
test_crispy_module_handler_params_run_inline(void)
{
	PodCrispyModule           *m;
	const PodHandlerParamInfo *params;
	guint                      n_params = 0;
	gboolean                   found_code = FALSE;
	guint                      i;

	m      = pod_crispy_module_new();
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
/* Test: handler params - unknown handler yields NULL / count=0        */
/* ------------------------------------------------------------------ */

static void
test_crispy_module_handler_params_unknown(void)
{
	PodCrispyModule           *m;
	const PodHandlerParamInfo *params;
	guint                      n_params = 99;

	m      = pod_crispy_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "nonexistent_handler", &n_params);

	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* Test: the default compiler flags actually carry libraries           */
/*                                                                     */
/* pod_crispy_default_cc_flags() asks pkg-config through g_spawn.      */
/* The version this replaced passed "... json-glib-1.0 2>/dev/null" to */
/* g_spawn_command_line_sync(), which does not run a shell: the        */
/* redirection arrived as a package name, pkg-config exited 1, and     */
/* every library flag was silently dropped -- so a user C script       */
/* failed at the compiler on a missing glib.h.                         */
/* ------------------------------------------------------------------ */

static void
test_crispy_default_cc_flags_include_libraries(void)
{
	gchar *pkgconfig;
	gchar *flags;

	pkgconfig = g_find_program_in_path("pkg-config");
	if (pkgconfig == NULL)
	{
		g_test_skip("pkg-config is not installed");
		return;
	}
	g_free(pkgconfig);

	flags = pod_crispy_default_cc_flags("/some/include");

	/* The include path and the export-dynamic flag are unconditional. */
	g_assert_nonnull(strstr(flags, "-I/some/include"));
	g_assert_nonnull(strstr(flags, "-Wl,--export-dynamic"));
	g_assert_nonnull(strstr(flags, "-lm"));

	/* These only appear if pkg-config's answer was used. */
	g_assert_nonnull(strstr(flags, "-lglib-2.0"));
	g_assert_nonnull(strstr(flags, "-lgobject-2.0"));

	/* And the redirection must not have become a package name. */
	g_assert_null(strstr(flags, "2>/dev/null"));

	g_free(flags);
}

/*
 * A NULL include path must not put "-I(null)" on the command line.
 */
static void
test_crispy_default_cc_flags_null_include(void)
{
	gchar *flags;

	flags = pod_crispy_default_cc_flags(NULL);

	g_assert_null(strstr(flags, "-I("));
	g_assert_nonnull(strstr(flags, "-Wl,--export-dynamic"));

	g_free(flags);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/crispy-module/type-registration",
	                test_crispy_module_type_registration);
	g_test_add_func("/crispy-module/type-macro",
	                test_crispy_module_type_macro);
	g_test_add_func("/crispy-module/register",
	                test_crispy_module_register);
	g_test_add_func("/crispy-module/get-name",
	                test_crispy_module_get_name);
	g_test_add_func("/crispy-module/get-description",
	                test_crispy_module_get_description);
	g_test_add_func("/crispy-module/supported-handlers",
	                test_crispy_module_supported_handlers);
	g_test_add_func("/crispy-module/handler-count",
	                test_crispy_module_handler_count);
	g_test_add_func("/crispy-module/event-kind",
	                test_crispy_module_event_kind);
	g_test_add_func("/crispy-module/help-text",
	                test_crispy_module_help_text);
	g_test_add_func("/crispy-module/config-example",
	                test_crispy_module_config_example);
	g_test_add_func("/crispy-module/activate",
	                test_crispy_module_activate);
	g_test_add_func("/crispy-module/unref",
	                test_crispy_module_unref);
	g_test_add_func("/crispy-module/unknown-handler",
	                test_crispy_module_unknown_handler);
	g_test_add_func("/crispy-module/multiple-instances",
	                test_crispy_module_multiple_instances);
	g_test_add_func("/crispy-module/parent-type",
	                test_crispy_module_parent_type);
	g_test_add_func("/crispy-module/handler-params-run-file",
	                test_crispy_module_handler_params_run_file);
	g_test_add_func("/crispy-module/handler-params-run-fn",
	                test_crispy_module_handler_params_run_fn);
	g_test_add_func("/crispy-module/handler-params-run-inline",
	                test_crispy_module_handler_params_run_inline);
	g_test_add_func("/crispy-module/handler-params-unknown",
	                test_crispy_module_handler_params_unknown);
	g_test_add_func("/crispy-module/default-cc-flags-include-libraries",
	                test_crispy_default_cc_flags_include_libraries);
	g_test_add_func("/crispy-module/default-cc-flags-null-include",
	                test_crispy_default_cc_flags_null_include);

	return g_test_run();
}
