/*
 * test-distrobox-module.c - Unit tests for PodDistroboxModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <glib/gstdio.h>
#include <signal.h>
#include <string.h>
#include <sys/types.h>

/*
 * Included directly so the test is one translation unit, and so the
 * module's static helpers are reachable for white-box testing. That
 * matters more here than usual: parse_list_names() and param_string()
 * are where this module can be wrong without distrobox installed, and
 * they are the two things a machine without it can still check.
 */
#include "../modules/distrobox/pod-distrobox-module.c"

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

static guint
strv_count(const gchar *const *arr)
{
    guint i = 0;

    while (arr != NULL && arr[i] != NULL)
        i++;

    return i;
}

static GVariant *
tuple_of(const gchar *first, ...)
{
    GVariantBuilder  b;
    va_list          args;
    const gchar     *value;

    g_variant_builder_init(&b, G_VARIANT_TYPE_TUPLE);

    va_start(args, first);

    for (value = first; value != NULL; value = va_arg(args, const gchar *))
        g_variant_builder_add(&b, "s", value);

    va_end(args);

    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ------------------------------------------------------------------ */
/* Registration and role                                              */
/* ------------------------------------------------------------------ */

static void
test_module_registers(void)
{
    GType type = pod_module_register();

    g_assert_true(type == POD_TYPE_DISTROBOX_MODULE);
    g_assert_true(g_type_is_a(type, POD_TYPE_MODULE));
}

/*
 * A handler and deliberately not a source.
 *
 * A distrobox container is an ordinary podman container, so the
 * `container` module already emits its lifecycle events; a second
 * source for the same container would be two answers to when it
 * started.
 */
static void
test_the_module_is_a_handler_and_not_a_source(void)
{
    g_autoptr(PodDistroboxModule) module =
        g_object_new(POD_TYPE_DISTROBOX_MODULE, NULL);

    g_assert_true(POD_IS_EVENT_HANDLER(module));
    g_assert_false(POD_IS_EVENT_SOURCE(module));
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(module)), ==, "distrobox");
}

/*
 * PodModule::activate refuses by default, which is right for a module
 * that has to open something and wrong for one that shells out per
 * call. Without the override every pod using it would load and then
 * fail to activate, with one line in the log and nothing ever
 * dispatched.
 */
static void
test_the_module_activates(void)
{
    g_autoptr(PodDistroboxModule) module =
        g_object_new(POD_TYPE_DISTROBOX_MODULE, NULL);

    g_assert_true(pod_module_activate(POD_MODULE(module)));
    pod_module_deactivate(POD_MODULE(module));
}

/* ------------------------------------------------------------------ */
/* Introspection                                                      */
/* ------------------------------------------------------------------ */

static void
test_the_handlers_are_introspectable(void)
{
    g_autoptr(PodDistroboxModule) module =
        g_object_new(POD_TYPE_DISTROBOX_MODULE, NULL);
    const gchar *const *handlers;
    static const gchar *const expected[] = {
        "create", "start", "stop", "remove", "exec", "list", "exists", NULL
    };
    guint i;

    handlers = pod_event_handler_get_supported_handlers(
        POD_EVENT_HANDLER(module));

    g_assert_nonnull(handlers);
    g_assert_cmpuint(strv_count(handlers), ==, strv_count(expected));

    for (i = 0; expected[i] != NULL; i++)
        g_assert_true(g_strv_contains(handlers, expected[i]));
}

/*
 * Every declared handler describes its own parameters and its own
 * return fields.
 *
 * This is what the LSP and `help-module` are built from, so a handler
 * added without them is one that completes to nothing and documents
 * itself as taking no arguments -- which reads as a handler that takes
 * none.
 */
static void
test_every_handler_describes_itself(void)
{
    g_autoptr(PodDistroboxModule) module =
        g_object_new(POD_TYPE_DISTROBOX_MODULE, NULL);
    const gchar *const *handlers;
    guint i;

    handlers = pod_event_handler_get_supported_handlers(
        POD_EVENT_HANDLER(module));

    for (i = 0; handlers[i] != NULL; i++)
    {
        const PodHandlerReturnInfo *returns;
        guint n_returns = 0;

        returns = pod_event_handler_get_handler_return_fields(
            POD_EVENT_HANDLER(module), handlers[i], &n_returns);

        g_assert_nonnull(returns);
        g_assert_cmpuint(n_returns, >=, 3);

        /* Every action reports the command it ran. */
        g_assert_cmpstr(returns[0].name, ==, "stdout");
        g_assert_cmpstr(returns[1].name, ==, "stderr");
        g_assert_cmpstr(returns[2].name, ==, "exit_code");

        /* list() takes none; everything else names a box. */
        if (g_strcmp0(handlers[i], "list") != 0)
        {
            const PodHandlerParamInfo *params;
            guint n_params = 0;

            params = pod_event_handler_get_handler_params(
                POD_EVENT_HANDLER(module), handlers[i], &n_params);

            g_assert_nonnull(params);
            g_assert_cmpuint(n_params, >=, 1);
            g_assert_cmpstr(params[0].name, ==, "name");
            g_assert_true(params[0].required);
        }
    }
}

/*
 * `home` is a named parameter rather than something to be remembered as
 * a flag, because leaving it unset is what hands the box the operator's
 * real home directory. A caller reading the parameter list should meet
 * that decision rather than have to know about it.
 */
static void
test_create_names_the_home_it_would_otherwise_share(void)
{
    g_autoptr(PodDistroboxModule) module =
        g_object_new(POD_TYPE_DISTROBOX_MODULE, NULL);
    const PodHandlerParamInfo *params;
    guint n_params = 0;
    guint i;
    gboolean found = FALSE;

    params = pod_event_handler_get_handler_params(
        POD_EVENT_HANDLER(module), "create", &n_params);

    for (i = 0; i < n_params; i++)
    {
        if (g_strcmp0(params[i].name, "home") != 0)
            continue;

        found = TRUE;
        g_assert_false(params[i].required);
        g_assert_nonnull(strstr(params[i].description, "real home"));
    }

    g_assert_true(found);
}

