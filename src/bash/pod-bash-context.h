/*
 * pod-bash-context.h - Runtime context for bash handler scripts
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * Provides the context structure and API for executing inline bash
 * code within podomation.  Unlike crispy (which compiles C to .so),
 * the bash module spawns a subprocess and communicates event data,
 * scope, and parameters via environment variables.  Results are
 * parsed from the script's stdout as key=value lines.
 */

#pragma once

#include <glib.h>
#include <glib-object.h>
#include <gio/gio.h>

G_BEGIN_DECLS

/**
 * PodBashContext:
 *
 * Opaque runtime context for a bash handler invocation.
 * Access fields exclusively through the accessor functions below.
 */
typedef struct _PodBashContext PodBashContext;

/* ------------------------------------------------------------------ */
/*  Event data                                                        */
/* ------------------------------------------------------------------ */

/**
 * pod_bash_context_get_event_data:
 * @ctx: a #PodBashContext
 *
 * Returns the raw #GVariant event data from the triggering event.
 *
 * Returns: (transfer none) (nullable): the event data
 */
GVariant *pod_bash_context_get_event_data(PodBashContext *ctx);

/* ------------------------------------------------------------------ */
/*  Scope                                                              */
/* ------------------------------------------------------------------ */

/**
 * pod_bash_context_get_scope:
 * @ctx: a #PodBashContext
 *
 * Returns the scope hash table (result_name -> GVariant*).
 *
 * Returns: (transfer none) (nullable): the scope table
 */
GHashTable *pod_bash_context_get_scope(PodBashContext *ctx);

/* ------------------------------------------------------------------ */
/*  Parameters                                                         */
/* ------------------------------------------------------------------ */

/**
 * pod_bash_context_get_params:
 * @ctx: a #PodBashContext
 *
 * Returns the raw #GVariant params.
 *
 * Returns: (transfer none) (nullable): the params GVariant
 */
GVariant *pod_bash_context_get_params(PodBashContext *ctx);

/* ------------------------------------------------------------------ */
/*  Engine / module back-pointers                                      */
/* ------------------------------------------------------------------ */

/**
 * pod_bash_context_get_engine:
 * @ctx: a #PodBashContext
 *
 * Returns the engine back-pointer.
 *
 * Returns: (transfer none) (nullable): the engine
 */
gpointer pod_bash_context_get_engine(PodBashContext *ctx);

/**
 * pod_bash_context_get_module:
 * @ctx: a #PodBashContext
 *
 * Returns the module back-pointer.
 *
 * Returns: (transfer none) (nullable): the module
 */
gpointer pod_bash_context_get_module(PodBashContext *ctx);

/* ------------------------------------------------------------------ */
/*  Source config                                                       */
/* ------------------------------------------------------------------ */

/**
 * pod_bash_context_get_source_config:
 * @ctx: a #PodBashContext
 *
 * Returns the source configuration hash table.
 *
 * Returns: (transfer none) (nullable): the source config
 */
GHashTable *pod_bash_context_get_source_config(PodBashContext *ctx);

/* ------------------------------------------------------------------ */
/*  Results                                                            */
/* ------------------------------------------------------------------ */

/**
 * pod_bash_context_set_result:
 * @ctx: a #PodBashContext
 * @key: field name in the result dict
 * @value: field value (string)
 *
 * Adds a key-value pair to the handler result.
 */
void pod_bash_context_set_result(PodBashContext *ctx,
                                 const gchar    *key,
                                 const gchar    *value);

/**
 * pod_bash_context_get_result:
 * @ctx: a #PodBashContext
 * @key: field name to look up
 *
 * Returns a previously set result value.
 *
 * Returns: (transfer none) (nullable): the result value
 */
const gchar *pod_bash_context_get_result(PodBashContext *ctx,
                                         const gchar    *key);

/**
 * pod_bash_build_result:
 * @ctx: a #PodBashContext
 *
 * Builds the accumulated result dict as a #GVariant of type `a{sv}`.
 *
 * Returns: (transfer full) (nullable): the result dict, or %NULL
 *   if no results were set
 */
