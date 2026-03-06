# Engine Production Features

This document covers the production-grade features added to PodEngine and PodPod for embedding podomation into larger applications: GObject observability, error recovery, context injection, state persistence, hot reload, and execution tracing.

## GObject Signals and Properties

### PodPod Signals

PodPod emits signals that embedders can connect to for observability:

```c
/* "health-changed" — emitted when a pod's health state transitions */
g_signal_connect(pod, "health-changed",
                 G_CALLBACK(on_health_changed), user_data);

/* Callback signature:
 *   void handler(PodPod *pod, PodPodHealth old, PodPodHealth new, gpointer data)
 */

/* "event-received" — emitted when a pod receives an event for dispatch */
g_signal_connect(pod, "event-received",
                 G_CALLBACK(on_event_received), user_data);

/* Callback signature:
 *   void handler(PodPod *pod, const gchar *event_name, GVariant *data, gpointer ud)
 */
```

### PodPod Properties

| Property | Type | Access | Description |
|----------|------|--------|-------------|
| `health` | `PodPodHealth` (enum) | Read | Current health state |
| `events-dispatched` | `guint64` | Read | Total events dispatched through this pod |

```c
GValue val = G_VALUE_INIT;
g_object_get_property(G_OBJECT(pod), "health", &val);
PodPodHealth h = g_value_get_enum(&val);
g_value_unset(&val);
```

### PodEngine Signals

```c
/* "event-dispatched" — a binding matched and a handler was invoked */
g_signal_connect(engine, "event-dispatched",
                 G_CALLBACK(on_dispatched), user_data);
/* Signature: void(PodEngine*, const gchar *pod_name,
 *                 const gchar *event_name, GVariant *data, gpointer) */

/* "handler-completed" — handler returned successfully */
g_signal_connect(engine, "handler-completed",
                 G_CALLBACK(on_completed), user_data);
/* Signature: void(PodEngine*, const gchar *pod_name,
 *                 const gchar *handler_name, gint64 duration_us, gpointer) */

/* "handler-failed" — handler returned an error */
g_signal_connect(engine, "handler-failed",
                 G_CALLBACK(on_failed), user_data);
/* Signature: void(PodEngine*, const gchar *pod_name,
 *                 const gchar *handler_name, const gchar *error_msg, gpointer) */

/* "trace" — JSON trace blob (when tracing_enabled = true) */
g_signal_connect(engine, "trace",
                 G_CALLBACK(on_trace), user_data);
/* Signature: void(PodEngine*, const gchar *trace_json, gpointer) */
```

### PodEngine Properties

| Property | Type | Access | Description |
|----------|------|--------|-------------|
| `pod-count` | `guint` | Read | Number of pods currently loaded |

## Error Recovery

### Health State Machine

Each PodPod tracks a health state:

```
                    success
    HEALTHY ──failure──> DEGRADED ──success──> HEALTHY
                            │
                     (threshold hit)
                            v
                         FAILED ──timer──> RECOVERING ──success──> HEALTHY
                            ^                   │
                            └───failure─────────┘
```

**States:**

| State | Value | Description |
|-------|-------|-------------|
| `POD_POD_HEALTH_HEALTHY` | 0 | Normal operation |
| `POD_POD_HEALTH_DEGRADED` | 1 | Had failures but below threshold |
| `POD_POD_HEALTH_FAILED` | 2 | Hit failure threshold — pod is **skipped** during dispatch |
| `POD_POD_HEALTH_RECOVERING` | 3 | Recovery timer fired — pod accepts events again on a trial basis |

**Key behaviors:**

- Pods in `FAILED` state are **skipped** during event dispatch (both flat and statement paths)
- A pod transitions from `DEGRADED` to `FAILED` when `consecutive_failures >= failure_threshold`
- Once `FAILED`, a recovery timer fires after `recovery_interval_seconds`, transitioning to `RECOVERING`
- In `RECOVERING`, a successful dispatch moves back to `HEALTHY`; a failure returns to `FAILED`
- `pod_pod_record_success()` always resets the consecutive failure counter

