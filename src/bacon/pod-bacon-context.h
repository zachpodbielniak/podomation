/*
 * pod-bacon-context.h - Runtime context for user bacon scripts
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * This header is the primary API surface for C code executed within
 * podomation via the bacon module.  It is designed to be included
 * by user-authored .c files (both inline blocks and bacon-include
 * scripts).  All symbols declared here are resolved at runtime from
 * the host podomation process via -Wl,--export-dynamic.
 *
 * User code compiled by the bacon module can access:
 *   - Event data from the triggering event
 *   - Captured result variables in the current scope
 *   - Handler parameters passed from the DSL
 *   - Logging through the podomation structured log
 *   - The ability to fire custom events back into the engine
 *   - Source lifecycle control (for bacon source scripts)
 */

#pragma once

#include <glib.h>
#include <glib-object.h>
#include <gio/gio.h>

G_BEGIN_DECLS

/**
 * PodBaconContext:
 *
 * Opaque runtime context passed to every bacon entry point.
 * Access fields exclusively through the accessor functions below.
 *
 * The context is stack-allocated by the bacon module before calling
 * user code and is only valid for the duration of that call.
 */
typedef struct _PodBaconContext PodBaconContext;

/**
 * PodBaconEntryFunc:
 * @ctx: the runtime context
 *
 * Signature of the entry point that the bacon module looks up
 * after compiling an inline block or bacon fn.
 *
 * Returns: 0 on success, non-zero on failure
 */
typedef gint (*PodBaconEntryFunc)(PodBaconContext *ctx);

/**
 * PodBaconSourceRunFunc:
 * @ctx: the runtime context
 *
 * Signature of the entry point for a bacon source script.
 * The function should loop until pod_bacon_source_should_run()
 * returns %FALSE.
 */
typedef void (*PodBaconSourceRunFunc)(PodBaconContext *ctx);

/**
 * pod_bacon_ctx:
 *
 * Convenience macro that expands to the implicit context variable
 * name used by the code scaffold.  In user code wrapped by the
 * bacon module the context is always named `__ctx`.
 *
 * Example:
 * |[<!-- language="C" -->
 * PodBaconContext *ctx = pod_bacon_ctx();
 * pod_bacon_log_info(ctx, "hello");
 * ]|
 */
#define pod_bacon_ctx()  (__ctx)

/**
 * POD_BACON_HANDLER:
 * @_name: handler name (must be a valid C identifier)
 *
 * Convenience macro for defining a handler in a bacon-include file.
 * Expands to the correctly-named, exported function signature.
 *
 * Example:
 * |[<!-- language="C" -->
 * POD_BACON_HANDLER(check_health)
 * {
 *     PodBaconContext *ctx = pod_bacon_ctx();
 *     pod_bacon_set_result(ctx, "status", "ok");
 *     return 0;
 * }
 * ]|
 */
#define POD_BACON_HANDLER(_name) \
	G_MODULE_EXPORT gint \
	pod_bacon_fn_##_name(PodBaconContext *__ctx)

/**
 * POD_BACON_SOURCE_EVENTS:
 * @...: NULL-terminated list of event name string literals
 *
 * Declares the events a bacon source script can fire.
 * Must appear at file scope in a bacon-source .c file.
 *
 * Example:
 * |[<!-- language="C" -->
 * POD_BACON_SOURCE_EVENTS("on_data", "on_disconnect")
 * ]|
 */
#define POD_BACON_SOURCE_EVENTS(...) \
	G_MODULE_EXPORT const gchar *pod_bacon_source_events[] = \
		{ __VA_ARGS__, NULL };

/* ------------------------------------------------------------------ */
/*  Event data                                                        */
/* ------------------------------------------------------------------ */

/**
 * pod_bacon_get_event_data:
 * @ctx: a #PodBaconContext
 *
 * Returns the raw #GVariant event data from the event that triggered
 * this handler.  May be %NULL if no data was attached.
 *
 * Returns: (transfer none) (nullable): the event data
 */
GVariant *pod_bacon_get_event_data(PodBaconContext *ctx);

/**
 * pod_bacon_get_event_field:
 * @ctx: a #PodBaconContext
 * @field: the field name to look up
 *
 * Convenience helper that extracts a string field from the event
 * data dict.  Returns %NULL if the field is missing or event_data
 * is not a dict.
 *
 * Returns: (transfer none) (nullable): the field value as a string
 */
const gchar *pod_bacon_get_event_field(PodBaconContext *ctx,
                                       const gchar     *field);

/* ------------------------------------------------------------------ */
/*  Scope / result variables                                          */
/* ------------------------------------------------------------------ */

