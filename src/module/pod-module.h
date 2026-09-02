/*
 * pod-module.h - Abstract base class for podomation modules
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_MODULE (pod_module_get_type())

G_DECLARE_DERIVABLE_TYPE(PodModule, pod_module, POD, MODULE, GObject)

/**
 * PodConstructorParamInfo:
 * @name: parameter name (e.g. "connection_uri")
 * @type_name: human-readable type (e.g. "string", "integer", "boolean")
 * @description: short description of the parameter
 * @required: %TRUE if the parameter is required
 *
 * Describes a single positional parameter accepted by a module constructor
 * (e.g. `container->new(uri)`). Returned by pod_module_get_constructor_params().
 */
typedef struct {
    const gchar *name;
    const gchar *type_name;
    const gchar *description;
    gboolean     required;
} PodConstructorParamInfo;

/**
 * PodModuleClass:
 * @parent_class: the parent class structure
 * @activate: virtual method to activate the module
 * @deactivate: virtual method to deactivate the module
 * @get_name: virtual method to retrieve the module name
 * @get_description: virtual method to retrieve the module description
 * @configure: virtual method to configure the module with runtime settings
 * @padding: reserved for ABI stability
 *
 * The class structure for #PodModule. Subclasses override the virtual
 * methods to provide module-specific behaviour.
 */
struct _PodModuleClass
{
    GObjectClass parent_class;

    /* Virtual methods */
    gboolean     (*activate)        (PodModule *self);
    void         (*deactivate)      (PodModule *self);
    const gchar *(*get_name)        (PodModule *self);
    const gchar *(*get_description) (PodModule *self);
    void         (*configure)       (PodModule *self,
                                     gpointer   config);

    /*
     * create_instance: (virtual)
     * @self: the template module (registered singleton)
     * @constructor_name: the DSL constructor name (e.g. "New")
     * @constructor_args: (nullable): positional string args from the DSL
     *
     * Creates a new, independent instance of this module type,
     * initialised from the given constructor arguments. Called by the
     * engine to give each pod its own event-source instance.
     *
     * The default implementation calls g_object_new() with no args,
     * producing a fresh instance with default property values.
     * Modules that need to honour constructor args (e.g. TimerEvent)
     * should override this.
     *
     * Returns: (transfer full): a new #PodModule instance
     */
    PodModule   *(*create_instance) (PodModule   *self,
                                     const gchar *constructor_name,
                                     GPtrArray   *constructor_args);

    /**
     * get_dependencies: (virtual)
     * @self: a #PodModule
     *
     * Returns a %NULL-terminated array of module names that this module
     * depends on. The module manager will validate that all declared
     * dependencies are present after loading.
     *
     * The default implementation returns %NULL (no dependencies).
     *
     * Returns: (transfer none) (nullable) (array zero-terminated=1):
     *   a static array of module name strings, or %NULL
     */
    const gchar *const *(*get_dependencies) (PodModule *self);

    /**
     * get_config_example: (virtual)
     * @self: a #PodModule
     *
     * Returns a YAML snippet showing example configuration for this
     * module. Used by --generate-config --modules to produce a config
     * file with module-specific sections. The returned string should
     * be indented for placement under the top-level `modules:` key
     * (i.e. two spaces of leading indent for the module name, four
     * for its keys).
     *
     * The default implementation returns %NULL (no config example).
     *
     * Returns: (transfer none) (nullable): a static YAML string
     */
    const gchar *(*get_config_example) (PodModule *self);

    /**
     * get_help: (virtual)
     * @self: a #PodModule
     *
     * Returns a human-readable help string describing the module's
     * configuration, events, handlers, and usage examples. Intended for
     * display via `--help-module <name>` on the CLI.
     *
     * The default implementation returns %NULL (no help available).
     *
     * Returns: (transfer none) (nullable): a static help string
     */
    const gchar *(*get_help) (PodModule *self);