### Configuration

```yaml
engine:
  error_recovery:
    failure_threshold: 5        # consecutive failures before FAILED
    recovery_interval_seconds: 60  # seconds before retrying a FAILED pod
```

```c
/* Programmatic configuration */
pod_config_set_pod_failure_threshold(config, 10);
pod_config_set_pod_recovery_interval_seconds(config, 120);
```

### API

```c
PodPodHealth pod_pod_get_health(PodPod *self);
void         pod_pod_set_health(PodPod *self, PodPodHealth health);
guint        pod_pod_get_consecutive_failures(PodPod *self);
void         pod_pod_record_success(PodPod *self);
void         pod_pod_record_failure(PodPod *self, guint threshold);
```

### Edge Cases

- **Threshold of 0**: Pod never transitions to FAILED (stays DEGRADED indefinitely)
- **Threshold of 1**: Single failure goes directly to FAILED
- **Rapid transitions**: Each state change emits `health-changed`; signal handlers must be reentrant-safe
- **Recovery during shutdown**: All recovery timers are cancelled during `pod_engine_stop()` and `pod_engine_reload_config()` to prevent use-after-free
- **Failed pods in dispatch**: Skipped with a `g_debug` log message; the dispatch continues to other pods

## Context Injection

Allows embedding applications to inject runtime context accessible from DSL bindings.

### Usage

```c
/* Create and set context — a GVariant dict */
GVariant *ctx = g_variant_new_parsed(
    "{'app_name': <'myapp'>, 'env': <'production'>, 'version': <'2.1.0'>}");
pod_engine_set_context(engine, ctx);

/* Clear context */
pod_engine_set_context(engine, NULL);

/* Read back context */
GVariant *current = pod_engine_get_context(engine);
```

### DSL Access

Context values are injected into the dispatch scope and accessible via interpolation:

```
pod monitor = healthcheck->new("https://api.example.com");
monitor->on_failure => webhook->post("{context->alert_url}", "App {context->app_name} is down!");
```

### Lifecycle

- Context is injected into `result_scope` at the start of every event dispatch
- If context is `NULL`, nothing is injected — bindings work normally without it
- Context is ref-counted; replacing it unrefs the old value
- Cleaned up automatically when the engine is disposed

## State Persistence

Saves and restores engine runtime state across restarts.

### What Is Persisted

- **persistent_scope**: Key-value pairs from the `state_store` module and other persistent variables
- **circuit_breaker** states: Which breakers are open/half-open and their failure counts

### Configuration

```yaml
engine:
  state_persistence:
    enabled: true
    path: /var/lib/podomation/state.json
```

```c
pod_config_set_state_persistence_enabled(config, TRUE);
pod_config_set_state_persistence_path(config, "/var/lib/myapp/state.json");
```

### API

```c
gboolean pod_engine_save_state(PodEngine *self, GError **error);
gboolean pod_engine_load_state(PodEngine *self, GError **error);
```

### Automatic Save/Load

- State is **automatically loaded** at the start of `pod_engine_start()` (before the main loop)
- State is **automatically saved** during `pod_engine_stop()` (before source shutdown)
- Both operations only run when `state_persistence_enabled` is `TRUE`

### File Format

State is written in GVariant text format (not JSON), which `g_variant_parse()` can read back directly:

```
{'persistent_scope': <@a{sv} {'last_check': <@s '2026-03-06T15:00:00Z'>, 'alert_count': <@u 5>}>, 'circuit_breakers': <@a{sv} {}>}
```

### Error Handling

- **Missing file**: Gracefully starts fresh (no error)
- **Corrupted/truncated file**: Returns `FALSE` with a GError describing the parse failure
- **Empty file**: Treated as corrupted (returns error)
- **Unwritable path**: Returns `FALSE` with IO error; engine auto-creates parent directories