GVariant *pod_bash_build_result(PodBashContext *ctx);

/* ------------------------------------------------------------------ */
/*  Environment export                                                 */
/* ------------------------------------------------------------------ */

/**
 * pod_bash_context_export_env:
 * @ctx: a #PodBashContext
 *
 * Creates a %NULL-terminated environment variable array suitable for
 * passing as the envp argument to g_spawn_async() or similar.  The
 * array includes the current process environment plus:
 *
 *   - POD_EVENT_DATA_<KEY>=<value>  for each field in event_data
 *   - POD_PARAM_<KEY>=<value>       for each handler parameter
 *   - POD_SCOPE_<RESULT>_<FIELD>=<value> for each scope variable
 *
 * All GVariant values are serialized as strings.
 *
 * Returns: (transfer full): a %NULL-terminated string array.
 *   Free with g_strfreev().
 */
gchar **pod_bash_context_export_env(PodBashContext *ctx);

/* ------------------------------------------------------------------ */
/*  Output parsing                                                     */
/* ------------------------------------------------------------------ */

/**
 * pod_bash_context_parse_output:
 * @ctx: a #PodBashContext
 * @stdout_text: the captured stdout from the bash subprocess
 *
 * Parses key=value lines from stdout into the results hash table.
 * Lines that do not contain '=' are silently ignored.  Leading and
 * trailing whitespace on keys and values is stripped.
 */
void pod_bash_context_parse_output(PodBashContext *ctx,
                                   const gchar    *stdout_text);

/* ------------------------------------------------------------------ */
/*  Internal construction (used by the bash module, not user code)     */
/* ------------------------------------------------------------------ */

#ifdef POD_COMPILATION

/**
 * _PodBashContext:
 *
 * Internal layout of the context.  Only visible inside libpodomation.
 */
struct _PodBashContext
{
	/* Event data from the triggering event */
	GVariant        *event_data;      /* unowned, may be NULL */

	/* Scope: result_name (gchar*) -> GVariant* */
	GHashTable      *scope;           /* unowned, may be NULL */

	/* Handler parameters */
	GVariant        *params;          /* unowned, may be NULL */

	/* Result accumulator: key (gchar*) -> value (gchar*) */
	GHashTable      *results;         /* owned */

	/* Back-pointer to engine */
	gpointer         engine;          /* unowned, PodEngine* or NULL */

	/* Back-pointer to the module */
	gpointer         module;          /* unowned, PodBashModule* or NULL */

	/* Source config: key (gchar*) -> value (gchar*) */
	GHashTable      *source_config;   /* unowned, may be NULL */

	/* Source run flag (volatile for thread safety) */
	volatile gint    source_running;

	/* Main context for thread-safe dispatch from source threads */
	GMainContext    *dispatch_context; /* unowned, may be NULL */
};

/**
 * pod_bash_context_new: (skip)
 *
 * Internal module constructor. The engine populates borrowed runtime handles
 * before invocation; language bindings cannot construct a valid context.
 */
PodBashContext *pod_bash_context_new        (void);
void            pod_bash_context_free       (PodBashContext *ctx);

void pod_bash_context_set_event_data (PodBashContext *ctx,
                                      GVariant       *event_data);
void pod_bash_context_set_scope      (PodBashContext *ctx,
                                      GHashTable     *scope);
void pod_bash_context_set_params     (PodBashContext *ctx,
                                      GVariant       *params);
void pod_bash_context_set_engine     (PodBashContext *ctx,
                                      gpointer        engine);
void pod_bash_context_set_module     (PodBashContext *ctx,
                                      gpointer        module);
void pod_bash_context_set_source_config    (PodBashContext *ctx,
                                            GHashTable     *config);
void pod_bash_context_set_dispatch_context (PodBashContext *ctx,
                                            GMainContext   *context);

#endif /* POD_COMPILATION */

G_END_DECLS
