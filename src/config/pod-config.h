/*
 * pod-config.h - Main configuration GObject for libpodomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * PodConfig loads settings from a YAML config file and exposes them
 * as a GObject singleton.  Module configs are plain C structs embedded
 * directly in the instance so users can write:
 *
 *   PodConfig *cfg = pod_config_get_default();
 *   cfg->modules.http.default_port = 9090;
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>
#include "pod-module-configs.h"

G_BEGIN_DECLS

#define POD_TYPE_CONFIG (pod_config_get_type())

G_DECLARE_FINAL_TYPE(PodConfig, pod_config, POD, CONFIG, GObject)

/**
 * PodConfig:
 * @modules: per-module configuration structs (direct struct access)
 *
 * The main configuration object for libpodomation.
 *
 * The @modules field is public so that users (and compiled C configs)
 * can modify module settings directly via struct access, just like
 * GStreamer exposes pipeline element properties.
 */
struct _PodConfig
{
	GObject           parent_instance;

	/*< public >*/

	/** Per-module configs — direct struct access like gst */
	PodModuleConfigs  modules;

	/*< private >*/

	gchar            *config_path;
	gchar            *log_level;
	guint             graceful_shutdown_timeout;
	GStrv             module_paths;
	gchar            *pods_dsl;

	gboolean          interpolation_strict;
	guint             handler_timeout_seconds;

	GHashTable       *global_vars;  /* (element-type utf8 utf8) — global variables */
	GHashTable       *pod_vars;     /* (element-type utf8 GHashTable) — pod_name -> {name -> value} */
};

/* ------------------------------------------------------------------ */
/* Singleton access                                                    */
/* ------------------------------------------------------------------ */

/**
 * pod_config_get_default:
 *
 * Returns the process-wide default #PodConfig singleton.
 * Creates it with built-in defaults on first call.
 *
 * Returns: (transfer none): the default #PodConfig
 */
PodConfig *pod_config_get_default(void);

/* ------------------------------------------------------------------ */
/* Construction                                                        */
/* ------------------------------------------------------------------ */

/**
 * pod_config_new:
 *
 * Creates a fresh #PodConfig instance initialised to built-in defaults.
 * This is *not* the singleton — use pod_config_get_default() for that.
 *
 * Returns: (transfer full): a new #PodConfig
 */
PodConfig *pod_config_new(void);

/* ------------------------------------------------------------------ */
/* Loading                                                             */
/* ------------------------------------------------------------------ */

/**
 * pod_config_load_from_file:
 * @self: a #PodConfig
 * @path: filesystem path to a YAML config file
 * @error: (nullable): return location for a #GError
 *
 * Parses the YAML file at @path and populates @self.
 *
 * Returns: %TRUE on success
 */
gboolean pod_config_load_from_file(PodConfig    *self,
                                   const gchar  *path,
                                   GError      **error);

/**
 * pod_config_load_from_string:
 * @self: a #PodConfig
 * @yaml_text: NUL-terminated YAML text
 * @error: (nullable): return location for a #GError
 *
 * Parses @yaml_text and populates @self.
 *
 * Returns: %TRUE on success
 */
gboolean pod_config_load_from_string(PodConfig    *self,
                                     const gchar  *yaml_text,
                                     GError      **error);

/**
 * pod_config_reload:
 * @self: a #PodConfig
 * @error: (nullable): return location for a #GError
 *
 * Reloads the config from the file that was last loaded via
 * pod_config_load_from_file().  If no file was loaded, sets
 * @error and returns %FALSE.
 *
 * Returns: %TRUE on success
 */
gboolean pod_config_reload(PodConfig  *self,
                           GError    **error);

/* ------------------------------------------------------------------ */
/* Config search                                                       */
/* ------------------------------------------------------------------ */

/**
 * pod_config_find_yaml_config:
 *
 * Searches the standard fallback paths for a YAML configuration file:
 *
 *  1. $XDG_CONFIG_HOME/podomation/config.yaml
 *  2. /etc/podomation/config.yaml
 *  3. /usr/share/podomation/config.yaml
 *
 * Returns: (transfer full) (nullable): the path to the first file
 *          found, or %NULL if none exists.  Free with g_free().
 */
gchar *pod_config_find_yaml_config(void);

/* ------------------------------------------------------------------ */
/* Core settings getters / setters                                     */
/* ------------------------------------------------------------------ */

/**
 * pod_config_get_log_level:
 * @self: a #PodConfig
 *
 * Returns: (transfer none): the current log level string
 */
const gchar *pod_config_get_log_level(PodConfig *self);

/**
 * pod_config_set_log_level:
 * @self: a #PodConfig
 * @level: the log level (e.g. "debug", "info", "warning", "error")
 */
void pod_config_set_log_level(PodConfig   *self,
                              const gchar *level);

/**
 * pod_config_get_graceful_shutdown_timeout:
 * @self: a #PodConfig
 *
 * Returns: the graceful-shutdown timeout in seconds
 */
guint pod_config_get_graceful_shutdown_timeout(PodConfig *self);

