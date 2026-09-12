/*
 * pod-crispy-context.h - Runtime context for user crispy scripts
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * This header is the primary API surface for C code executed within
 * podomation via the crispy module.  It is designed to be included
 * by user-authored .c files (both inline blocks and crispy-include
 * scripts).  All symbols declared here are resolved at runtime from
 * the host podomation process via -Wl,--export-dynamic.
 *
 * User code compiled by the crispy module can access:
 *   - Event data from the triggering event
 *   - Captured result variables in the current scope
 *   - Handler parameters passed from the DSL
 *   - Logging through the podomation structured log
 *   - The ability to fire custom events back into the engine
 *   - Source lifecycle control (for crispy source scripts)
 */

#pragma once

#include <glib.h>
#include <glib-object.h>
#include <gio/gio.h>

G_BEGIN_DECLS

/**
 * PodCrispyContext:
 *
 * Opaque runtime context passed to every crispy entry point.
 * Access fields exclusively through the accessor functions below.
 *
 * The context is stack-allocated by the crispy module before calling
 * user code and is only valid for the duration of that call.
 */
typedef struct _PodCrispyContext PodCrispyContext;

/**
 * PodCrispyEntryFunc:
 * @ctx: the runtime context
 *
 * Signature of the entry point that the crispy module looks up
 * after compiling an inline block or crispy fn.
 *
 * Returns: 0 on success, non-zero on failure
 */
typedef gint (*PodCrispyEntryFunc)(PodCrispyContext *ctx);

/**
 * PodCrispySourceRunFunc:
 * @ctx: the runtime context
 *
 * Signature of the entry point for a crispy source script.
 * The function should loop until pod_crispy_source_should_run()
 * returns %FALSE.
 */
typedef void (*PodCrispySourceRunFunc)(PodCrispyContext *ctx);

/**
 * pod_crispy_ctx:
 *
 * Convenience macro that expands to the implicit context variable
 * name used by the code scaffold.  In user code wrapped by the
 * crispy module the context is always named `__ctx`.
 *
 * Example:
 * |[<!-- language="C" -->
 * PodCrispyContext *ctx = pod_crispy_ctx();
 * pod_crispy_log_info(ctx, "hello");
 * ]|
 */
#define pod_crispy_ctx()  (__ctx)

/**
 * POD_CRISPY_HANDLER:
 * @_name: handler name (must be a valid C identifier)
 *
 * Convenience macro for defining a handler in a crispy-include file.
 * Expands to the correctly-named, exported function signature.
 *
 * Example:
 * |[<!-- language="C" -->
 * POD_CRISPY_HANDLER(check_health)
 * {
 *     PodCrispyContext *ctx = pod_crispy_ctx();
 *     pod_crispy_set_result(ctx, "status", "ok");
 *     return 0;
 * }
 * ]|
 */
#define POD_CRISPY_HANDLER(_name) \
    G_MODULE_EXPORT gint \
    pod_crispy_fn_##_name(PodCrispyContext *__ctx)

/**
 * POD_CRISPY_SOURCE_EVENTS:
 * @...: NULL-terminated list of event name string literals
 *
 * Declares the events a crispy source script can fire.
 * Must appear at file scope in a crispy-source .c file.
 *
 * Example:
 * |[<!-- language="C" -->
 * POD_CRISPY_SOURCE_EVENTS("on_data", "on_disconnect")
 * ]|
 */
#define POD_CRISPY_SOURCE_EVENTS(...) \
    G_MODULE_EXPORT const gchar *pod_crispy_source_events[] = \
        { __VA_ARGS__, NULL };

/* ------------------------------------------------------------------ */
/*  Event data                                                        */
/* ------------------------------------------------------------------ */

/**
 * pod_crispy_get_event_data:
 * @ctx: a #PodCrispyContext
 *
 * Returns the raw #GVariant event data from the event that triggered
 * this handler.  May be %NULL if no data was attached.
 *
 * Returns: (transfer none) (nullable): the event data
 */
GVariant *pod_crispy_get_event_data(PodCrispyContext *ctx);

/**
 * pod_crispy_get_event_field:
 * @ctx: a #PodCrispyContext
 * @field: the field name to look up
 *
 * Convenience helper that extracts a string field from the event
 * data dict.  Returns %NULL if the field is missing or event_data
 * is not a dict.
 *
 * Returns: (transfer none) (nullable): the field value as a string
 */
const gchar *pod_crispy_get_event_field(PodCrispyContext *ctx,
                                        const gchar      *field);

/* ------------------------------------------------------------------ */
/*  Scope / result variables                                          */
/* ------------------------------------------------------------------ */

/**
 * pod_crispy_get_var:
 * @ctx: a #PodCrispyContext
 * @result_name: name of the captured result (the identifier after "res")
 * @field: field within that result to extract
 *
 * Reads a captured result variable from the current event scope.
 * For example, if the DSL has `res health := ... => network->http_get(...)`,
 * call `pod_crispy_get_var(ctx, "health", "status_code")`.
 *
 * Returns: (transfer none) (nullable): the field value as a string
 */