static void
test_the_help_has_every_section(void)
{
    g_autoptr(PodDistroboxModule) module =
        g_object_new(POD_TYPE_DISTROBOX_MODULE, NULL);
    const gchar *help = pod_module_get_help(POD_MODULE(module));
    static const gchar *const sections[] = {
        "CONFIG", "CONSTRUCTOR", "EVENTS (source)", "HANDLERS",
        "EXAMPLES", "NOTES", NULL
    };
    guint i;

    g_assert_nonnull(help);

    for (i = 0; sections[i] != NULL; i++)
        g_assert_nonnull(strstr(help, sections[i]));

    g_assert_nonnull(pod_module_get_config_example(POD_MODULE(module)));
}

/* ------------------------------------------------------------------ */
/* Dispatch                                                           */
/* ------------------------------------------------------------------ */

static void
test_an_unknown_action_is_refused(void)
{
    g_autoptr(PodDistroboxModule) module =
        g_object_new(POD_TYPE_DISTROBOX_MODULE, NULL);
    GVariant *result = (GVariant *)0x1;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*unsupported event*");

    g_assert_false(pod_event_handler_handle_event(
        POD_EVENT_HANDLER(module), "enter", NULL, NULL, &result));
    g_assert_null(result);

    g_test_assert_expected_messages();
}

/*
 * Every action but list() names a box, and the check happens before
 * anything is spawned.
 *
 * Getting this wrong is not a no-op: distrobox with no --name operates
 * on a box actually called "my-distrobox", so a missing name would
 * quietly manage somebody else's container rather than fail.
 */
static void
test_an_action_without_a_name_is_refused_before_spawning(void)
{
    g_autoptr(PodDistroboxModule) module =
        g_object_new(POD_TYPE_DISTROBOX_MODULE, NULL);
    static const gchar *const actions[] = {
        "create", "start", "stop", "remove", "exec", "exists", NULL
    };
    guint i;

    /*
     * `distrobox list` runs podman, so this needs infrastructure and
     * belongs behind the gate.  Finding the binary on PATH is not the
     * same question: distrobox is a shell script, so it is present on
     * plenty of machines where podman cannot reach a container store --
     * the suite then failed here with no hint that a container runtime
     * was the missing piece.  Checked before the PATH lookup, so an
     * ungated run skips for the reason that is actually true.
     */
    if (g_getenv("POD_TEST_INTEGRATION") == NULL)
    {
        g_test_skip("needs podman; set POD_TEST_INTEGRATION=1");
        return;
    }

    {
        /* transfer full, so it has to be held to be freed. */
        g_autofree gchar *found = g_find_program_in_path("distrobox");

        if (found == NULL)
        {
            g_test_skip("distrobox is not installed");
            return;
        }
    }

    for (i = 0; actions[i] != NULL; i++)
    {
        g_autoptr(GVariant) params = tuple_of("", NULL);
        GVariant *result = (GVariant *)0x1;

        g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                              "*needs the name of a box*");

        g_assert_false(pod_event_handler_handle_event(
            POD_EVENT_HANDLER(module), actions[i], NULL, params, &result));
        g_assert_null(result);

        g_test_assert_expected_messages();
    }
}

static void
test_exec_without_a_command_is_refused(void)
{
    g_autoptr(PodDistroboxModule) module =
        g_object_new(POD_TYPE_DISTROBOX_MODULE, NULL);
    g_autoptr(GVariant) params = tuple_of("builder", "", NULL);
    GVariant *result = (GVariant *)0x1;

    /*
     * `distrobox list` runs podman, so this needs infrastructure and
     * belongs behind the gate.  Finding the binary on PATH is not the
     * same question: distrobox is a shell script, so it is present on
     * plenty of machines where podman cannot reach a container store --
     * the suite then failed here with no hint that a container runtime
     * was the missing piece.  Checked before the PATH lookup, so an
     * ungated run skips for the reason that is actually true.
     */
    if (g_getenv("POD_TEST_INTEGRATION") == NULL)
    {
        g_test_skip("needs podman; set POD_TEST_INTEGRATION=1");
        return;
    }

    {
        /* transfer full, so it has to be held to be freed. */
        g_autofree gchar *found = g_find_program_in_path("distrobox");

        if (found == NULL)
        {
            g_test_skip("distrobox is not installed");
            return;
        }
    }

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*exec needs a command*");

    g_assert_false(pod_event_handler_handle_event(
        POD_EVENT_HANDLER(module), "exec", NULL, params, &result));
    g_assert_null(result);

    g_test_assert_expected_messages();
}

/* ------------------------------------------------------------------ */
/* The pure helpers                                                   */
/* ------------------------------------------------------------------ */

/*
 * An omitted optional parameter arrives as "" rather than absent,
 * because a handler's arguments are a positional tuple padded to the
 * declared width. Storing that as a value would hand distrobox an empty
 * --image or an empty --home, neither of which means "use the default".
 */
static void
test_an_omitted_parameter_is_not_an_empty_value(void)
{
    g_autoptr(GVariant) params = tuple_of("builder", "", "/var/boxes", NULL);

    g_assert_cmpstr(param_string(params, 0, "name"), ==, "builder");
    g_assert_null(param_string(params, 1, "image"));
    g_assert_cmpstr(param_string(params, 2, "home"), ==, "/var/boxes");

    /* Past the end, and a tuple that is not there at all. */
    g_assert_null(param_string(params, 3, "packages"));
    g_assert_null(param_string(NULL, 0, "name"));
}

/*
 * The other shape the same arguments arrive in.
 *
 * A C caller passes an a{sv} keyed by the declared parameter names, and
 * this module read only the positional tuple -- so every argument from
 * such a caller was dropped and each action refused for a missing
 * required parameter.  Nothing about that refusal mentions marshalling,
 * so it reads as a caller that forgot an argument rather than as a
 * module that never looked, and clawtilla's whole distrobox computer
 * backend was unreachable behind it.
 *
 * Asserted for both shapes in one test, because the bug was the two
 * disagreeing and either alone would pass while the other was broken.
 */