/**
 * pod_config_set_graceful_shutdown_timeout:
 * @self: a #PodConfig
 * @seconds: the timeout in seconds
 */
void pod_config_set_graceful_shutdown_timeout(PodConfig *self,
                                             guint      seconds);

/**
 * pod_config_get_module_paths:
 * @self: a #PodConfig
 *
 * Returns: (transfer none) (nullable): the NULL-terminated array of
 *          module search paths
 */
const gchar *const *pod_config_get_module_paths(PodConfig *self);

/**
 * pod_config_set_module_paths:
 * @self: a #PodConfig
 * @paths: (nullable): a NULL-terminated array of directory paths
 */
void pod_config_set_module_paths(PodConfig           *self,
                                 const gchar *const  *paths);

/* ------------------------------------------------------------------ */
/* DSL text                                                            */
/* ------------------------------------------------------------------ */

/**
 * pod_config_get_pods_dsl:
 * @self: a #PodConfig
 *
 * Returns: (transfer none) (nullable): the raw DSL text from config
 */
const gchar *pod_config_get_pods_dsl(PodConfig *self);

/**
 * pod_config_set_pods_dsl:
 * @self: a #PodConfig
 * @dsl_text: (nullable): the DSL text to set
 */
void pod_config_set_pods_dsl(PodConfig   *self,
                             const gchar *dsl_text);

/**
 * pod_config_append_pods_dsl:
 * @self: a #PodConfig
 * @dsl_text: DSL text to append
 *
 * Appends @dsl_text to the existing DSL text, separated by a newline.
 */
void pod_config_append_pods_dsl(PodConfig   *self,
                                const gchar *dsl_text);

/* ------------------------------------------------------------------ */
/* Module configs access                                               */
/* ------------------------------------------------------------------ */

/**
 * pod_config_get_modules:
 * @self: a #PodConfig
 *
 * Returns a pointer to the embedded #PodModuleConfigs struct.
 * Identical to &self->modules but useful from bindings.
 *
 * Returns: (transfer none): the module configs
 */
PodModuleConfigs *pod_config_get_modules(PodConfig *self);

/* ------------------------------------------------------------------ */
/* Config file path                                                    */
/* ------------------------------------------------------------------ */

/**
 * pod_config_get_path:
 * @self: a #PodConfig
 *
 * Returns: (transfer none) (nullable): the path of the currently
 *          loaded config file, or %NULL if loaded from string / defaults.
 */
const gchar *pod_config_get_path(PodConfig *self);

/* ------------------------------------------------------------------ */
/* Validation                                                          */
/* ------------------------------------------------------------------ */

/**
 * pod_config_validate:
 * @self: a #PodConfig
 * @error: (nullable): return location for a #GError
 *
 * Validates that the configuration is internally consistent.
 * Checks enabled modules for required fields (e.g. a non-%NULL
 * smtp_server when email is enabled, a non-zero port for HTTP).
 *
 * Returns: %TRUE if validation passes
 */
gboolean pod_config_validate(PodConfig *self, GError **error);

/* ------------------------------------------------------------------ */
/* Engine settings                                                     */
/* ------------------------------------------------------------------ */

/**
 * pod_config_get_interpolation_strict:
 * @self: a #PodConfig
 *
 * Returns: whether strict interpolation mode is enabled
 */
gboolean pod_config_get_interpolation_strict(PodConfig *self);

/**
 * pod_config_set_interpolation_strict:
 * @self: a #PodConfig
 * @strict: %TRUE to enable strict interpolation
 *
 * When strict interpolation is enabled, unresolvable expressions
 * cause an error instead of being silently replaced with an empty string.
 */
void pod_config_set_interpolation_strict(PodConfig *self, gboolean strict);

/**
 * pod_config_get_handler_timeout_seconds:
 * @self: a #PodConfig
 *
 * Returns: the handler timeout in seconds
 */
guint pod_config_get_handler_timeout_seconds(PodConfig *self);

/**
 * pod_config_set_handler_timeout_seconds:
 * @self: a #PodConfig
 * @seconds: the timeout in seconds
 *
 * Sets the maximum time (in seconds) that an event handler is allowed
 * to run before being considered timed out.
 */
void pod_config_set_handler_timeout_seconds(PodConfig *self, guint seconds);

/* ------------------------------------------------------------------ */
/* Variables                                                           */
/* ------------------------------------------------------------------ */

/**
 * pod_config_get_global_vars:
 * @self: a #PodConfig
 *
 * Returns: (transfer none) (nullable): the global variables hash table
 *   (element-type utf8 utf8), or %NULL if none set.
 */
GHashTable *pod_config_get_global_vars(PodConfig *self);

/**
 * pod_config_get_pod_vars:
 * @self: a #PodConfig
 * @pod_name: the pod name to look up
 *
 * Returns: (transfer none) (nullable): the per-pod variables hash table
 *   (element-type utf8 utf8), or %NULL if none set for this pod.
 */
GHashTable *pod_config_get_pod_vars(PodConfig   *self,
                                    const gchar *pod_name);

G_END_DECLS
