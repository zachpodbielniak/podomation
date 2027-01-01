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

	/* Per-module configs — direct struct access like gst */
	PodModuleConfigs  modules;

	/*< private >*/

	gchar            *config_path;
	gchar            *log_level;
	guint             graceful_shutdown_timeout;
	GStrv             module_paths;
	gchar            *pods_dsl;

	gboolean          interpolation_strict;
	guint             handler_timeout_seconds;

	/* Hot reload settings */
	gboolean          hot_reload_sighup;        /* reload on SIGHUP (default: TRUE) */
	gboolean          hot_reload_watch_config;  /* watch config file for changes (default: FALSE) */

	/* Structured logging settings */
	gboolean          structured_logging_enabled;  /* emit JSON log lines (default: FALSE) */
	gchar            *structured_logging_format;   /* "json" or "text" (default: "json") */

	/* Metrics export settings */
	gboolean          metrics_enabled;        /* serve /metrics endpoint (default: FALSE) */
	gchar            *metrics_bind_address;   /* bind address (default: "127.0.0.1") */
	guint16           metrics_port;            /* listen port (default: 9090) */

	/* Admin API settings */
	gboolean          admin_enabled;            /* enable admin API (default: FALSE) */
	gchar            *admin_socket_path;        /* Unix socket path (default: $XDG_RUNTIME_DIR/podomation/admin.sock) */

	/* Secrets management settings */
	gboolean          secrets_enabled;          /* enable secrets management (default: FALSE) */
	gchar            *secrets_provider;         /* provider: "env", "pass", "keyring", "vault" (default: "env") */

	/* Execution tracing */
	gboolean          tracing_enabled;          /* emit trace signals on dispatch (default: FALSE) */
	gchar            *trace_level;              /* "none","normal","verbose","scope-dump" (default: "normal") */
	gchar            *trace_format;             /* "pretty","json","compact" (default: "pretty") */
	gchar            *trace_filter;             /* source:event glob filter (default: NULL = all) */
	gboolean          trace_redact;             /* redact sensitive values (default: TRUE) */
	gsize             trace_max_payload;        /* max variant print bytes (default: 4096) */

	/* State persistence */
	gboolean          state_persistence_enabled;    /* save/restore pod state (default: FALSE) */
	gchar            *state_persistence_path;       /* JSON state file path (default: /var/lib/podomation/state.json) */

	/* Error recovery */
	guint             pod_failure_threshold;         /* consecutive failures before FAILED state (default: 5, 0 = disabled) */
	guint             pod_recovery_interval_seconds; /* seconds to wait before attempting recovery (default: 60) */

	GHashTable       *global_vars;  /* (element-type utf8 utf8) — global variables */
	GHashTable       *pod_vars;     /* (element-type utf8 GHashTable) — pod_name -> {name -> value} */

	/* What the modules: section said that no field above has room for. */
	GHashTable       *module_settings;    /* (element-type utf8 GHashTable) — module -> {key -> value} */
	GHashTable       *module_fields;      /* (element-type utf8 GHashTable) — the same, of what has a field */
	GHashTable       *module_blocks;      /* (element-type utf8) — set of the modules named */
	GHashTable       *module_unresolved;  /* (element-type utf8 GHashTable) — module -> key -> what is wrong */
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

/**
 * pod_config_exchange:
 * @self: a #PodConfig
 * @other: another
 *
 * Gives each of the two all the settings of the other, and the file they
 * were loaded from. For taking over a config that has been loaded and looked
 * at, in the object others know, and for going back to what it was.
 *
 * Since: 1.8.0
 */
