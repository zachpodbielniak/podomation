/*
 * pod-module-manager.c - Module loader and hook dispatch
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */


#include <gmodule.h>

#include "pod-module-manager.h"
#include "pod-module.h"
#include "pod-error.h"
#include "core/pod-self.h"
#include "interfaces/pod-event-source.h"
#include "interfaces/pod-event-handler.h"
#include "interfaces/pod-lifecycle-hook.h"

/**
 * SECTION:pod-module-manager
 * @title: PodModuleManager
 * @short_description: Module loader and hook dispatch
 *
 * #PodModuleManager is responsible for loading module shared objects
 * from disk, registering them, and dispatching lifecycle operations
 * (configure, activate, deactivate) across all registered modules.
 *
 * Modules are loaded via g_module_open() and must export a
 * `pod_module_register` symbol that returns a #GType derived from
 * #PodModule. The manager instantiates the returned type and
 * auto-detects any interfaces it implements.
 */

/**
 * PodModuleRegisterFunc:
 *
 * Function pointer type for the `pod_module_register` symbol that
 * each module shared object must export.
 *
 * Returns: the #GType of the module's #PodModule subclass
 */
typedef GType (*PodModuleRegisterFunc)(void);

/*
 * Reads a module's declared ABI version, and says which of the two
 * answers it got: the module named a version, or it did not name one.
 *
 * They are different findings and the caller spends them differently --
 * a mismatch is a refusal, an absent symbol is a warning -- so they must
 * not both come back as one number. The same shape as every other
 * predicate here that had to grow a second out-parameter.
 */
static gboolean
module_declares_abi(GModule *gmodule,
                    guint   *out_abi)
{
    PodModuleAbiVersionFunc abi_func;

    if (!g_module_symbol(gmodule, "pod_module_abi_version",
                         (gpointer *)&abi_func) || abi_func == NULL)
    {
        return FALSE;
    }

    *out_abi = abi_func();

    return TRUE;
}

struct _PodModuleManager
{
    GObject    parent_instance;

    GHashTable *modules;          /* gchar* name -> PodModule* */
    GPtrArray  *event_sources;    /* PodEventSource* */
    GPtrArray  *event_handlers;   /* PodEventHandler* */
    GPtrArray  *lifecycle_hooks;  /* PodLifecycleHook* */
};

G_DEFINE_TYPE(PodModuleManager, pod_module_manager, G_TYPE_OBJECT)

/* --- Internal helpers --- */

/*
 * Compare two PodModule pointers by priority (descending).
 * Used to sort modules so that higher-priority modules come first.
 */
static gint
compare_modules_by_priority_desc(gconstpointer a,
                                 gconstpointer b)
{
    PodModule *ma = *(PodModule **)a;
    PodModule *mb = *(PodModule **)b;
    gint       pa = pod_module_get_priority(ma);
    gint       pb = pod_module_get_priority(mb);

    /* descending: higher priority first */
    if (pb > pa) return  1;
    if (pb < pa) return -1;
    return 0;
}

/*
 * Build a sorted GPtrArray of all modules from the hash table,
 * ordered by descending priority.
 */
static GPtrArray *
get_sorted_modules(PodModuleManager *self)
{
    GPtrArray    *sorted;
    GHashTableIter iter;
    gpointer       value;

    sorted = g_ptr_array_new();

    g_hash_table_iter_init(&iter, self->modules);
    while (g_hash_table_iter_next(&iter, NULL, &value))
        g_ptr_array_add(sorted, value);

    g_ptr_array_sort(sorted, compare_modules_by_priority_desc);

    return sorted;
}

/* --- GObject overrides --- */

static void
pod_module_manager_dispose(GObject *object)
{
    PodModuleManager *self = POD_MODULE_MANAGER(object);

    g_clear_pointer(&self->modules, g_hash_table_unref);
    g_clear_pointer(&self->event_sources, g_ptr_array_unref);
    g_clear_pointer(&self->event_handlers, g_ptr_array_unref);
    g_clear_pointer(&self->lifecycle_hooks, g_ptr_array_unref);

    G_OBJECT_CLASS(pod_module_manager_parent_class)->dispose(object);
}

/* --- Class and instance init --- */

static void
pod_module_manager_class_init(PodModuleManagerClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS(klass);

    object_class->dispose = pod_module_manager_dispose;
}