/**
 * pod_bacon_get_var:
 * @ctx: a #PodBaconContext
 * @result_name: name of the captured result (the identifier after "res")
 * @field: field within that result to extract
 *
 * Reads a captured result variable from the current event scope.
 *
 * Returns: (transfer none) (nullable): the field value as a string
 */
const gchar *pod_bacon_get_var(PodBaconContext *ctx,
                               const gchar     *result_name,
                               const gchar     *field);

/**
 * pod_bacon_get_scope:
 * @ctx: a #PodBaconContext
 *
 * Returns the full scope hash table (result_name -> GVariant*).
 * Useful for advanced iteration.  Do not modify the table.
 *
 * Returns: (transfer none) (nullable): the scope table
 */
GHashTable *pod_bacon_get_scope(PodBaconContext *ctx);

/* ------------------------------------------------------------------ */
/*  Handler parameters                                                */
/* ------------------------------------------------------------------ */

/**
 * pod_bacon_get_param:
 * @ctx: a #PodBaconContext
 * @name: parameter name (or positional index as string "0", "1", ...)
 *
 * Reads a handler parameter by name.  For positional params, use
 * pod_bacon_get_param_at().
 *
 * Returns: (transfer none) (nullable): the parameter value
 */
const gchar *pod_bacon_get_param(PodBaconContext *ctx,
                                 const gchar     *name);

/**
 * pod_bacon_get_param_at:
 * @ctx: a #PodBaconContext
 * @index: zero-based parameter index
 *
 * Reads a positional handler parameter by index.
 *
 * Returns: (transfer none) (nullable): the parameter value
 */
const gchar *pod_bacon_get_param_at(PodBaconContext *ctx,
                                    guint            index);

/**
 * pod_bacon_get_param_count:
 * @ctx: a #PodBaconContext
 *
 * Returns the number of parameters passed to this handler.
 *
 * Returns: parameter count
 */
guint pod_bacon_get_param_count(PodBaconContext *ctx);

/**
 * pod_bacon_get_params:
 * @ctx: a #PodBaconContext
 *
 * Returns the raw #GVariant params tuple.
 *
 * Returns: (transfer none) (nullable): the params GVariant
 */
GVariant *pod_bacon_get_params(PodBaconContext *ctx);

/* ------------------------------------------------------------------ */
/*  Results                                                           */
/* ------------------------------------------------------------------ */

/**
 * pod_bacon_set_result:
 * @ctx: a #PodBaconContext
 * @key: field name in the result dict
 * @value: field value (string)
 *
 * Adds a key-value pair to the handler result that will be returned
 * to the podomation scope.
 */
void pod_bacon_set_result(PodBaconContext *ctx,
                          const gchar     *key,
                          const gchar     *value);

/**
 * pod_bacon_build_result:
 * @ctx: a #PodBaconContext
 *
 * Builds and returns the accumulated result dict as a #GVariant
 * of type `a{sv}`.
 *
 * Returns: (transfer full) (nullable): the result dict, or %NULL
 *   if no results were set
 */
GVariant *pod_bacon_build_result(PodBaconContext *ctx);

/* ------------------------------------------------------------------ */
/*  Logging                                                           */
/* ------------------------------------------------------------------ */

/**
 * pod_bacon_log_info:
 * pod_bacon_log_warning:
 * pod_bacon_log_error:
 * pod_bacon_log_debug:
 * @ctx: a #PodBaconContext
 * @fmt: printf-style format string
 * @...: format arguments
 *
 * Logs a message through the podomation structured logging system
 * at the indicated severity level.
 */
void pod_bacon_log_info   (PodBaconContext *ctx,
                           const gchar     *fmt, ...) G_GNUC_PRINTF(2, 3);
void pod_bacon_log_warning(PodBaconContext *ctx,
                           const gchar     *fmt, ...) G_GNUC_PRINTF(2, 3);
void pod_bacon_log_error  (PodBaconContext *ctx,
                           const gchar     *fmt, ...) G_GNUC_PRINTF(2, 3);
void pod_bacon_log_debug  (PodBaconContext *ctx,
                           const gchar     *fmt, ...) G_GNUC_PRINTF(2, 3);

/* ------------------------------------------------------------------ */
/*  Custom events                                                     */
/* ------------------------------------------------------------------ */

/**
 * pod_bacon_fire_event:
 * @ctx: a #PodBaconContext
 * @event_name: the event name to fire (e.g. "on_custom")
 * @...: NULL-terminated key/value pairs (const gchar *key,
 *       const gchar *value, ..., NULL)
 *
 * Fires a custom event back into the podomation engine.  The event
 * data is built from the variadic key-value pairs.
 *
 * Example:
 * |[<!-- language="C" -->
 * pod_bacon_fire_event(ctx, "on_data",
 *     "payload", buffer,
 *     "length", len_str,
 *     NULL);
 * ]|
 */