    /**
     * get_constructor_params: (virtual)
     * @self: a #PodModule
     * @n_params: (out): return location for the number of parameters
     *
     * Returns parameter metadata describing what arguments the module's
     * constructor (new()) accepts. The default implementation returns %NULL,
     * indicating that new() takes no arguments.
     *
     * Returns: (transfer none) (nullable) (array length=n_params):
     *   a static array of #PodConstructorParamInfo, or %NULL
     */
    const PodConstructorParamInfo *(*get_constructor_params) (PodModule *self,
                                                               guint     *n_params);

    /* ABI stability padding */
    gpointer padding[3];
};

/**
 * POD_MODULE_ABI_VERSION:
 *
 * The version of the module ABI described by this header.
 *
 * A module is a `.so` that hands the engine a #GType whose class struct
 * is laid out by the #PodModuleClass *it* was compiled against, and the
 * engine then calls every vfunc through the layout *it* was compiled
 * against. While the two agree that is invisible; when they do not, a
 * vfunc call reads past the end of the class the module allocated, and
 * the failure surfaces as a jump to whatever was next in memory --- a
 * crash with no diagnostic, in a module that loaded cleanly and reported
 * its name correctly. Nothing checked this before: an installed
 * /usr/lib64 module built against an older header loaded silently.
 *
 * Bump it whenever #PodModuleClass changes shape --- a new vfunc taking
 * a padding slot counts, because a module built after the bump will set
 * a pointer an older engine reads as padding.
 */
#define POD_MODULE_ABI_VERSION (1)

/**
 * PodModuleAbiVersionFunc:
 *
 * Function pointer type for the `pod_module_abi_version` symbol a module
 * exports through %POD_MODULE_DECLARE_ABI.
 *
 * Returns: the %POD_MODULE_ABI_VERSION the module was built against
 */
typedef guint (*PodModuleAbiVersionFunc)(void);

/**
 * POD_MODULE_DECLARE_ABI:
 *
 * Emits the exported `pod_module_abi_version` symbol, stamping the
 * module with the %POD_MODULE_ABI_VERSION of the headers it was compiled
 * against. Put it beside the module's `pod_module_register`.
 *
 * It is deliberately a separate symbol rather than a return value from
 * `pod_module_register`: the engine has to be able to ask *before* it
 * registers anything, because registering is the act that hands over the
 * mismatched class.
 *
 * A module that does not use this is loaded with a warning rather than
 * refused. Refusing would break every module built before the check
 * existed, including third-party ones, on an engine that cannot tell
 * whether they are actually incompatible --- an absent symbol is "it did
 * not say", not "it said no".
 */
#define POD_MODULE_DECLARE_ABI()                            \
    G_MODULE_EXPORT guint pod_module_abi_version(void);     \
    G_MODULE_EXPORT guint                                   \
    pod_module_abi_version(void)                            \
    {                                                       \
        return POD_MODULE_ABI_VERSION;                      \
    }

/* Public API */

/**
 * pod_module_activate:
 * @self: a #PodModule
 *
 * Activates the module, making it ready to participate in the event
 * pipeline.
 *
 * Returns: %TRUE if the module was activated successfully
 */
gboolean     pod_module_activate        (PodModule *self);

/**
 * pod_module_deactivate:
 * @self: a #PodModule
 *
 * Deactivates the module, removing it from the event pipeline.
 */
void         pod_module_deactivate      (PodModule *self);

/**
 * pod_module_get_name:
 * @self: a #PodModule
 *
 * Retrieves the human-readable name of the module.
 *
 * Returns: (transfer none) (nullable): the module name
 */
const gchar *pod_module_get_name        (PodModule *self);

/**
 * pod_module_get_description:
 * @self: a #PodModule
 *
 * Retrieves the human-readable description of the module.
 *
 * Returns: (transfer none) (nullable): the module description
 */
const gchar *pod_module_get_description (PodModule *self);