static void
pod_module_manager_init(PodModuleManager *self)
{
    self->modules = g_hash_table_new_full(g_str_hash,
                                          g_str_equal,
                                          g_free,
                                          g_object_unref);

    self->event_sources   = g_ptr_array_new_with_free_func(NULL);
    self->event_handlers  = g_ptr_array_new_with_free_func(NULL);
    self->lifecycle_hooks = g_ptr_array_new_with_free_func(NULL);
}

/* --- Public API --- */

PodModuleManager *
pod_module_manager_new(void)
{
    PodModuleManager *self;

    self = g_object_new(POD_TYPE_MODULE_MANAGER, NULL);

    /*
     * self is built into the library rather than loaded from a .so, and
     * is registered here rather than by the engine so that every consumer
     * of a manager sees it: the CLI's list-modules and help-module, the
     * language server, the REPL completer and the validator all build one
     * of these, and self must be present in all of them even when no
     * module path was given.
     */
    {
        PodSelfModule *self_module = pod_self_module_new();

        if (!pod_module_manager_register(self, POD_MODULE(self_module)))
            g_object_unref(self_module);
    }

    return self;
}

PodModule *
pod_module_manager_load_module(PodModuleManager  *self,
                               const gchar       *path,
                               GError           **error)
{
    GModule              *gmodule;
    PodModuleRegisterFunc register_func;
    GType                 module_type;
    PodModule            *module;
    const gchar          *name;

    g_return_val_if_fail(POD_IS_MODULE_MANAGER(self), NULL);
    g_return_val_if_fail(path != NULL, NULL);

    /* Open the shared object */
    /*
     * Use default (global) binding so that base-class GType registrations
     * from one module .so are visible to sibling .so files that derive
     * from the same parent (e.g. ai_chat, ai_claude_code, ai_opencode
     * all share PodAiModule).  BIND_LOCAL would isolate each .so's
     * symbols, causing "cannot register existing type" when the second
     * module in a family is loaded.
     */
    gmodule = g_module_open(path, G_MODULE_BIND_LAZY);
    if (gmodule == NULL)
    {
        g_set_error(error,
                    POD_ERROR,
                    POD_ERROR_MODULE_LOAD,
                    "Failed to load module '%s': %s",
                    path, g_module_error());
        return NULL;
    }

    /*
     * The ABI check comes before pod_module_register() is called, not
     * after: registering is the dangerous act. It hands the engine a
     * GType whose class struct was sized by the module's copy of
     * PodModuleClass, and every vfunc the engine then calls is looked up
     * through the engine's copy. Once that type exists there is nothing
     * to undo -- g_module_close() cannot take a GType registration back,
     * which is why this module is made resident on the success path.
     */
    {
        guint module_abi = 0;

        if (module_declares_abi(gmodule, &module_abi))
        {
            if (module_abi != POD_MODULE_ABI_VERSION)
            {
                g_set_error(error,
                            POD_ERROR,
                            POD_ERROR_MODULE_LOAD,
                            "Module '%s' was built against module ABI %u; "
                            "this engine speaks %u. Rebuild it against the "
                            "podomation headers this engine was built from.",
                            path, module_abi,
                            (guint)POD_MODULE_ABI_VERSION);
                g_module_close(gmodule);
                return NULL;
            }
        }
        else
        {
            /*
             * "It did not say" is not "it said no". A module built
             * before this check existed exports no such symbol and may
             * be perfectly compatible, so it is loaded -- but the
             * warning names the file, because a stale .so left in
             * /usr/lib64 is exactly what this exists to catch and the
             * crash it produces names nothing at all.
             */
            g_warning("Module '%s' declares no ABI version "
                      "(POD_MODULE_DECLARE_ABI); loading it anyway. Rebuild "
                      "it if it misbehaves -- a module built against a "
                      "different PodModuleClass cannot be detected any "
                      "other way.", path);
        }
    }

    /* Look up the registration symbol */
    if (!g_module_symbol(gmodule, "pod_module_register",
                         (gpointer *)&register_func))
    {
        g_set_error(error,
                    POD_ERROR,
                    POD_ERROR_MODULE_REGISTER,
                    "Module '%s' does not export pod_module_register: %s",
                    path, g_module_error());
        g_module_close(gmodule);
        return NULL;
    }

    /* Get the GType from the registration function */
    module_type = register_func();
    if (!g_type_is_a(module_type, POD_TYPE_MODULE))
    {
        g_set_error(error,
                    POD_ERROR,
                    POD_ERROR_MODULE_REGISTER,
                    "Module '%s': pod_module_register returned a type "
                    "that is not derived from PodModule",
                    path);
        g_module_close(gmodule);
        return NULL;
    }

    /* Instantiate the module */
    module = g_object_new(module_type, NULL);
    if (module == NULL)
    {
        g_set_error(error,
                    POD_ERROR,
                    POD_ERROR_MODULE_REGISTER,
                    "Module '%s': failed to instantiate type '%s'",
                    path, g_type_name(module_type));
        g_module_close(gmodule);
        return NULL;
    }

    /*
     * Keep the GModule open for the lifetime of the process.
     * We make it resident so that the module code is never unloaded
     * (which would invalidate GType registrations).
     */
    g_module_make_resident(gmodule);

    /* Register the module with the manager */
    name = pod_module_get_name(module);
    if (name == NULL)
    {
        g_set_error(error,
                    POD_ERROR,
                    POD_ERROR_MODULE_REGISTER,
                    "Module '%s': get_name returned NULL",
                    path);
        g_object_unref(module);
        return NULL;
    }

    if (!pod_module_manager_register(self, module))
    {
        g_set_error(error,
                    POD_ERROR,
                    POD_ERROR_MODULE_REGISTER,
                    "Module '%s': a module named '%s' is already registered",
                    path, name);
        g_object_unref(module);
        return NULL;
    }

    /* The hash table now owns the ref; return a borrowed pointer */
    return module;
}