void pod_config_exchange(PodConfig *self,
                         PodConfig *other);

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
 * pod_config_get_script_timeout_ms:
 * @self: a #PodConfig
 *
 * How long a script that a handler runs and waits for may take.
 *
 * Under a handler timeout the engine gives up on the handler then and
 * discards its answer, so the script is ended just after: a second later,
 * so that the dispatch is what times out. With that at 0 nothing else
 * bounds the script, and the thread waiting for it is the engine's own
 * loop; modules.process.timeout_seconds, the time a child process may
 * take, does. 0 there waits for ever.
 *
 * Returns: a time budget for the pod_subprocess functions, in
 *   milliseconds, or %POD_SUBPROCESS_NO_TIMEOUT
 */
guint pod_config_get_script_timeout_ms(PodConfig *self);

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
/* Hot reload                                                          */
/* ------------------------------------------------------------------ */

/**
 * pod_config_get_hot_reload_sighup:
 * @self: a #PodConfig
 *
 * Returns: whether SIGHUP triggers a config reload
 */
gboolean pod_config_get_hot_reload_sighup(PodConfig *self);

/**
 * pod_config_set_hot_reload_sighup:
 * @self: a #PodConfig
 * @enabled: %TRUE to enable SIGHUP reload
 */
void pod_config_set_hot_reload_sighup(PodConfig *self, gboolean enabled);

/**
 * pod_config_get_hot_reload_watch_config:
 * @self: a #PodConfig
 *
 * Returns: whether the config file is watched for changes
 */
gboolean pod_config_get_hot_reload_watch_config(PodConfig *self);

/**
 * pod_config_set_hot_reload_watch_config:
 * @self: a #PodConfig
 * @enabled: %TRUE to enable config file watching
 */
void pod_config_set_hot_reload_watch_config(PodConfig *self, gboolean enabled);

/* ------------------------------------------------------------------ */
/* Structured logging                                                  */
/* ------------------------------------------------------------------ */

/**
 * pod_config_get_structured_logging_enabled:
 * @self: a #PodConfig
 *
 * Returns: whether structured (JSON) logging is enabled
 */
gboolean pod_config_get_structured_logging_enabled(PodConfig *self);

/**
 * pod_config_set_structured_logging_enabled:
 * @self: a #PodConfig
 * @enabled: %TRUE to enable structured logging
 */
void pod_config_set_structured_logging_enabled(PodConfig *self, gboolean enabled);

/**
 * pod_config_get_structured_logging_format:
 * @self: a #PodConfig
 *
 * Returns: (transfer none): the structured logging format ("json" or "text")
 */
const gchar *pod_config_get_structured_logging_format(PodConfig *self);

/**
 * pod_config_set_structured_logging_format:
 * @self: a #PodConfig
 * @format: the format string (e.g. "json", "text")
 */
void pod_config_set_structured_logging_format(PodConfig   *self,
                                              const gchar *format);

/* ------------------------------------------------------------------ */
/* Metrics export                                                      */
/* ------------------------------------------------------------------ */

/**
 * pod_config_get_metrics_enabled:
 * @self: a #PodConfig
 *
 * Returns: whether the Prometheus metrics endpoint is enabled
 */
gboolean pod_config_get_metrics_enabled(PodConfig *self);

/**
 * pod_config_set_metrics_enabled:
 * @self: a #PodConfig
 * @enabled: %TRUE to enable the metrics endpoint
 */
void pod_config_set_metrics_enabled(PodConfig *self, gboolean enabled);

/**
 * pod_config_get_metrics_bind_address:
 * @self: a #PodConfig
 *
 * Returns: (transfer none): the metrics bind address
 */
const gchar *pod_config_get_metrics_bind_address(PodConfig *self);

/**
 * pod_config_set_metrics_bind_address:
 * @self: a #PodConfig
 * @address: the bind address string
 */
void pod_config_set_metrics_bind_address(PodConfig   *self,
                                         const gchar *address);

/**
 * pod_config_get_metrics_port:
 * @self: a #PodConfig
 *
 * Returns: the metrics listen port
 */
guint16 pod_config_get_metrics_port(PodConfig *self);