static void
test_arguments_arrive_as_a_dictionary_too(void)
{
    GVariantBuilder b;
    g_autoptr(GVariant) dict = NULL;
    g_autoptr(GVariant) tuple = tuple_of("builder", "fedora:44", NULL);

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "name",
                          g_variant_new_string("builder"));
    g_variant_builder_add(&b, "{sv}", "image",
                          g_variant_new_string("fedora:44"));
    g_variant_builder_add(&b, "{sv}", "home", g_variant_new_string(""));
    dict = g_variant_ref_sink(g_variant_builder_end(&b));

    g_assert_cmpstr(param_string(dict, 0, "name"), ==, "builder");
    g_assert_cmpstr(param_string(dict, 1, "image"), ==, "fedora:44");

    /* Empty still means absent, exactly as in a tuple. */
    g_assert_null(param_string(dict, 2, "home"));

    /* And a key nobody supplied. */
    g_assert_null(param_string(dict, 3, "packages"));

    /*
     * The positional form in the same run.  Without it this test would
     * pass in a build that had swapped one marshalling for the other
     * rather than accepting both -- which is the bug over again, facing
     * the DSL instead of C.
     */
    g_assert_cmpstr(param_string(tuple, 0, "name"), ==, "builder");
    g_assert_cmpstr(param_string(tuple, 1, "image"), ==, "fedora:44");
}

/*
 * The listing's names, from the real shape of `distrobox list`.
 *
 * The header names no box, and a name is the second pipe-separated
 * field with its padding stripped -- so a parser that took the first
 * field would return container ids and one that forgot to strip would
 * return names nothing can match.
 */
static void
test_the_listing_yields_names(void)
{
    static const gchar *listing =
        "ID           | NAME                 | STATUS             | IMAGE\n"
        "75dd5ae1a778 | util                 | Up 2 days          | quay.io/x:41\n"
        "6f2e356bcbf8 | dev                  | Up 2 days          | quay.io/x:41\n"
        "09ebdd39478c | whisper              | Exited (143) 2 days ago | quay.io/x:42\n";
    g_autoptr(GVariant) names = g_variant_ref_sink(parse_list_names(listing));
    g_autofree const gchar **got = g_variant_get_strv(names, NULL);

    g_assert_cmpuint(g_variant_n_children(names), ==, 3);
    g_assert_cmpstr(got[0], ==, "util");
    g_assert_cmpstr(got[1], ==, "dev");
    g_assert_cmpstr(got[2], ==, "whisper");
}

/*
 * An empty machine has no boxes rather than one blank one, and a
 * header-only listing is the ordinary way that looks.
 */
static void
test_an_empty_listing_yields_nothing(void)
{
    g_autoptr(GVariant) header_only = g_variant_ref_sink(parse_list_names(
        "ID           | NAME                 | STATUS             | IMAGE\n"));
    g_autoptr(GVariant) empty = g_variant_ref_sink(parse_list_names(""));
    g_autoptr(GVariant) nothing = g_variant_ref_sink(parse_list_names(NULL));

    g_assert_cmpuint(g_variant_n_children(header_only), ==, 0);
    g_assert_cmpuint(g_variant_n_children(empty), ==, 0);
    g_assert_cmpuint(g_variant_n_children(nothing), ==, 0);
}

/*
 * A list-valued parameter becomes one flag per item, so three packages
 * are three --additional-packages rather than one flag holding a
 * sentence. Quoting survives, because a volume path can contain a
 * space and splitting it would produce two mounts that both fail.
 */
static void
test_a_list_parameter_becomes_one_flag_each(void)
{
    g_autoptr(GPtrArray) argv = g_ptr_array_new_with_free_func(g_free);

    append_split(argv, "--additional-packages", "gcc make git");

    g_assert_cmpuint(argv->len, ==, 6);
    g_assert_cmpstr(g_ptr_array_index(argv, 0), ==, "--additional-packages");
    g_assert_cmpstr(g_ptr_array_index(argv, 1), ==, "gcc");
    g_assert_cmpstr(g_ptr_array_index(argv, 4), ==, "--additional-packages");
    g_assert_cmpstr(g_ptr_array_index(argv, 5), ==, "git");

    append_split(argv, "--volume", "\"/a path\":/mnt");
    g_assert_cmpuint(argv->len, ==, 8);
    g_assert_cmpstr(g_ptr_array_index(argv, 7), ==, "/a path:/mnt");

    /* Nothing at all, which is what an omitted parameter resolves to. */
    append_split(argv, "--volume", NULL);
    g_assert_cmpuint(argv->len, ==, 8);
}

/* ------------------------------------------------------------------ */
/* The command line each action becomes                               */
/* ------------------------------------------------------------------ */

/*
 * Joins an argv for assertion, so a test reads as the command line it
 * is checking rather than as a dozen index comparisons.
 */
static gchar *
argv_line(const gchar *action, GVariant *params)
{
    GPtrArray *argv = pod_distrobox_build_argv("distrobox", action, params);
    GString   *out;
    guint      i;

    if (argv == NULL)
        return NULL;

    out = g_string_new(NULL);

    for (i = 0; i < argv->len; i++)
    {
        if (i > 0)
            g_string_append_c(out, ' ');

        g_string_append(out, g_ptr_array_index(argv, i));
    }

    g_ptr_array_unref(argv);

    return g_string_free(out, FALSE);
}

/*
 * And it reaches the command line, not merely the accessor.
 *
 * param_string() is white-box; build_argv() is what the handler
 * actually runs.  A fix to the first that never reached the second
 * would leave the backend just as broken and this file just as green.
 */
static void
test_a_dictionary_builds_the_same_command_line(void)
{
    GVariantBuilder b;
    g_autoptr(GVariant) dict = NULL;
    g_autoptr(GVariant) tuple = tuple_of("builder", "uname -a", NULL);
    g_autofree gchar *from_dict = NULL;
    g_autofree gchar *from_tuple = NULL;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "name",
                          g_variant_new_string("builder"));
    g_variant_builder_add(&b, "{sv}", "command",
                          g_variant_new_string("uname -a"));
    dict = g_variant_ref_sink(g_variant_builder_end(&b));

    from_dict = argv_line("exec", dict);
    from_tuple = argv_line("exec", tuple);

    g_assert_nonnull(from_dict);
    g_assert_cmpstr(from_dict, ==, from_tuple);
    g_assert_nonnull(strstr(from_dict, "builder"));
    g_assert_nonnull(strstr(from_dict, "uname -a"));
}