guint
pod_module_manager_load_from_directory(PodModuleManager *self,
                                       const gchar      *dir_path)
{
    GDir        *dir;
    GError      *error = NULL;
    const gchar *filename;
    guint        count = 0;
    gchar       *resolved = NULL;

    g_return_val_if_fail(POD_IS_MODULE_MANAGER(self), 0);
    g_return_val_if_fail(dir_path != NULL, 0);

    /*
     * Resolve relative paths against the process working directory so that
     * entries like "./modules" or "modules" in the job YAML work as expected.
     */
    if (!g_path_is_absolute(dir_path))
    {
        gchar *cwd = g_get_current_dir();
        resolved  = g_build_filename(cwd, dir_path, NULL);
        g_free(cwd);
        dir_path = resolved;
    }

    dir = g_dir_open(dir_path, 0, &error);
    if (dir == NULL)
    {
        /* Silently skip directories that simply do not exist — this is
         * normal when running from the build tree and the system install
         * paths (/usr/lib64/podomation/modules) are absent.  Log at debug
         * level so a --log-level=debug run still reveals the attempt. */
        if (g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT))
            g_debug("pod_module_manager_load_from_directory: "
                    "skipping absent directory '%s'", dir_path);
        else
            g_warning("pod_module_manager_load_from_directory: "
                      "cannot open '%s': %s",
                      dir_path, error->message);
        g_error_free(error);
        g_free(resolved);
        return 0;
    }

    while ((filename = g_dir_read_name(dir)) != NULL)
    {
        gchar *full_path;

        if (!g_str_has_suffix(filename, ".so"))
            continue;

        full_path = g_build_filename(dir_path, filename, NULL);
        error = NULL;

        if (pod_module_manager_load_module(self, full_path, &error) != NULL)
        {
            count++;
        }
        else
        {
            g_debug("pod_module_manager_load_from_directory: "
                    "skipping '%s': %s",
                    full_path, error->message);
            g_error_free(error);
        }

        g_free(full_path);
    }

    g_dir_close(dir);
    g_free(resolved);

    return count;
}

void
pod_module_manager_load_from_paths(PodModuleManager   *self,
                                    const gchar *const *paths)
{
    guint i;

    g_return_if_fail(POD_IS_MODULE_MANAGER(self));

    if (paths == NULL)
        return;

    for (i = 0; paths[i] != NULL; i++)
        pod_module_manager_load_from_directory(self, paths[i]);
}