void pod_bacon_fire_event(PodBaconContext *ctx,
                          const gchar     *event_name,
                          ...) G_GNUC_NULL_TERMINATED;

/* ------------------------------------------------------------------ */
/*  Source lifecycle                                                   */
/* ------------------------------------------------------------------ */

/**
 * pod_bacon_source_should_run:
 * @ctx: a #PodBaconContext
 *
 * Returns %TRUE while the bacon source should continue its event
 * loop.  Becomes %FALSE when the engine requests shutdown.
 *
 * Returns: %TRUE if the source should keep running
 */
gboolean pod_bacon_source_should_run(PodBaconContext *ctx);

/**
 * pod_bacon_source_get_config:
 * @ctx: a #PodBaconContext
 * @key: configuration key
 *
 * Reads a configuration value from the source's declaration block.
 *
 * Returns: (transfer none) (nullable): the config value
 */
const gchar *pod_bacon_source_get_config(PodBaconContext *ctx,
                                         const gchar     *key);

/**
 * pod_bacon_context_get_source_running:
 * @ctx: a #PodBaconContext
 *
 * Returns the current value of the source_running flag.
 * Thread-safe (uses atomic read).
 *
 * Returns: non-zero if the source is running
 */
gint pod_bacon_context_get_source_running(PodBaconContext *ctx);

/**
 * pod_bacon_context_set_source_running:
 * @ctx: a #PodBaconContext
 * @running: %TRUE to mark the source as running
 *
 * Sets the source_running flag.  Thread-safe (uses atomic write).
 */
void pod_bacon_context_set_source_running(PodBaconContext *ctx,
                                          gboolean         running);

/**
 * pod_bacon_context_fire_event:
 * @ctx: a #PodBaconContext
 * @event_name: the event name to fire
 * @event_data: (nullable): the event data as a #GVariant
 *
 * Fires a pre-built event back into the podomation engine.
 * If a dispatch context is set, the emission is marshalled
 * to that context via an idle source.
 */
void pod_bacon_context_fire_event(PodBaconContext *ctx,
                                  const gchar     *event_name,
                                  GVariant        *event_data);

/* ------------------------------------------------------------------ */
/*  Internal construction (used by the bacon module, not user code)   */
/* ------------------------------------------------------------------ */

#ifdef POD_COMPILATION

/**
 * _PodBaconContext:
 *
 * Internal layout of the context.  Only visible inside libpodomation.
 */
struct _PodBaconContext
{
	/* Event data from the triggering event */
	GVariant        *event_data;    /* unowned, may be NULL */

	/* Scope: result_name (gchar*) -> GVariant* */
	GHashTable      *scope;         /* unowned, may be NULL */

	/* Handler parameters */
	GVariant        *params;        /* unowned, may be NULL */

	/* Result accumulator: key (gchar*) -> value (gchar*) */
	GHashTable      *results;       /* owned */

	/* Back-pointer to engine for firing events */
	gpointer         engine;        /* unowned, PodEngine* or NULL */

	/* Back-pointer to the module for signal emission */
	gpointer         module;        /* unowned, PodBaconModule* or NULL */

	/* Source config: key (gchar*) -> value (gchar*) */
	GHashTable      *source_config; /* unowned, may be NULL */

	/* Source run flag (volatile for thread safety) */
	volatile gint    source_running;

	/* Main context for thread-safe event dispatch from source threads.
	 * When non-NULL, pod_bacon_fire_event() marshals to this context
	 * via an idle source instead of emitting directly. */
	GMainContext    *dispatch_context; /* unowned, may be NULL */
};

/**
 * pod_bacon_context_new: (skip)
 *
 * Internal module constructor. The engine populates borrowed runtime handles
 * before invocation; language bindings cannot construct a valid context.
 */
PodBaconContext *pod_bacon_context_new        (void);
void             pod_bacon_context_free       (PodBaconContext *ctx);

void pod_bacon_context_set_event_data (PodBaconContext *ctx,
                                       GVariant        *event_data);
void pod_bacon_context_set_scope      (PodBaconContext *ctx,
                                       GHashTable      *scope);
void pod_bacon_context_set_params     (PodBaconContext *ctx,
                                       GVariant        *params);
void pod_bacon_context_set_engine     (PodBaconContext *ctx,
                                       gpointer         engine);
void pod_bacon_context_set_module     (PodBaconContext *ctx,
                                       gpointer         module);
void pod_bacon_context_set_source_config   (PodBaconContext *ctx,
                                            GHashTable      *config);
void pod_bacon_context_set_dispatch_context(PodBaconContext *ctx,
                                            GMainContext    *context);

#endif /* POD_COMPILATION */

G_END_DECLS
