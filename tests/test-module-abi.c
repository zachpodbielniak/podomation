/*
 * test-module-abi.c - A module that does not speak this ABI is refused
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * A module is a .so that hands the engine a GType whose class struct was
 * laid out by the PodModuleClass *it* was compiled against, and every
 * vfunc the engine then calls is looked up through the layout the
 * *engine* was compiled against. Nothing checked that the two agreed: an
 * installed /usr/lib64 module built against an older header loaded
 * cleanly, reported its name correctly, and then jumped through a
 * pointer read past the end of the class it had allocated.
 *
 * The guard is a symbol in a shared object, so nothing short of a real
 * shared object exercises it. The Makefile builds three from one source
 * -- stamped correctly, stamped wrongly, and not stamped -- and this
 * asserts what each one does.
 */

#include <podomation.h>
#include <string.h>

#ifndef POD_TEST_ABI_FIXTURE_DIR
#error "POD_TEST_ABI_FIXTURE_DIR must be defined by the build"
#endif

static gchar *
fixture_path(const gchar *basename)
{
    return g_build_filename(POD_TEST_ABI_FIXTURE_DIR, basename, NULL);
}

/*
 * A module whose stamp matches the engine loads, and is a working module
 * afterwards -- so a refusal cannot be mistaken for the fixture simply
 * being unloadable.
 */
static void
test_matching_abi_loads(void)
{
    PodModuleManager *manager;
    PodModule        *module;
    gchar            *path;
    GError           *error = NULL;

    manager = pod_module_manager_new();
    path    = fixture_path("libpod-module-abi-good.so");

    module = pod_module_manager_load_module(manager, path, &error);
    g_assert_no_error(error);
    g_assert_nonnull(module);
    g_assert_cmpstr(pod_module_get_name(module), ==, "abi_fixture_good");

    g_free(path);
    g_object_unref(manager);
}

/*
 * A module stamped with an ABI this engine does not speak is refused,
 * and the refusal says both numbers and what to do about it.
 *
 * The assertion that matters most is the *last* one: the type must not
 * have been registered. The check has to happen before
 * pod_module_register() is called, because registering is the act that
 * hands the engine the mismatched class -- and a GType registration
 * cannot be undone, so a check placed after it would be a diagnostic
 * rather than a guard.
 */
static void
test_mismatched_abi_is_refused(void)
{
    PodModuleManager *manager;
    PodModule        *module;
    gchar            *path;
    GError           *error = NULL;

    manager = pod_module_manager_new();
    path    = fixture_path("libpod-module-abi-mismatch.so");

    module = pod_module_manager_load_module(manager, path, &error);

    g_assert_null(module);
    g_assert_error(error, POD_ERROR, POD_ERROR_MODULE_LOAD);
    g_assert_nonnull(strstr(error->message, "module ABI"));
    g_assert_nonnull(strstr(error->message, "Rebuild"));

    /* Nothing of the module reached the type system. */
    g_assert_cmpuint(g_type_from_name("PodAbiFixtureMismatch"), ==, 0);

    g_clear_error(&error);
    g_free(path);
    g_object_unref(manager);
}

/*
 * A module that exports no stamp at all -- which is every module built
 * before the guard existed, including third-party ones -- is loaded, and
 * warned about by name.
 *
 * "It did not say" is not "it said no": the engine cannot tell whether
 * such a module is incompatible, and refusing on that would break
 * working installations to catch a hypothetical one. The warning is the
 * whole remedy, so the test reads it rather than merely allowing it.
 */
static void
test_unstamped_module_loads_with_a_warning(void)
{
    PodModuleManager *manager;
    PodModule        *module;
    gchar            *path;
    GError           *error = NULL;

    manager = pod_module_manager_new();
    path    = fixture_path("libpod-module-abi-silent.so");

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*declares no ABI version*");
    module = pod_module_manager_load_module(manager, path, &error);
    g_test_assert_expected_messages();

    g_assert_no_error(error);
    g_assert_nonnull(module);
    g_assert_cmpstr(pod_module_get_name(module), ==, "abi_fixture_silent");

    g_free(path);
    g_object_unref(manager);
}

/*
 * Every module this tree ships is stamped. Checked against the built
 * .so files rather than against the sources, because the stamp is a
 * symbol and a grep for the macro would pass on a module whose Makefile
 * does not compile the file the macro is in.
 *
 * Skipped rather than failed when the modules have not been built:
 * `make test` does not build them, and a test that demands them would
 * turn a legitimate `make test` into a false failure.
 */
static void
test_every_shipped_module_is_stamped(void)
{
    GDir        *dir;
    gchar       *moduledir;
    const gchar *entry;
    guint        checked = 0;
    GError      *error = NULL;

    moduledir = g_build_filename(POD_TEST_ABI_FIXTURE_DIR, "..", "..",
                                 "modules", NULL);

    dir = g_dir_open(moduledir, 0, &error);
    if (dir == NULL)
    {
        g_test_skip(error->message);
        g_clear_error(&error);
        g_free(moduledir);
        return;
    }

    while ((entry = g_dir_read_name(dir)) != NULL)
    {
        PodModuleAbiVersionFunc  abi_func;
        GModule                 *gmodule;
        gchar                   *path;

        if (!g_str_has_suffix(entry, ".so"))
            continue;

        path    = g_build_filename(moduledir, entry, NULL);
        gmodule = g_module_open(path, G_MODULE_BIND_LAZY);

        /*
         * A module that will not open at all is a different failure and
         * belongs to a different test; this one is only about the stamp.
         */
        if (gmodule != NULL)
        {
            g_assert_true(g_module_symbol(gmodule, "pod_module_abi_version",
                                          (gpointer *)&abi_func));
            g_assert_cmpuint(abi_func(), ==, POD_MODULE_ABI_VERSION);
            checked++;

            g_module_close(gmodule);
        }

        g_free(path);
    }

    g_dir_close(dir);
    g_free(moduledir);

    if (checked == 0)
        g_test_skip("no built modules to check");
}

/*
 * What engine and modules both read, by size.  A new setting for one module
 * moves those of all modules after it, and a module of the release before
 * then takes a number for a pointer: that one crashed in configure(), with
 * the same ABI number on both sides.
 *
 * When this fails, raise POD_MODULE_ABI_VERSION and then correct the row.
 */
static void
test_shared_structs_keep_their_size(void)
{
#if GLIB_SIZEOF_VOID_P == 8
    g_assert_cmpuint(POD_MODULE_ABI_VERSION, ==, 2);
    g_assert_cmpuint(sizeof(PodModuleClass), ==, 240);
    g_assert_cmpuint(sizeof(PodModuleConfigs), ==, 2664);
    g_assert_cmpuint(sizeof(PodEngineStats), ==, 160);
#else
    g_test_skip("the sizes are those of a 64-bit build");
#endif
}

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/module-abi/matching-abi-loads",
                    test_matching_abi_loads);
    g_test_add_func("/module-abi/mismatched-abi-is-refused",
                    test_mismatched_abi_is_refused);
    g_test_add_func("/module-abi/unstamped-module-loads-with-a-warning",
                    test_unstamped_module_loads_with_a_warning);
    g_test_add_func("/module-abi/every-shipped-module-is-stamped",
                    test_every_shipped_module_is_stamped);

    g_test_add_func("/module-abi/shared-structs-keep-their-size",
                    test_shared_structs_keep_their_size);

    return g_test_run();
}