/*
 * The one flag that decides what a box can reach.
 *
 * Without --home distrobox mounts the invoking user's real home, so
 * whether this argument is present is the difference between a box with
 * a home of its own and one holding somebody's ssh keys. Nothing after
 * creation can tell the two apart except this command line, which is
 * why it is asserted rather than inferred from a successful run.
 */
static void
test_create_passes_home_only_when_it_is_given(void)
{
    g_autoptr(GVariant) with_home =
        tuple_of("builder", "", "/var/lib/boxes/builder", "", "", "", "",
                 NULL);
    g_autoptr(GVariant) without =
        tuple_of("builder", "", "", "", "", "", "", NULL);
    g_autofree gchar *given = argv_line("create", with_home);
    g_autofree gchar *omitted = argv_line("create", without);

    g_assert_nonnull(strstr(given, "--home /var/lib/boxes/builder"));

    /*
     * And absent entirely when omitted -- not "--home" with an empty
     * value, which distrobox would take as a home directory called "".
     */
    g_assert_null(strstr(omitted, "--home"));
}

/*
 * create's whole command line, in the shape distrobox expects.
 *
 * --yes because there is nobody to answer a prompt, and each list-valued
 * parameter as one flag per item: three packages are three
 * --additional-packages, not one flag holding a sentence.
 */
static void
test_create_builds_the_command_line(void)
{
    g_autoptr(GVariant) params =
        tuple_of("builder", "quay.io/fedora:44", "/var/boxes/builder",
                 "gcc make", "/src:/src:ro", "--network host", "true",
                 NULL);
    g_autofree gchar *line = argv_line("create", params);

    g_assert_nonnull(strstr(line, "distrobox create --yes --name builder"));
    g_assert_nonnull(strstr(line, "--image quay.io/fedora:44"));
    g_assert_nonnull(strstr(line, "--home /var/boxes/builder"));
    g_assert_nonnull(strstr(line,
        "--additional-packages gcc --additional-packages make"));
    g_assert_nonnull(strstr(line, "--volume /src:/src:ro"));
    g_assert_nonnull(strstr(line,
        "--additional-flags --network --additional-flags host"));
    g_assert_nonnull(strstr(line, "--init"));
}

/*
 * init is opt-in, and only the exact string "true" turns it on.
 *
 * The parameter arrives as text from the DSL, so anything else is a
 * caller who meant something else -- and a box that quietly ran systemd
 * because somebody wrote "yes" would be slower to start for a reason
 * they never asked for.
 */
static void
test_init_is_off_unless_asked_for_exactly(void)
{
    static const gchar *const values[] = { "", "false", "yes", "1", NULL };
    guint i;

    for (i = 0; values[i] != NULL; i++)
    {
        g_autoptr(GVariant) params =
            tuple_of("builder", "", "", "", "", "", values[i], NULL);
        g_autofree gchar *line = argv_line("create", params);

        g_assert_null(strstr(line, "--init"));
    }

    {
        g_autoptr(GVariant) params =
            tuple_of("builder", "", "", "", "", "", "true", NULL);
        g_autofree gchar *line = argv_line("create", params);

        g_assert_nonnull(strstr(line, "--init"));
    }
}

/*
 * exec goes through the guest's shell, and start has no verb of its own.
 *
 * The shell is deliberate: a caller wanting argv semantics quotes each
 * argument before joining, which is what clawtilla's backends do, and a
 * caller wanting `cd x && make` gets one. --no-tty because there is no
 * terminal on the other end of an automation.
 */
static void
test_exec_and_start_enter_the_box(void)
{
    g_autoptr(GVariant) exec_params =
        tuple_of("builder", "cd /src && make", NULL);
    g_autoptr(GVariant) name_only = tuple_of("builder", NULL);
    g_autofree gchar *exec_line = argv_line("exec", exec_params);
    g_autofree gchar *start_line = argv_line("start", name_only);
    g_autofree gchar *stop_line = argv_line("stop", name_only);
    g_autofree gchar *remove_line = argv_line("remove", name_only);

    g_assert_cmpstr(exec_line, ==,
        "distrobox enter --no-tty builder -- sh -c cd /src && make");

    /* distrobox brings a box up by entering it; there is no `start`. */
    g_assert_cmpstr(start_line, ==,
        "distrobox enter --no-tty builder -- true");

    /* --yes and --force, because nobody is there to confirm. */
    g_assert_cmpstr(stop_line, ==, "distrobox stop --yes builder");
    g_assert_cmpstr(remove_line, ==, "distrobox rm --force builder");
}

/*
 * list takes no box, and exists asks the same question of the same
 * command -- the difference is entirely in reading the answer.
 */
static void
test_list_and_exists_run_the_same_command(void)
{
    g_autoptr(GVariant) name_only = tuple_of("builder", NULL);
    g_autofree gchar *list_line = argv_line("list", NULL);
    g_autofree gchar *exists_line = argv_line("exists", name_only);

    g_assert_cmpstr(list_line, ==, "distrobox list --no-color");
    g_assert_cmpstr(exists_line, ==, "distrobox list --no-color");
}

/*
 * An action with no box builds no command line at all.
 *
 * Checked here rather than only through handle_event, because this is
 * the point at which nothing has been spawned yet -- and distrobox with
 * no --name operates on a box actually called "my-distrobox", so
 * building the argv anyway would manage somebody else's container.
 */
static void
test_an_action_without_a_name_builds_nothing(void)
{
    static const gchar *const actions[] = {
        "create", "start", "stop", "remove", "exec", "exists", NULL
    };
    guint i;

    for (i = 0; actions[i] != NULL; i++)
    {
        g_autoptr(GVariant) params = tuple_of("", "", NULL);

        g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                              "*needs the name of a box*");
        g_assert_null(argv_line(actions[i], params));
        g_test_assert_expected_messages();
    }

    /* list is the exception: it names no box by design. */
    {
        g_autofree gchar *line = argv_line("list", NULL);

        g_assert_nonnull(line);
    }
}