/**
 * pod_module_configure:
 * @self: a #PodModule
 * @config: (nullable): opaque configuration data
 *
 * Passes runtime configuration to the module. The interpretation
 * of @config is subclass-specific.
 */
void         pod_module_configure       (PodModule *self,
                                         gpointer   config);

/**
 * pod_module_get_priority:
 * @self: a #PodModule
 *
 * Retrieves the priority of the module. Higher values mean the module
 * is activated earlier.
 *
 * Returns: the module priority
 */
gint         pod_module_get_priority    (PodModule *self);

/**
 * pod_module_set_priority:
 * @self: a #PodModule
 * @priority: the new priority value
 *
 * Sets the priority of the module.
 */
void         pod_module_set_priority    (PodModule *self,
                                         gint       priority);

/**
 * pod_module_is_active:
 * @self: a #PodModule
 *
 * Checks whether the module is currently active.
 *
 * Returns: %TRUE if the module is active
 */
gboolean     pod_module_is_active       (PodModule *self);

/**
 * pod_module_create_instance:
 * @self: a #PodModule (the registered singleton acting as template)
 * @constructor_name: (nullable): the DSL constructor name (e.g. "New")
 * @constructor_args: (nullable) (element-type utf8): positional args
 *
 * Creates a new, independent instance of this module type using the
 * given constructor arguments. Each pod in the engine gets its own
 * instance so that per-pod configuration (e.g. timer interval) is
 * isolated.
 *
 * Returns: (transfer full): a new #PodModule instance
 */
PodModule   *pod_module_create_instance (PodModule   *self,
                                         const gchar *constructor_name,
                                         GPtrArray   *constructor_args);

/**
 * pod_module_inherit_config:
 * @dst: the new per-pod instance
 * @src: the registered template module, already configured from YAML
 *
 * Copies every readable and writable GObject property from @src to @dst.
 *
 * The template module is where the `modules:` YAML block lands, via
 * configure(). A create_instance() implementation that builds a bare
 * instance would therefore throw that configuration away, leaving pods
 * with no server URL, token or credentials.
 *
 * Call this first, then apply the pod's constructor arguments on top.
 * Shared settings stay in YAML once, and each pod names only what
 * differs from them.
 *
 * Construct-only properties are skipped: they cannot be assigned after
 * construction and must be passed to g_object_new() instead.
 */
void         pod_module_inherit_config  (PodModule *dst,
                                         PodModule *src);

/**
 * pod_module_get_dependencies:
 * @self: a #PodModule
 *
 * Returns the list of module names that this module depends on.
 *
 * Returns: (transfer none) (nullable) (array zero-terminated=1):
 *   a static array of module name strings, or %NULL if none
 */
const gchar *const *pod_module_get_dependencies (PodModule *self);

/**
 * pod_module_get_config_example:
 * @self: a #PodModule
 *
 * Returns a YAML snippet showing example configuration for this module,
 * suitable for appending under the `modules:` key in a config file.
 *
 * Returns: (transfer none) (nullable): a static YAML string, or %NULL
 */
const gchar *pod_module_get_config_example (PodModule *self);

/**
 * pod_module_get_help:
 * @self: a #PodModule
 *
 * Returns a human-readable help string for the module, describing its
 * configuration, events, handlers, and usage examples.
 *
 * Returns: (transfer none) (nullable): a static help string, or %NULL
 */
const gchar *pod_module_get_help (PodModule *self);

/**
 * pod_module_get_constructor_params:
 * @self: a #PodModule
 * @n_params: (out): return location for the number of parameters
 *
 * Returns parameter metadata for the module constructor (new()), or %NULL
 * if the constructor takes no arguments.
 *
 * Returns: (transfer none) (nullable) (array length=n_params):
 *   a static array of #PodConstructorParamInfo, or %NULL
 */
const PodConstructorParamInfo *pod_module_get_constructor_params (PodModule *self,
                                                                   guint     *n_params);

G_END_DECLS