gboolean
pod_module_manager_register(PodModuleManager *self,
                             PodModule        *module)
{
    const gchar *name;
    GType        module_type;

    g_return_val_if_fail(POD_IS_MODULE_MANAGER(self), FALSE);
    g_return_val_if_fail(POD_IS_MODULE(module), FALSE);

    name = pod_module_get_name(module);
    g_return_val_if_fail(name != NULL, FALSE);

    /* Check for duplicates */
    if (g_hash_table_contains(self->modules, name))
        return FALSE;

    /* Store in the main table (takes ownership of the ref) */
    g_hash_table_insert(self->modules,
                        g_strdup(name),
                        module);

    /* Auto-detect interfaces and add to appropriate lists */
    module_type = G_TYPE_FROM_INSTANCE(module);

    if (g_type_is_a(module_type, POD_TYPE_EVENT_SOURCE))
        g_ptr_array_add(self->event_sources, module);

    if (g_type_is_a(module_type, POD_TYPE_EVENT_HANDLER))
        g_ptr_array_add(self->event_handlers, module);

    if (g_type_is_a(module_type, POD_TYPE_LIFECYCLE_HOOK))
        g_ptr_array_add(self->lifecycle_hooks, module);

    return TRUE;
}

PodModule *
pod_module_manager_get_module(PodModuleManager *self,
                               const gchar      *name)
{
    g_return_val_if_fail(POD_IS_MODULE_MANAGER(self), NULL);
    g_return_val_if_fail(name != NULL, NULL);

    return g_hash_table_lookup(self->modules, name);
}

GList *
pod_module_manager_list_modules(PodModuleManager *self)
{
    g_return_val_if_fail(POD_IS_MODULE_MANAGER(self), NULL);

    return g_hash_table_get_values(self->modules);
}

GPtrArray *
pod_module_manager_get_event_sources(PodModuleManager *self)
{
    g_return_val_if_fail(POD_IS_MODULE_MANAGER(self), NULL);

    return self->event_sources;
}

GPtrArray *
pod_module_manager_get_event_handlers(PodModuleManager *self)
{
    g_return_val_if_fail(POD_IS_MODULE_MANAGER(self), NULL);

    return self->event_handlers;
}

gboolean
pod_module_manager_validate_dependencies(PodModuleManager *self)
{
    GHashTableIter  iter;
    gpointer        value;
    gboolean        all_ok = TRUE;

    g_return_val_if_fail(POD_IS_MODULE_MANAGER(self), FALSE);

    g_hash_table_iter_init(&iter, self->modules);
    while (g_hash_table_iter_next(&iter, NULL, &value))
    {
        PodModule            *module;
        const gchar *const   *deps;
        const gchar          *name;
        guint                 d;

        module = POD_MODULE(value);
        name   = pod_module_get_name(module);
        deps   = pod_module_get_dependencies(module);

        if (deps == NULL)
            continue;

        for (d = 0; deps[d] != NULL; d++)
        {
            if (!g_hash_table_contains(self->modules, deps[d]))
            {
                g_warning("pod-module-manager: module '%s' depends on "
                          "'%s' which is not loaded",
                          name ? name : "(unnamed)", deps[d]);
                all_ok = FALSE;
            }
        }
    }

    return all_ok;
}

void
pod_module_manager_configure_all(PodModuleManager *self,
                                  gpointer          config)
{
    GPtrArray *sorted;
    guint      i;

    g_return_if_fail(POD_IS_MODULE_MANAGER(self));

    sorted = get_sorted_modules(self);

    for (i = 0; i < sorted->len; i++)
    {
        PodModule *module = g_ptr_array_index(sorted, i);
        pod_module_configure(module, config);
    }

    g_ptr_array_free(sorted, TRUE);
}

void
pod_module_manager_activate_all(PodModuleManager *self)
{
    GPtrArray *sorted;
    guint      i;

    g_return_if_fail(POD_IS_MODULE_MANAGER(self));

    sorted = get_sorted_modules(self);

    for (i = 0; i < sorted->len; i++)
    {
        PodModule   *module = g_ptr_array_index(sorted, i);
        const gchar *name   = pod_module_get_name(module);

        if (!pod_module_activate(module))
        {
            g_warning("pod_module_manager_activate_all: "
                      "failed to activate module '%s'",
                      name ? name : "(unnamed)");
        }
    }

    g_ptr_array_free(sorted, TRUE);
}

void
pod_module_manager_deactivate_all(PodModuleManager *self)
{
    GPtrArray *sorted;
    gint       i;

    g_return_if_fail(POD_IS_MODULE_MANAGER(self));

    sorted = get_sorted_modules(self);

    /* Deactivate in reverse priority order (ascending priority) */
    for (i = (gint)sorted->len - 1; i >= 0; i--)
    {
        PodModule *module = g_ptr_array_index(sorted, (guint)i);
        pod_module_deactivate(module);
    }

    g_ptr_array_free(sorted, TRUE);
}