/* ------------------------------------------------------------------ */
/* A bounded exec leaves nothing running (VENTURE #725)               */
/*                                                                     */
/* Against a fake distrobox: a script on PATH that starts two sleeps   */
/* in the background and waits on them, so it overruns any deadline    */
/* and its descendants hold its stdout -- the shape of a real          */
/* `distrobox enter` driving podman. No podman, no box, no network.    */
/* ------------------------------------------------------------------ */

/* The fake writes one pid per file, so the test can find all three. */
static const gchar *const fake_pid_names[] = {
    "child", "background", "waited", NULL
};

typedef struct
{
    PodDistroboxModule *module;
    GVariant           *params;
    GVariant           *result;
    gboolean            ok;
    gboolean            done;
    GMutex              lock;
    GCond               cond;
} ExecRun;

static gpointer
exec_run_thread(gpointer data)
{
    ExecRun  *run = data;
    GVariant *result = NULL;
    gboolean  ok;

    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(run->module),
                                        "exec", NULL, run->params, &result);

    g_mutex_lock(&run->lock);
    run->ok = ok;
    run->result = result;
    run->done = TRUE;
    g_cond_signal(&run->cond);
    g_mutex_unlock(&run->lock);

    return NULL;
}

/* Live and not a zombie; kill(pid, 0) succeeds on a zombie. */
static gboolean
pid_is_alive(pid_t pid)
{
    g_autofree gchar *path = NULL;
    g_autofree gchar *stat = NULL;
    const gchar      *close_paren;

    path = g_strdup_printf("/proc/%d/stat", (gint)pid);

    if (!g_file_get_contents(path, &stat, NULL, NULL))
        return FALSE;

    close_paren = strrchr(stat, ')');

    if (close_paren == NULL || close_paren[1] == '\0')
        return FALSE;

    return close_paren[2] != 'Z' && close_paren[2] != 'X';
}

static pid_t
read_fake_pid(const gchar *dir, const gchar *name)
{
    g_autofree gchar *path = g_build_filename(dir, name, NULL);
    g_autofree gchar *text = NULL;

    if (!g_file_get_contents(path, &text, NULL, NULL))
        return 0;

    return (pid_t)g_ascii_strtoll(text, NULL, 10);
}

static void
test_a_timed_out_exec_leaves_nothing_running(void)
{
    g_autofree gchar *dir = NULL;
    g_autofree gchar *fake = NULL;
    g_autofree gchar *script = NULL;
    g_autofree gchar *old_path = NULL;
    g_autofree gchar *new_path = NULL;
    g_autoptr(GVariant) result = NULL;
    ExecRun   run;
    GThread  *thread;
    gint64    start;
    gint64    elapsed_ms;
    gint64    watchdog;
    gboolean  returned;
    gboolean  all_gone = TRUE;
    pid_t     pids[3];
    guint     i;

    dir = g_dir_make_tmp("pod-fake-distrobox-XXXXXX", NULL);
    g_assert_nonnull(dir);

    /*
     * Every pid is written before anything sleeps, so a pid file that is
     * missing at the end means the script never ran, not that it ran
     * late.  `wait` keeps the script itself alive past the deadline as
     * well as its children.
     */
    script = g_strdup_printf("#!/bin/sh\n"
                             "echo $$ > '%s/child'\n"
                             "sleep 3600 &\n"
                             "echo $! > '%s/background'\n"
                             "sleep 3600 &\n"
                             "echo $! > '%s/waited'\n"
                             "wait\n",
                             dir, dir, dir);
    fake = g_build_filename(dir, "distrobox", NULL);
    g_assert_true(g_file_set_contents(fake, script, -1, NULL));
    g_assert_cmpint(g_chmod(fake, 0755), ==, 0);

    old_path = g_strdup(g_getenv("PATH"));
    new_path = g_strdup_printf("%s:%s", dir,
                               old_path != NULL ? old_path : "/usr/bin:/bin");
    g_setenv("PATH", new_path, TRUE);

    run.module = g_object_new(POD_TYPE_DISTROBOX_MODULE, NULL);
    run.params = tuple_of("box", "true", "1", NULL);
    run.result = NULL;
    run.ok = TRUE;
    run.done = FALSE;
    g_mutex_init(&run.lock);
    g_cond_init(&run.cond);

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*exec failed*time budget*");

    /*
     * On a thread, with a watchdog: without the deadline this call never
     * returns, and a test that hangs is worse than one that fails.
     */
    start = g_get_monotonic_time();
    thread = g_thread_new("fake-distrobox-exec", exec_run_thread, &run);

    watchdog = start + 20 * G_TIME_SPAN_SECOND;
    g_mutex_lock(&run.lock);
    while (!run.done)
    {
        if (!g_cond_wait_until(&run.cond, &run.lock, watchdog))
            break;
    }
    returned = run.done;
    g_mutex_unlock(&run.lock);
    elapsed_ms = (g_get_monotonic_time() - start) / 1000;

    for (i = 0; fake_pid_names[i] != NULL; i++)
        pids[i] = read_fake_pid(dir, fake_pid_names[i]);

    /*
     * Give an adopter a moment to reap what the deadline killed, then
     * kill whatever is still there ourselves -- before any assertion,
     * because a failed one aborts and would leave a sleep running for an
     * hour.  Once they are dead the stuck call (the unfixed module)
     * returns and the thread can be joined.
     */
    for (i = 0; fake_pid_names[i] != NULL; i++)
    {
        gint64 settle = g_get_monotonic_time() + 3 * G_TIME_SPAN_SECOND;

        if (pids[i] <= 0)
            continue;

        while (pid_is_alive(pids[i]) && g_get_monotonic_time() < settle)
            g_usleep(20 * 1000);

        if (pid_is_alive(pids[i]))
        {
            all_gone = FALSE;
            kill(pids[i], SIGKILL);
        }
    }

    g_thread_join(thread);

    if (old_path != NULL)
        g_setenv("PATH", old_path, TRUE);
    else
        g_unsetenv("PATH");

    for (i = 0; fake_pid_names[i] != NULL; i++)
    {
        g_autofree gchar *path = g_build_filename(dir, fake_pid_names[i],
                                                  NULL);

        g_unlink(path);
    }
    g_unlink(fake);
    g_rmdir(dir);

    result = run.result;
    g_variant_unref(run.params);
    g_object_unref(run.module);
    g_mutex_clear(&run.lock);
    g_cond_clear(&run.cond);

    /* Returned at its deadline, not at the watchdog's. */
    g_assert_true(returned);
    g_assert_cmpint(elapsed_ms, <, 10000);
    g_test_assert_expected_messages();

    /* And left nothing behind: the script, and both of its children. */
    for (i = 0; fake_pid_names[i] != NULL; i++)
        g_assert_cmpint(pids[i], >, 0);
    g_assert_true(all_gone);

    /* Reported as an overrun, not as a command that ran and failed. */
    g_assert_false(run.ok);
    g_assert_nonnull(result);
    {
        const gchar *timed_out = NULL;
        gint32       exit_code = 0;

        g_assert_true(g_variant_lookup(result, "timed_out", "&s",
                                       &timed_out));
        g_assert_cmpstr(timed_out, ==, "true");
        g_assert_true(g_variant_lookup(result, "exit_code", "i",
                                       &exit_code));
        g_assert_cmpint(exit_code, ==, -1);
    }
}