/**
 * pod_config_set_metrics_port:
 * @self: a #PodConfig
 * @port: the port number
 */
void pod_config_set_metrics_port(PodConfig *self, guint16 port);

/* ------------------------------------------------------------------ */
/* Admin API                                                           */
/* ------------------------------------------------------------------ */

/**
 * pod_config_get_admin_enabled:
 * @self: a #PodConfig
 *
 * Returns: whether the admin API is enabled
 */
gboolean pod_config_get_admin_enabled(PodConfig *self);

/**
 * pod_config_set_admin_enabled:
 * @self: a #PodConfig
 * @enabled: %TRUE to enable the admin API
 */
void pod_config_set_admin_enabled(PodConfig *self, gboolean enabled);

/**
 * pod_config_get_admin_socket_path:
 * @self: a #PodConfig
 *
 * Returns: (transfer none): the admin Unix socket path
 */
const gchar *pod_config_get_admin_socket_path(PodConfig *self);

/**
 * pod_config_set_admin_socket_path:
 * @self: a #PodConfig
 * @path: the Unix socket path
 */
void pod_config_set_admin_socket_path(PodConfig   *self,
                                      const gchar *path);

/* ------------------------------------------------------------------ */
/* Secrets management                                                  */
/* ------------------------------------------------------------------ */

/**
 * pod_config_get_secrets_enabled:
 * @self: a #PodConfig
 *
 * Returns: whether secrets management is enabled
 */
gboolean pod_config_get_secrets_enabled(PodConfig *self);

/**
 * pod_config_set_secrets_enabled:
 * @self: a #PodConfig
 * @enabled: %TRUE to enable secrets management
 */
void pod_config_set_secrets_enabled(PodConfig *self, gboolean enabled);

/**
 * pod_config_get_secrets_provider:
 * @self: a #PodConfig
 *
 * Returns: (transfer none): the secrets provider name
 *   ("env", "pass", "keyring", or "vault")
 */
const gchar *pod_config_get_secrets_provider(PodConfig *self);

/**
 * pod_config_set_secrets_provider:
 * @self: a #PodConfig
 * @provider: the provider name (e.g. "env", "pass", "keyring", "vault")
 */
void pod_config_set_secrets_provider(PodConfig   *self,
                                     const gchar *provider);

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

/* ------------------------------------------------------------------ */
/* Execution tracing                                                   */
/* ------------------------------------------------------------------ */

gboolean pod_config_get_tracing_enabled(PodConfig *self);
void     pod_config_set_tracing_enabled(PodConfig *self, gboolean enabled);

/* ------------------------------------------------------------------ */
/* State persistence                                                   */
/* ------------------------------------------------------------------ */

gboolean     pod_config_get_state_persistence_enabled(PodConfig *self);
void         pod_config_set_state_persistence_enabled(PodConfig *self, gboolean enabled);
const gchar *pod_config_get_state_persistence_path(PodConfig *self);
void         pod_config_set_state_persistence_path(PodConfig *self, const gchar *path);

/* ------------------------------------------------------------------ */
/* Error recovery                                                      */
/* ------------------------------------------------------------------ */

guint pod_config_get_pod_failure_threshold(PodConfig *self);
void  pod_config_set_pod_failure_threshold(PodConfig *self, guint threshold);
guint pod_config_get_pod_recovery_interval_seconds(PodConfig *self);
void  pod_config_set_pod_recovery_interval_seconds(PodConfig *self, guint seconds);

/* ------------------------------------------------------------------ */
/* Module settings outside PodModuleConfigs                            */
/* ------------------------------------------------------------------ */

/**
 * pod_config_load_module_file:
 * @self: a #PodConfig
 * @module_name: the module the file configures
 * @path: path to a YAML file
 * @error: (nullable): return location for a #GError
 *
 * Loads @path for one module, as `config_from_file()` and
 * `new_from_config()` do. The file is either a whole config, whose
 * `modules:` section holds @module_name's block, or that block alone.
 *
 * A file with nothing in it for @module_name is an error: it used to be
 * read, applied as nothing but defaults, and reported as a success.
 *
 * Returns: %TRUE on success
 */