const gchar *pod_crispy_get_var(PodCrispyContext *ctx,
                                const gchar      *result_name,
                                const gchar      *field);

/**
 * pod_crispy_get_scope:
 * @ctx: a #PodCrispyContext
 *
 * Returns the full scope hash table (result_name → GVariant*).
 * Useful for advanced iteration.  Do not modify the table.
 *
 * Returns: (transfer none) (nullable): the scope table
 */
GHashTable *pod_crispy_get_scope(PodCrispyContext *ctx);

/* ------------------------------------------------------------------ */
/*  Handler parameters                                                */
/* ------------------------------------------------------------------ */

/**
 * pod_crispy_get_param:
 * @ctx: a #PodCrispyContext
 * @name: parameter name (or positional index as string "0", "1", ...)
 *
 * Reads a handler parameter by name.  For positional params, use
 * pod_crispy_get_param_at().
 *
 * Returns: (transfer none) (nullable): the parameter value
 */
const gchar *pod_crispy_get_param(PodCrispyContext *ctx,
                                  const gchar      *name);

/**
 * pod_crispy_get_param_at:
 * @ctx: a #PodCrispyContext
 * @index: zero-based parameter index
 *
 * Reads a positional handler parameter by index.
 *
 * Returns: (transfer none) (nullable): the parameter value
 */
const gchar *pod_crispy_get_param_at(PodCrispyContext *ctx,
                                     guint             index);

/**
 * pod_crispy_get_param_count:
 * @ctx: a #PodCrispyContext
 *
 * Returns the number of parameters passed to this handler.
 *
 * Returns: parameter count
 */
guint pod_crispy_get_param_count(PodCrispyContext *ctx);

/**
 * pod_crispy_get_params:
 * @ctx: a #PodCrispyContext
 *
 * Returns the raw #GVariant params tuple.
 *
 * Returns: (transfer none) (nullable): the params GVariant
 */
GVariant *pod_crispy_get_params(PodCrispyContext *ctx);

/* ------------------------------------------------------------------ */
/*  Results                                                           */
/* ------------------------------------------------------------------ */

/**
 * pod_crispy_set_result:
 * @ctx: a #PodCrispyContext
 * @key: field name in the result dict
 * @value: field value (string)
 *
 * Adds a key-value pair to the handler result that will be returned
 * to the podomation scope.  Call multiple times to build a dict
 * with several fields.
 */
void pod_crispy_set_result(PodCrispyContext *ctx,
                           const gchar      *key,
                           const gchar      *value);

/**
 * pod_crispy_build_result:
 * @ctx: a #PodCrispyContext
 *
 * Builds and returns the accumulated result dict as a #GVariant
 * of type `a{sv}`.  Called internally by the crispy module after
 * the user function returns.  User code does not normally need
 * to call this.
 *
 * Returns: (transfer full) (nullable): the result dict, or %NULL
 *   if no results were set
 */
GVariant *pod_crispy_build_result(PodCrispyContext *ctx);

/* ------------------------------------------------------------------ */
/*  Logging                                                           */
/* ------------------------------------------------------------------ */

/**
 * pod_crispy_log_info:
 * pod_crispy_log_warning:
 * pod_crispy_log_error:
 * pod_crispy_log_debug:
 * @ctx: a #PodCrispyContext
 * @fmt: printf-style format string
 * @...: format arguments
 *
 * Logs a message through the podomation structured logging system
 * at the indicated severity level.
 */
void pod_crispy_log_info   (PodCrispyContext *ctx,
                            const gchar      *fmt, ...) G_GNUC_PRINTF(2, 3);
void pod_crispy_log_warning(PodCrispyContext *ctx,
                            const gchar      *fmt, ...) G_GNUC_PRINTF(2, 3);
void pod_crispy_log_error  (PodCrispyContext *ctx,
                            const gchar      *fmt, ...) G_GNUC_PRINTF(2, 3);
void pod_crispy_log_debug  (PodCrispyContext *ctx,
                            const gchar      *fmt, ...) G_GNUC_PRINTF(2, 3);

/* ------------------------------------------------------------------ */
/*  Custom events                                                     */
/* ------------------------------------------------------------------ */

/**
 * pod_crispy_fire_event:
 * @ctx: a #PodCrispyContext
 * @event_name: the event name to fire (e.g. "on_custom")
 * @...: NULL-terminated key/value pairs (const gchar *key,
 *       const gchar *value, ..., NULL)
 *
 * Fires a custom event back into the podomation engine.  The event
 * data is built from the variadic key-value pairs.  This allows
 * user C code to act as an event source.
 *
 * Example:
 * |[<!-- language="C" -->
 * pod_crispy_fire_event(ctx, "on_data",
 *     "payload", buffer,
 *     "length", len_str,
 *     NULL);
 * ]|
 */