## Hot Reload

Reloads pod definitions from the config file without restarting the engine process.

### API

```c
gboolean pod_engine_reload_config(PodEngine *self, GError **error);
```

### Reload Sequence

```
1. Validate engine is RUNNING
2. Reload YAML config from disk
3. Reconfigure all modules with updated config
4. Hot-reload DSL definitions:
   a. Cancel all recovery timers
   b. Disconnect health-changed and event-fired signal handlers
   c. Stop all event sources
   d. Clear pods, bindings, statements, circuit breakers
   e. Re-parse DSL from config
   f. Configure and activate new pod instances
   g. Start new event sources
   h. Reconnect signal handlers
5. Log "hot-reload complete — N pods active"
```

### Triggering

Hot reload can be triggered by:
- **SIGHUP signal**: The engine installs a handler if config file monitoring is disabled
- **File monitoring**: When `GFileMonitor` detects changes to the config file
- **Direct API call**: `pod_engine_reload_config(engine, &error)`

### Edge Cases

- **DSL parse failure**: Engine continues running with no pods (logged as warning)
- **Module resolution failure**: Individual pods may fail to activate; others continue
- **In-flight events**: Events dispatched before reload are not affected; events after reload use new definitions
- **State**: `persistent_scope` is **not** cleared during reload — state survives across reloads

## Execution Tracing

Provides visibility into which pods fired, when, and why.

### Configuration

```yaml
engine:
  tracing_enabled: true
```

```c
pod_config_set_tracing_enabled(config, TRUE);
```

### Trace Output

When enabled, the engine emits a `"trace"` signal with a JSON string for each handler dispatch. Connect to it for logging, debugging, or shipping to an observability backend:

```c
static void
on_trace(PodEngine   *engine,
         const gchar *trace_json,
         gpointer     user_data)
{
    /* Write to file, send to stdout, push to trace collector, etc. */
    g_print("%s\n", trace_json);
}

g_signal_connect(engine, "trace", G_CALLBACK(on_trace), NULL);
```

### Handler Timing

Even without tracing enabled, the engine emits `handler-completed` and `handler-failed` signals with timing information (`duration_us` in microseconds) that can be used for metrics collection:

```c
static void
on_handler_completed(PodEngine   *engine,
                     const gchar *pod_name,
                     const gchar *handler_name,
                     gint64       duration_us,
                     gpointer     user_data)
{
    g_debug("Handler %s:%s completed in %" G_GINT64_FORMAT " us",
            pod_name, handler_name, duration_us);
}
```

## Complete Embedding Example

```c
#include <podomation.h>

int main(void)
{
    PodEngine *engine;
    PodConfig *config;
    GError    *error = NULL;

    engine = pod_engine_new();
    config = pod_engine_get_config(engine);

    /* Configure production features */
    pod_config_set_state_persistence_enabled(config, TRUE);
    pod_config_set_state_persistence_path(config, "/var/lib/myapp/pod-state.json");
    pod_config_set_pod_failure_threshold(config, 3);
    pod_config_set_pod_recovery_interval_seconds(config, 30);
    pod_config_set_tracing_enabled(config, TRUE);

    /* Inject application context */
    pod_engine_set_context(engine,
        g_variant_new_parsed("{'app': <'myapp'>, 'env': <'prod'>}"));

    /* Connect observability signals */
    g_signal_connect(engine, "handler-failed",
                     G_CALLBACK(on_handler_failed), NULL);
    g_signal_connect(engine, "trace",
                     G_CALLBACK(on_trace), NULL);

    /* Load and run */
    pod_engine_load_config(engine, "/etc/myapp/pods.yaml", NULL, &error);
    pod_engine_load_modules(engine, &error);
    pod_engine_parse_dsl(engine, config_get_dsl(config), &error);
    pod_engine_start(engine, &error);  /* blocks in main loop */

    g_object_unref(engine);
    return 0;
}
```
