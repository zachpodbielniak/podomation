/*
 * pod-tracer.h - Pipeline trace/debug system for podomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * PodTracer produces bash -x style pipeline traces to stderr.
 * Attach one to a PodEngine and it will receive callbacks at each
 * stage of event dispatch: event fired, binding matched/skipped,
 * guard evaluated, handler executing, handler done, scope dump.
 *
 * Enable via:
 *   - CLI flag:         --trace [--trace-level verbose] [--trace-format json]
 *   - Admin socket:     {"jsonrpc":"2.0","method":"trace.enable","params":{},"id":1}
 *   - Per-binding DSL:  pod foo->on_event trace => handler->func();
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>

#include "interfaces/pod-event-handler.h"

G_BEGIN_DECLS

/**
 * PodTraceLevel:
 * @POD_TRACE_LEVEL_NONE:       tracing disabled
 * @POD_TRACE_LEVEL_NORMAL:     log EVENT / BIND / SKIP / EXEC / DONE markers
 * @POD_TRACE_LEVEL_VERBOSE:    also log interpolated args, guard values, results
 * @POD_TRACE_LEVEL_SCOPE_DUMP: also dump the full result scope at each EXEC
 *
 * Verbosity level for pipeline tracing.
 */
typedef enum
{
    POD_TRACE_LEVEL_NONE       = 0,
    POD_TRACE_LEVEL_NORMAL     = 1,
    POD_TRACE_LEVEL_VERBOSE    = 2,
    POD_TRACE_LEVEL_SCOPE_DUMP = 3
} PodTraceLevel;

/**
 * PodTraceFormat:
 * @POD_TRACE_FORMAT_PRETTY:  human-readable annotated lines to stderr
 * @POD_TRACE_FORMAT_JSON:    one JSON object per line to stderr
 * @POD_TRACE_FORMAT_COMPACT: key=value pairs on a single line per entry
 *
 * Output format for tracer messages.
 */
typedef enum
{
    POD_TRACE_FORMAT_PRETTY  = 0,
    POD_TRACE_FORMAT_JSON    = 1,
    POD_TRACE_FORMAT_COMPACT = 2
} PodTraceFormat;

#define POD_TYPE_TRACER (pod_tracer_get_type())

G_DECLARE_FINAL_TYPE(PodTracer, pod_tracer, POD, TRACER, GObject)

/* --- Construction --- */

/**
 * pod_tracer_new:
 *
 * Creates a new #PodTracer with level %POD_TRACE_LEVEL_NONE and
 * format %POD_TRACE_FORMAT_PRETTY.  Call pod_tracer_set_level() to
 * activate tracing.
 *
 * Returns: (transfer full): a new #PodTracer
 */
PodTracer *pod_tracer_new(void);

/* --- Configuration --- */

void           pod_tracer_set_level       (PodTracer *self, PodTraceLevel  level);
PodTraceLevel  pod_tracer_get_level       (PodTracer *self);

void           pod_tracer_set_format      (PodTracer *self, PodTraceFormat format);
PodTraceFormat pod_tracer_get_format      (PodTracer *self);

/**
 * pod_tracer_set_filter:
 * @self: the tracer
 * @pattern: (nullable): a glob pattern matched against "source:event",
 *   or %NULL to trace all events
 *
 * When set, only events whose "source_name:event_name" matches @pattern
 * will be traced.  Uses g_pattern_match_simple(), so '*' and '?' work.
 * Example: "timer:*" traces only timer events.
 */
void           pod_tracer_set_filter      (PodTracer *self, const gchar *pattern);
const gchar   *pod_tracer_get_filter      (PodTracer *self);

/**
 * pod_tracer_set_redact:
 * @self: the tracer
 * @redact: %TRUE to redact sensitive field values (default: %TRUE)
 *
 * When enabled, field values whose key contains a sensitive keyword
 * (password, token, secret, key, auth, credential, pass) are replaced
 * with "[REDACTED]" in all trace output.
 */
void           pod_tracer_set_redact      (PodTracer *self, gboolean redact);
gboolean       pod_tracer_get_redact      (PodTracer *self);

/**
 * pod_tracer_set_max_payload:
 * @self: the tracer
 * @max_bytes: maximum bytes to show for GVariant values (0 = unlimited)
 *
 * Truncates long GVariant print representations to @max_bytes characters
 * with a "...[truncated]" suffix.  Default: 4096.
 */
void           pod_tracer_set_max_payload (PodTracer *self, gsize max_bytes);
gsize          pod_tracer_get_max_payload (PodTracer *self);

/* --- Parse helpers --- */

/**
 * pod_tracer_level_from_string:
 * @s: (nullable): "none", "normal", "verbose", or "scope-dump"
 *
 * Returns: the corresponding #PodTraceLevel, or %POD_TRACE_LEVEL_NONE
 */
PodTraceLevel  pod_tracer_level_from_string  (const gchar *s);