void pod_crispy_fire_event(PodCrispyContext *ctx,
                           const gchar      *event_name,
                           ...) G_GNUC_NULL_TERMINATED;

/* ------------------------------------------------------------------ */
/*  Source lifecycle                                                   */
/* ------------------------------------------------------------------ */

/**
 * pod_crispy_source_should_run:
 * @ctx: a #PodCrispyContext
 *
 * Returns %TRUE while the crispy source should continue its event
 * loop.  Becomes %FALSE when the engine requests shutdown.
 *
 * Returns: %TRUE if the source should keep running
 */
gboolean pod_crispy_source_should_run(PodCrispyContext *ctx);

/**
 * pod_crispy_source_get_config:
 * @ctx: a #PodCrispyContext
 * @key: configuration key
 *
 * Reads a configuration value from the source's declaration block.
 * For `crispy source "file.c" as name { port = "/dev/ttyUSB0"; }`,
 * calling `pod_crispy_source_get_config(ctx, "port")` returns
 * `"/dev/ttyUSB0"`.
 *
 * Returns: (transfer none) (nullable): the config value
 */
const gchar *pod_crispy_source_get_config(PodCrispyContext *ctx,
                                          const gchar      *key);

/* ------------------------------------------------------------------ */
/*  Internal construction (used by the crispy module, not user code)   */
/* ------------------------------------------------------------------ */

#ifdef POD_COMPILATION

/**
 * _PodCrispyContext:
 *
 * Internal layout of the context.  Only visible inside libpodomation.
 */
struct _PodCrispyContext
{
    /* Event data from the triggering event */
    GVariant        *event_data;    /* unowned, may be NULL */

    /* Scope: result_name (gchar*) → GVariant* */
    GHashTable      *scope;         /* unowned, may be NULL */

    /* Handler parameters */
    GVariant        *params;        /* unowned, may be NULL */

    /* Result accumulator: key (gchar*) → value (gchar*) */
    GHashTable      *results;       /* owned */

    /* Back-pointer to engine for firing events */
    gpointer         engine;        /* unowned, PodEngine* or NULL */

    /* Back-pointer to the module for signal emission */
    gpointer         module;        /* unowned, PodCrispyModule* or NULL */

    /* Source config: key (gchar*) → value (gchar*) */
    GHashTable      *source_config; /* unowned, may be NULL */

    /* Source run flag (volatile for thread safety) */
    volatile gint    source_running;

    /* Main context for thread-safe event dispatch from source threads.
     * When non-NULL, pod_crispy_fire_event() marshals to this context
     * via an idle source instead of emitting directly. */
    GMainContext    *dispatch_context; /* unowned, may be NULL */
};

/**
 * pod_crispy_context_new: (skip)
 *
 * Internal module constructor. The engine populates borrowed runtime handles
 * before invocation; language bindings cannot construct a valid context.
 */
PodCrispyContext *pod_crispy_context_new        (void);
void              pod_crispy_context_free       (PodCrispyContext *ctx);

void pod_crispy_context_set_event_data (PodCrispyContext *ctx,
                                        GVariant         *event_data);
void pod_crispy_context_set_scope      (PodCrispyContext *ctx,
                                        GHashTable       *scope);
void pod_crispy_context_set_params     (PodCrispyContext *ctx,
                                        GVariant         *params);
void pod_crispy_context_set_engine     (PodCrispyContext *ctx,
                                        gpointer          engine);
void pod_crispy_context_set_module     (PodCrispyContext *ctx,
                                        gpointer          module);
void pod_crispy_context_set_source_config(PodCrispyContext *ctx,
                                          GHashTable       *config);
void pod_crispy_context_set_source_running(PodCrispyContext *ctx,
                                           gboolean          running);
void pod_crispy_context_set_dispatch_context(PodCrispyContext *ctx,
                                             GMainContext     *context);

#endif /* POD_COMPILATION */

/**
 * pod_crispy_default_cc_flags:
 * @include_path: (nullable): directory holding pod-crispy-context.h,
 *   added as -I when non-%NULL
 *
 * Builds the compiler flags a user C script is compiled with: the
 * podomation include path, `-Wl,--export-dynamic` so the script can
 * resolve host symbols, everything pkg-config reports for the libraries
 * podomation links, and `-lm`.
 *
 * The crispy and bacon modules had a byte-identical copy of this, each
 * of which asked pkg-config through g_spawn_command_line_sync() with
 * "2>/dev/null" on the end of the command. That function does not run a
 * shell: the redirection arrived as a package name, pkg-config exited 1
 * for a package it could not find, and the caller -- which only appends
 * on exit 0 -- silently produced flags with no library in them at all.
 * Nothing logged, and a user script then failed at the compiler with a
 * missing glib.h.
 *
 * Returns: (transfer full): the flag string
 */
gchar *pod_crispy_default_cc_flags(const gchar *include_path);

G_END_DECLS
