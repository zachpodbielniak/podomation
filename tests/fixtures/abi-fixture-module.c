/*
 * abi-fixture-module.c - A loadable module with a chosen ABI stamp
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * Built more than once, with different -D flags, into the smallest .so
 * that pod_module_manager_load_module() will accept. It exists so the
 * ABI guard can be shown to fail: the check is on a symbol in a shared
 * object, so nothing short of a real shared object exercises it, and a
 * guard that has never been seen to refuse anything is a guard nobody
 * has tested.
 *
 * Compile-time knobs, all set by the Makefile:
 *
 *   FIXTURE_TYPE_NAME    the GType name, as a string. Every build must
 *                        use a different one -- they are registered into
 *                        one process and GType names are global.
 *   FIXTURE_MODULE_NAME  what get_name() answers.
 *   FIXTURE_ABI          the value pod_module_abi_version() returns.
 *                        Leave it undefined to export no such symbol at
 *                        all, which is what a module built before the
 *                        guard existed looks like.
 *
 * The type is registered with g_type_register_static_simple() and sizes
 * from g_type_query(), rather than with G_DEFINE_TYPE: that needs
 * literal tokens for the type and function names, and the whole point
 * here is to vary them from the command line.
 */

#include <podomation.h>

#ifndef FIXTURE_TYPE_NAME
#error "FIXTURE_TYPE_NAME must be defined"
#endif

#ifndef FIXTURE_MODULE_NAME
#error "FIXTURE_MODULE_NAME must be defined"
#endif

static const gchar *
fixture_get_name(PodModule *self)
{
    (void)self;

    return FIXTURE_MODULE_NAME;
}

static const gchar *
fixture_get_description(PodModule *self)
{
    (void)self;

    return "Test fixture for the module ABI guard";
}

static void
fixture_class_init(gpointer klass,
                   gpointer class_data)
{
    PodModuleClass *module_class = (PodModuleClass *)klass;

    (void)class_data;

    module_class->get_name        = fixture_get_name;
    module_class->get_description = fixture_get_description;
}

#ifdef FIXTURE_ABI
/*
 * Not POD_MODULE_DECLARE_ABI(): that stamps the header's own version,
 * and a fixture whose whole job is to disagree with it has to name the
 * number itself.
 */
G_MODULE_EXPORT guint pod_module_abi_version(void);

G_MODULE_EXPORT guint
pod_module_abi_version(void)
{
    return (guint)FIXTURE_ABI;
}
#endif

G_MODULE_EXPORT GType pod_module_register(void);

G_MODULE_EXPORT GType
pod_module_register(void)
{
    static GType type = 0;

    if (type == 0)
    {
        GTypeQuery query;

        /*
         * The parent's sizes are read at run time from the engine that
         * loaded this .so, which is the honest thing for a fixture to
         * do: it must be a well-formed module in every respect except
         * the one under test.
         */
        g_type_query(POD_TYPE_MODULE, &query);

        type = g_type_register_static_simple(POD_TYPE_MODULE,
                                             FIXTURE_TYPE_NAME,
                                             query.class_size,
                                             fixture_class_init,
                                             query.instance_size,
                                             NULL,
                                             0);
    }

    return type;
}