/*
 * A timeout that is not a number is refused before anything runs, not
 * read as 0 -- which would be "wait for ever", the very thing a caller
 * passing one is trying to rule out.
 */
static void
test_a_malformed_timeout_is_refused(void)
{
    g_autoptr(PodDistroboxModule) module =
        g_object_new(POD_TYPE_DISTROBOX_MODULE, NULL);
    g_autoptr(GVariant) params = tuple_of("box", "true", "soon", NULL);
    g_autofree gchar *dir = NULL;
    g_autofree gchar *fake = NULL;
    g_autofree gchar *old_path = NULL;
    g_autofree gchar *new_path = NULL;
    g_autofree gchar *marker = NULL;
    g_autofree gchar *script = NULL;
    GVariant *result = NULL;
    gboolean  ok;

    /* A fake that would leave a mark if it were ever run. */
    dir = g_dir_make_tmp("pod-fake-distrobox-XXXXXX", NULL);
    g_assert_nonnull(dir);
    marker = g_build_filename(dir, "ran", NULL);
    script = g_strdup_printf("#!/bin/sh\ntouch '%s'\n", marker);
    fake = g_build_filename(dir, "distrobox", NULL);
    g_assert_true(g_file_set_contents(fake, script, -1, NULL));
    g_assert_cmpint(g_chmod(fake, 0755), ==, 0);

    old_path = g_strdup(g_getenv("PATH"));
    new_path = g_strdup_printf("%s:%s", dir,
                               old_path != NULL ? old_path : "/usr/bin:/bin");
    g_setenv("PATH", new_path, TRUE);

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*timeout must be a whole number*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(module), "exec",
                                        NULL, params, &result);
    g_test_assert_expected_messages();

    if (old_path != NULL)
        g_setenv("PATH", old_path, TRUE);
    else
        g_unsetenv("PATH");

    g_assert_false(ok);
    g_assert_null(result);
    g_assert_false(g_file_test(marker, G_FILE_TEST_EXISTS));

    g_unlink(marker);
    g_unlink(fake);
    g_rmdir(dir);
}

/* ------------------------------------------------------------------ */
/* Against the real thing                                             */
/* ------------------------------------------------------------------ */

/*
 * list() and exists() agree with each other, on this machine.
 *
 * Everything above tests the module without distrobox; this is the one
 * that would notice the CLI changing its output format under us, which
 * is the failure the parser above cannot see. It asserts nothing about
 * *which* boxes are here -- it takes the first name list() reports and
 * asks exists() about it -- so it holds on a machine with none.
 *
 * Read-only: no box is created, entered, stopped or removed.
 */
static void
test_list_and_exists_agree_on_this_machine(void)
{
    g_autoptr(PodDistroboxModule) module =
        g_object_new(POD_TYPE_DISTROBOX_MODULE, NULL);
    g_autoptr(GVariant) listing = NULL;
    g_autoptr(GVariant) names = NULL;
    g_autofree const gchar **got = NULL;
    gsize n_names = 0;

    /*
     * `distrobox list` runs podman, so this needs infrastructure and
     * belongs behind the gate.  Finding the binary on PATH is not the
     * same question: distrobox is a shell script, so it is present on
     * plenty of machines where podman cannot reach a container store --
     * the suite then failed here with no hint that a container runtime
     * was the missing piece.  Checked before the PATH lookup, so an
     * ungated run skips for the reason that is actually true.
     */
    if (g_getenv("POD_TEST_INTEGRATION") == NULL)
    {
        g_test_skip("needs podman; set POD_TEST_INTEGRATION=1");
        return;
    }

    {
        /* transfer full, so it has to be held to be freed. */
        g_autofree gchar *found = g_find_program_in_path("distrobox");

        if (found == NULL)
        {
            g_test_skip("distrobox is not installed");
            return;
        }
    }

    g_assert_true(pod_event_handler_handle_event(
        POD_EVENT_HANDLER(module), "list", NULL, NULL, &listing));
    g_assert_nonnull(listing);

    names = g_variant_lookup_value(listing, "names",
                                   G_VARIANT_TYPE_STRING_ARRAY);
    g_assert_nonnull(names);
    got = g_variant_get_strv(names, &n_names);

    /*
     * A name nothing could hold. exists() answers a question rather
     * than reporting a failure, so this is TRUE with exists "false" --
     * not FALSE.
     */
    {
        g_autoptr(GVariant) params =
            tuple_of("clawt-no-such-box-9f3a1c", NULL);
        g_autoptr(GVariant) answer = NULL;
        const gchar *exists = NULL;

        g_assert_true(pod_event_handler_handle_event(
            POD_EVENT_HANDLER(module), "exists", NULL, params, &answer));
        g_assert_nonnull(answer);
        g_assert_true(g_variant_lookup(answer, "exists", "&s", &exists));
        g_assert_cmpstr(exists, ==, "false");
    }

    if (n_names == 0)
    {
        g_test_message("no boxes on this machine; the positive half of "
                       "this test had nothing to ask about");
        return;
    }

    {
        g_autoptr(GVariant) params = tuple_of(got[0], NULL);
        g_autoptr(GVariant) answer = NULL;
        const gchar *exists = NULL;

        g_assert_true(pod_event_handler_handle_event(
            POD_EVENT_HANDLER(module), "exists", NULL, params, &answer));
        g_assert_nonnull(answer);
        g_assert_true(g_variant_lookup(answer, "exists", "&s", &exists));
        g_assert_cmpstr(exists, ==, "true");
    }
}