/**
 * pod_tracer_format_from_string:
 * @s: (nullable): "pretty", "json", or "compact"
 *
 * Returns: the corresponding #PodTraceFormat, or %POD_TRACE_FORMAT_PRETTY
 */
PodTraceFormat pod_tracer_format_from_string (const gchar *s);

/* --- Trace entry points (called by PodEngine) --- */

/**
 * pod_tracer_trace_event:
 * @self: the tracer
 * @source_name: name of the source module that fired the event
 * @event_name: name of the event
 * @event_data: (nullable): event payload GVariant
 *
 * Called when a new event arrives from a source module.  This is the
 * outermost entry point; subsequent bind/exec/done calls are scoped
 * under the most recent pod_tracer_trace_event() call.
 */
void pod_tracer_trace_event(PodTracer   *self,
                            const gchar *source_name,
                            const gchar *event_name,
                            GVariant    *event_data);

/**
 * pod_tracer_trace_bind_match:
 * @self: the tracer
 * @pod_name: pod that owns the binding
 * @event_name: event name that matched
 * @handler_module: handler module name
 * @handler_func: handler function name
 *
 * Called when a binding's event pattern matches the incoming event.
 */
void pod_tracer_trace_bind_match(PodTracer   *self,
                                 const gchar *pod_name,
                                 const gchar *event_name,
                                 const gchar *handler_module,
                                 const gchar *handler_func);

/**
 * pod_tracer_trace_bind_skip:
 * @self: the tracer
 * @pod_name: pod that owns the binding
 * @event_name: event name that matched the pattern
 * @handler_module: handler module name
 * @handler_func: handler function name
 * @reason: short skip reason ("guard", "circuit-breaker", "no-handler")
 *
 * Called when a matching binding is skipped before execution.
 */
void pod_tracer_trace_bind_skip(PodTracer   *self,
                                const gchar *pod_name,
                                const gchar *event_name,
                                const gchar *handler_module,
                                const gchar *handler_func,
                                const gchar *reason);

/**
 * pod_tracer_trace_guard_eval:
 * @self: the tracer
 * @pod_name: pod that owns the binding
 * @event_name: current event name
 * @result_name: result variable referenced in the guard expression
 * @property_name: property compared in the guard
 * @actual_value: (nullable): the resolved actual value from scope
 * @expected_value: (nullable): the expected DSL literal value
 * @passed: %TRUE if the guard condition passed
 *
 * Called after evaluating a where-clause guard condition.
 * Only emitted at %POD_TRACE_LEVEL_VERBOSE or higher.
 */
void pod_tracer_trace_guard_eval(PodTracer   *self,
                                 const gchar *pod_name,
                                 const gchar *event_name,
                                 const gchar *result_name,
                                 const gchar *property_name,
                                 const gchar *actual_value,
                                 const gchar *expected_value,
                                 gboolean     passed);

/**
 * pod_tracer_trace_exec:
 * @self: the tracer
 * @pod_name: pod that owns the binding
 * @handler_module: handler module name
 * @handler_func: handler function name
 * @params: (nullable): interpolated handler parameters as a GVariant tuple
 * @handler: (nullable): the handler @params is about to be passed to
 *
 * Called immediately before invoking a handler function.
 *
 * @handler is what makes redaction possible for a positional call. A
 * tuple carries no keys, so the only thing that can name argument 1 of
 * wifi->connect("ssid", "passphrase") is the handler's own declared
 * parameter list, which pod_event_handler_get_handler_params() returns.
 * Passing %NULL -- or a handler with no parameter introspection --
 * leaves the tuple unnamed, and an unnamed value cannot be matched
 * against the sensitive-keyword list: it is printed in full. Pass the
 * handler.
 */
void pod_tracer_trace_exec(PodTracer       *self,
                           const gchar     *pod_name,
                           const gchar     *handler_module,
                           const gchar     *handler_func,
                           GVariant        *params,
                           PodEventHandler *handler);

/**
 * pod_tracer_trace_done:
 * @self: the tracer
 * @pod_name: pod that owns the binding
 * @handler_module: handler module name
 * @handler_func: handler function name
 * @success: %TRUE if the handler succeeded
 * @duration_us: elapsed time in microseconds
 * @result: (nullable): handler return GVariant, if captured
 *
 * Called after a handler function returns.
 */
void pod_tracer_trace_done(PodTracer   *self,
                           const gchar *pod_name,
                           const gchar *handler_module,
                           const gchar *handler_func,
                           gboolean     success,
                           gint64       duration_us,
                           GVariant    *result);

/**
 * pod_tracer_trace_scope:
 * @self: the tracer
 * @pod_name: pod that owns the binding
 * @result_scope: (element-type utf8 GVariant): the current result scope
 *
 * Dumps all key-value pairs from @result_scope.  Only emitted at
 * %POD_TRACE_LEVEL_SCOPE_DUMP.
 */
void pod_tracer_trace_scope(PodTracer   *self,
                            const gchar *pod_name,
                            GHashTable  *result_scope);

G_END_DECLS