gboolean pod_config_load_module_file(PodConfig    *self,
                                     const gchar  *module_name,
                                     const gchar  *path,
                                     GError      **error);

/**
 * pod_config_get_module_settings:
 * @self: a #PodConfig
 * @module_name: the name of the `modules:` block
 *
 * Returns the scalar settings of a module's block that #PodModuleConfigs
 * has no field for, `enabled` excepted. pod_module_configure() applies
 * each to the module's property of that name and reports the rest.
 *
 * Returns: (transfer none) (nullable) (element-type utf8 utf8): the
 *   settings, or %NULL when there are none
 */
GHashTable *pod_config_get_module_settings(PodConfig   *self,
                                           const gchar *module_name);

/**
 * pod_config_get_module_fields:
 * @self: a #PodConfig
 * @module_name: the name of the `modules:` block
 *
 * Returns the scalar settings of a module's block that #PodModuleConfigs
 * does have a field for. A module that has no configure() of its own
 * never looks at those fields, so pod_module_configure() treats these as
 * it does pod_config_get_module_settings() for such a module.
 *
 * Returns: (transfer none) (nullable) (element-type utf8 utf8): the
 *   settings, or %NULL when there are none
 */
GHashTable *pod_config_get_module_fields(PodConfig   *self,
                                         const gchar *module_name);

/**
 * pod_config_get_module_blocks:
 * @self: a #PodConfig
 *
 * Returns the names of the blocks under `modules:`, those with
 * `enabled: false` excepted, so that one naming no module can be told.
 *
 * Returns: (transfer none) (nullable) (element-type utf8 utf8): a set of
 *   names, or %NULL when there are none
 */
GHashTable *pod_config_get_module_blocks(PodConfig *self);

/**
 * POD_CONFIG_VARIABLE_NOT_SET:
 *
 * What is wrong with a setting whose `${NAME}` is unset or empty, as it
 * goes on from the setting's name.
 */
#define POD_CONFIG_VARIABLE_NOT_SET \
	"names an environment variable that is not set"

/**
 * pod_config_get_unresolved_settings:
 * @self: a #PodConfig
 * @module_name: the name of the `modules:` block
 *
 * Returns the keys of a module's block whose value came to nothing, and
 * what is wrong with each: it names an environment variable that is unset
 * or empty, or, for a credential and for a key no field holds, there is no
 * value or more than one. An empty string in quotes is a value.
 *
 * Returns: (transfer none) (nullable) (element-type utf8 utf8): what is
 *   wrong by key, or %NULL when there are none
 */
GHashTable *pod_config_get_unresolved_settings(PodConfig   *self,
                                               const gchar *module_name);

/**
 * pod_config_expand_setting:
 * @name: the setting's name
 * @value: (nullable): its value as written
 * @unresolved: (out) (optional): whether a variable in it was unset or empty
 *
 * Expands `${VAR}` in a module setting from the environment. An inbound
 * credential with any part missing comes back empty, never as what is
 * left of it: the rest is in the config file, not a secret.
 *
 * Returns: (transfer full) (nullable): the value to use
 */
gchar *pod_config_expand_setting(const gchar *name,
                                 const gchar *value,
                                 gboolean    *unresolved);

/**
 * pod_config_setting_is_inbound_credential:
 * @name: a setting's name, with dashes or underscores
 *
 * Whether a setting is what a listener checks its callers against: a
 * webhook's signing secret or public key, or basic authentication. A
 * listener told to use one it does not have must not start.
 *
 * Returns: %TRUE for such a setting
 */
gboolean pod_config_setting_is_inbound_credential(const gchar *name);

G_END_DECLS