/* ------------------------------------------------------------------ */
/* The EXAMPLES block is DSL, so it is parsed rather than proofread    */
/*                                                                     */
/* What was there before was wrong three ways and every one of them    */
/* was invisible: it declared a pod from `timer_event`, which is not a */
/* module; it captured a result with `... as b`, which the parser has  */
/* never had; and it bound `on_tick` on a `cron` pod, which emits      */
/* on_schedule only -- so the third one validates clean and would      */
/* never once have fired.                                              */
/* ------------------------------------------------------------------ */

/*
 * The events each module used in the examples emits, checked against
 * `podomation help-module <name>`. A cross-module expectation has to be
 * written down somewhere; here it is one table rather than scattered
 * through prose that nobody re-reads.
 */
static const struct
{
    const gchar *module;
    const gchar *event;
} known_source_events[] = {
    { "engine", "on_startup" },
    { "cron",   "on_schedule" },
    { "timer",  "on_tick" }
};

static gchar *
extract_examples(const gchar *help)
{
    const gchar *start;
    const gchar *end;

    start = strstr(help, "EXAMPLES\n");
    g_assert_nonnull(start);
    start += strlen("EXAMPLES\n");

    end = strstr(start, "\nNOTES\n");
    g_assert_nonnull(end);

    return g_strndup(start, (gsize)(end - start));
}

static void
test_the_examples_parse_and_bind_events_that_exist(void)
{
    PodDistroboxModule *module;
    PodDslParser       *parser;
    PodDslProgram      *program = NULL;
    GError             *error = NULL;
    GHashTable         *pod_modules;
    gchar              *examples;
    guint               i;

    module = g_object_new(POD_TYPE_DISTROBOX_MODULE, NULL);
    examples = extract_examples(pod_module_get_help(POD_MODULE(module)));

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, examples, &error);

    if (program == NULL)
        g_error("the EXAMPLES block does not parse: %s",
                error != NULL ? error->message : "(no message)");

    pod_modules = g_hash_table_new(g_str_hash, g_str_equal);

    for (i = 0; i < program->pod_decls->len; i++)
    {
        PodDslPodDecl *decl = g_ptr_array_index(program->pod_decls, i);
        gboolean       known = FALSE;
        guint          k;

        for (k = 0; k < G_N_ELEMENTS(known_source_events); k++)
        {
            if (g_strcmp0(decl->module_name, known_source_events[k].module) == 0)
                known = TRUE;
        }

        if (!known)
            g_error("the EXAMPLES block declares a pod from '%s', which is "
                    "not one of the source modules this help uses",
                    decl->module_name);

        g_hash_table_insert(pod_modules, decl->pod_name, decl->module_name);
    }

    for (i = 0; i < program->bindings->len; i++)
    {
        PodDslBinding *binding = g_ptr_array_index(program->bindings, i);
        const gchar   *mod;
        guint          k;

        mod = g_hash_table_lookup(pod_modules, binding->pod_name);
        g_assert_nonnull(mod);

        for (k = 0; k < G_N_ELEMENTS(known_source_events); k++)
        {
            if (g_strcmp0(mod, known_source_events[k].module) != 0)
                continue;

            if (g_strcmp0(binding->event_name,
                          known_source_events[k].event) != 0)
                g_error("the EXAMPLES block binds '%s' on a %s pod; %s emits "
                        "'%s' and nothing else, so that binding would never "
                        "fire", binding->event_name, mod, mod,
                        known_source_events[k].event);
        }

        /* Every distrobox action it names has to be one we have. */
        if (g_strcmp0(binding->module_name, "distrobox") == 0)
        {
            const gchar *const *handlers =
                pod_event_handler_get_supported_handlers(
                    POD_EVENT_HANDLER(module));

            if (!g_strv_contains(handlers, binding->handler_name))
                g_error("the EXAMPLES block calls distrobox->%s(), which is "
                        "not a handler this module has",
                        binding->handler_name);
        }
    }

    g_hash_table_unref(pod_modules);
    pod_dsl_program_free(program);
    g_object_unref(parser);
    g_free(examples);
    g_object_unref(module);
}

/* ------------------------------------------------------------------ */
/* Against a fake distrobox: exists and the output bound (VENTURE #910) */
/* ------------------------------------------------------------------ */

/* Puts @script on PATH as `distrobox`; returns its directory. */
static gchar *
install_fake_distrobox(const gchar *script,
                       gchar      **old_path)
{
    g_autofree gchar *fake = NULL;
    g_autofree gchar *new_path = NULL;
    gchar            *dir;

    dir = g_dir_make_tmp("pod-fake-distrobox-XXXXXX", NULL);
    g_assert_nonnull(dir);
    fake = g_build_filename(dir, "distrobox", NULL);
    g_assert_true(g_file_set_contents(fake, script, -1, NULL));
    g_assert_cmpint(g_chmod(fake, 0755), ==, 0);

    *old_path = g_strdup(g_getenv("PATH"));
    new_path = g_strdup_printf("%s:%s", dir,
                               *old_path != NULL ? *old_path
                                                 : "/usr/bin:/bin");
    g_setenv("PATH", new_path, TRUE);

    return dir;
}

static void
remove_fake_distrobox(gchar *dir,
                      gchar *old_path)
{
    g_autofree gchar *fake = g_build_filename(dir, "distrobox", NULL);

    if (old_path != NULL)
        g_setenv("PATH", old_path, TRUE);
    else
        g_unsetenv("PATH");

    g_unlink(fake);
    g_rmdir(dir);
    g_free(dir);
    g_free(old_path);
}

/*
 * Item 1: `distrobox list` failing -- podman broken, the store locked --
 * is not "there is no such box". exists answered "false", and a success,
 * whatever list exited with.
 */
static void
test_exists_fails_when_list_fails(void)
{
    gchar              *dir;
    gchar              *old_path = NULL;
    PodDistroboxModule *m;
    GVariant           *params;
    GVariant           *result = NULL;
    GVariant           *exists;
    GLogLevelFlags      fatal;
    gboolean            ok;

    dir = install_fake_distrobox(
        "#!/bin/sh\necho 'Error: database is locked' >&2\nexit 1\n",
        &old_path);

    m = g_object_new(POD_TYPE_DISTROBOX_MODULE, NULL);
    params = tuple_of("box", NULL);

    /* the failure is logged, which is what is expected */
    fatal = g_log_set_always_fatal(G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "exists", NULL,
                                        params, &result);
    g_log_set_always_fatal(fatal);

    g_assert_false(ok);
    g_assert_nonnull(result);
    exists = g_variant_lookup_value(result, "exists", NULL);
    g_assert_null(exists);

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(m);
    remove_fake_distrobox(dir, old_path);
}

/*
 * Item 2: exec's output is bounded. A command that never stops writing
 * is cut at the bound and killed, and the call returns what was kept.
 */
static void
test_exec_output_is_bounded(void)
{
    gchar              *dir;
    gchar              *old_path = NULL;
    PodDistroboxModule *m;
    GVariant           *params;
    GVariant           *result = NULL;
    const gchar        *value = NULL;
    gsize               saved = distrobox_max_output_bytes;
    GLogLevelFlags      fatal;
    gint64              t0;

    dir = install_fake_distrobox("#!/bin/sh\nexec yes\n", &old_path);
    distrobox_max_output_bytes = 64 * 1024;

    m = g_object_new(POD_TYPE_DISTROBOX_MODULE, NULL);
    params = tuple_of("box", "true", "20", NULL);

    t0 = g_get_monotonic_time();
    fatal = g_log_set_always_fatal(G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);
    pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "exec", NULL,
                                   params, &result);
    g_log_set_always_fatal(fatal);
    distrobox_max_output_bytes = saved;

    /* The bound ended it, well before the 20 s deadline. */
    g_assert_cmpint(g_get_monotonic_time() - t0, <, 10 * G_USEC_PER_SEC);
    g_assert_nonnull(result);
    g_assert_true(g_variant_lookup(result, "truncated", "&s", &value));
    g_assert_cmpstr(value, ==, "true");
    g_assert_true(g_variant_lookup(result, "stdout", "&s", &value));
    g_assert_cmpuint(strlen(value), <=, 64 * 1024);

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(m);
    remove_fake_distrobox(dir, old_path);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/distrobox/examples-parse-and-bind-real-events",
                    test_the_examples_parse_and_bind_events_that_exist);
    g_test_add_func("/distrobox/module-registers", test_module_registers);
    g_test_add_func("/distrobox/is-a-handler-not-a-source",
                    test_the_module_is_a_handler_and_not_a_source);
    g_test_add_func("/distrobox/activates", test_the_module_activates);
    g_test_add_func("/distrobox/handlers-are-introspectable",
                    test_the_handlers_are_introspectable);
    g_test_add_func("/distrobox/every-handler-describes-itself",
                    test_every_handler_describes_itself);
    g_test_add_func("/distrobox/create-names-the-home",
                    test_create_names_the_home_it_would_otherwise_share);
    g_test_add_func("/distrobox/help-has-every-section",
                    test_the_help_has_every_section);
    g_test_add_func("/distrobox/unknown-action-is-refused",
                    test_an_unknown_action_is_refused);
    g_test_add_func("/distrobox/no-name-is-refused-before-spawning",
                    test_an_action_without_a_name_is_refused_before_spawning);
    g_test_add_func("/distrobox/timed-out-exec-leaves-nothing-running",
                    test_a_timed_out_exec_leaves_nothing_running);
    g_test_add_func("/distrobox/exists-fails-when-list-fails",
                    test_exists_fails_when_list_fails);
    g_test_add_func("/distrobox/exec-output-is-bounded",
                    test_exec_output_is_bounded);
    g_test_add_func("/distrobox/malformed-timeout-is-refused",
                    test_a_malformed_timeout_is_refused);
    g_test_add_func("/distrobox/exec-without-a-command-is-refused",
                    test_exec_without_a_command_is_refused);
    g_test_add_func("/distrobox/omitted-parameter-is-not-empty",
                    test_an_omitted_parameter_is_not_an_empty_value);
    g_test_add_func("/distrobox/listing-yields-names",
                    test_the_listing_yields_names);
    g_test_add_func("/distrobox/empty-listing-yields-nothing",
                    test_an_empty_listing_yields_nothing);
    g_test_add_func("/distrobox/list-parameter-becomes-one-flag-each",
                    test_a_list_parameter_becomes_one_flag_each);
    g_test_add_func("/distrobox/create-passes-home-only-when-given",
                    test_create_passes_home_only_when_it_is_given);
    g_test_add_func("/distrobox/arguments-arrive-as-a-dictionary-too",
                    test_arguments_arrive_as_a_dictionary_too);
    g_test_add_func("/distrobox/a-dictionary-builds-the-same-command-line",
                    test_a_dictionary_builds_the_same_command_line);
    g_test_add_func("/distrobox/create-builds-the-command-line",
                    test_create_builds_the_command_line);
    g_test_add_func("/distrobox/init-is-off-unless-asked-exactly",
                    test_init_is_off_unless_asked_for_exactly);
    g_test_add_func("/distrobox/exec-and-start-enter-the-box",
                    test_exec_and_start_enter_the_box);
    g_test_add_func("/distrobox/list-and-exists-run-the-same-command",
                    test_list_and_exists_run_the_same_command);
    g_test_add_func("/distrobox/no-name-builds-nothing",
                    test_an_action_without_a_name_builds_nothing);
    g_test_add_func("/distrobox/list-and-exists-agree",
                    test_list_and_exists_agree_on_this_machine);

    return g_test_run();
}
