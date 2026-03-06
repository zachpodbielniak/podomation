# Architecture Overview

This document describes the internal architecture of podomation: how components fit together, how events flow, and the lifecycle of the system from startup to shutdown.

## System Diagram

```
+---------------------------------------------------------------+
|                          PodEngine                             |
|                                                                |
|  +-------------+   +-----------------+   +--------------+      |
|  |  PodConfig   |   | PodModuleManager|   | PodDslParser |      |
|  |             |   |                 |   |              |      |
|  | - log_level |   | - modules[]     |   | - PodDslLexer|      |
|  | - timeout   |   | - sources[]     |   |              |      |
|  | - paths[]   |   | - handlers[]    |   +--------------+      |
|  | - pods_dsl  |   |                 |                         |
|  | - modules{} |   +-----------------+                         |
|  +-------------+          |                                    |
|                           |  loads                             |
|                     +-----+------+                             |
|                     |            |                              |
|               +-----+----+ +----+------+                       |
|               | .so files| | .so files |                       |
|               +----------+ +-----------+                       |
|                     |            |                              |
|  +-----------+ +----+----+ +----+------+ +---------------+     |
|  | TimerEvent| |CronEvent| | HttpEvent | | InotifyEvent  | ... |
|  +-----------+ +---------+ +-----------+ +---------------+     |
|       |                         |                              |
|       | "event-fired"           | "event-fired"                |
|       v                         v                              |
|  +----------------------------------------------------------+  |
|  |              Event Dispatch (signal handler)              |  |
|  +----------------------------------------------------------+  |
|       |              |              |              |           |
|       v              v              v              v           |
|  +---------+  +----------+  +----------+  +-----------+       |
|  |  Print  |  |   Log    |  |  Email   |  |  Webhook  |  ...  |
|  +---------+  +----------+  +----------+  +-----------+       |
|                                                                |
|  +----------------------------------------------------------+  |
|  |           PodPod instances with PodBindings              |  |
|  |                                                          |  |
|  |  PodPod "heartbeat"                                      |  |
|  |    source: TimerEvent                                    |  |
|  |    bindings:                                             |  |
|  |      OnTick -> Print:StringLine("alive")                 |  |
|  |      OnTick -> Log:WriteDebug("tick")                    |  |
|  |                                                          |  |
|  +----------------------------------------------------------+  |
|                                                                |
|                      GMainLoop                                 |
+---------------------------------------------------------------+
```

## Component Descriptions

### PodEngine

The central orchestrator. Owns the configuration, module manager, DSL parser, pod instances, and GLib main loop. Coordinates the entire lifecycle.

**Responsibilities:**
- Load configuration (YAML + C config)
- Load modules via the module manager
- Parse DSL text into pod declarations and bindings
- Resolve module references (connect DSL names to loaded module instances)
- Start event sources and run the main loop
- Handle SIGINT/SIGTERM for graceful shutdown
- Stop event sources and deactivate modules on shutdown
- Track pod health and manage error recovery timers
- Inject application context into dispatch scopes
- Save/restore persistent state across restarts
- Emit observability signals (event-dispatched, handler-completed, handler-failed, trace)
- Hot-reload DSL definitions without process restart

**Key API:**
```c
PodEngine *pod_engine_new(void);
gboolean   pod_engine_load_config(engine, yaml_path, c_config_path, &error);
gboolean   pod_engine_load_modules(engine, &error);
gboolean   pod_engine_parse_dsl(engine, dsl_text, &error);
gboolean   pod_engine_start(engine, &error);
void       pod_engine_stop(engine);
gboolean   pod_engine_reload_config(engine, &error);
void       pod_engine_set_context(engine, gvariant_dict);
GVariant  *pod_engine_get_context(engine);
gboolean   pod_engine_save_state(engine, &error);
gboolean   pod_engine_load_state(engine, &error);
```

**State machine:**
```
IDLE --> RUNNING --> SHUTTING_DOWN --> STOPPED
```

**Signals:** `engine-started`, `engine-stopped`, `pod-created`, `event-dispatched`, `handler-completed`, `handler-failed`, `trace`

**Properties:** `state` (PodEngineState), `pod-count` (guint)

See [Engine Production Features](engine-features.md) for detailed documentation on error recovery, context injection, state persistence, hot reload, and execution tracing.

### PodConfig

Singleton configuration object. Holds engine settings, module search paths, DSL text, and per-module configuration structs.

**Key design decisions:**
- Module configs are **plain C structs** embedded directly in the PodConfig instance (no GObject overhead per config)
- Users can modify config via setters (`pod_config_set_log_level`) or direct struct access (`config->modules.http.default_port = 9090`)
- The `POD_CONFIG_SET_STRING` macro handles safe string field assignment (free old, dup new)
- Config can be loaded from file, string, or the singleton can be modified programmatically

**Structure:**
```c
struct _PodConfig
{
    GObject           parent_instance;
    PodModuleConfigs  modules;      /* per-module config structs */
    gchar            *config_path;
    gchar            *log_level;
    guint             graceful_shutdown_timeout;
    GStrv             module_paths;
    gchar            *pods_dsl;
};
```

### PodConfigCompiler

Finds, compiles, and loads C configuration files using the crispy library.

**Compilation pipeline:**
1. Find `config.c` via search paths
2. Hash the source with SHA-256
3. Check cache for existing `.so` with matching hash
4. If cache miss: compile with `gcc -shared -fPIC`
5. Load `.so` via `g_module_open()`
6. Resolve and call `pod_config_init()` symbol

### PodModuleManager

Loads `.so` module files, instantiates modules, auto-detects interfaces, and manages the module lifecycle.

**Responsibilities:**
- Scan directories for `*.so` files
- Load each `.so` and resolve `pod_module_register` symbol
- Instantiate the module from the returned GType
- Inspect the instance for `PodEventSource`, `PodEventHandler`, `PodLifecycleHook` interfaces
- Maintain lists of sources, handlers, and all modules
- Configure, activate, and deactivate modules in priority order

**Key API:**
```c
PodModule *pod_module_manager_load_module(manager, path, &error);
void       pod_module_manager_load_from_paths(manager, paths);
gboolean   pod_module_manager_register(manager, module);
PodModule *pod_module_manager_get_module(manager, name);
void       pod_module_manager_configure_all(manager, config);
void       pod_module_manager_activate_all(manager);
void       pod_module_manager_deactivate_all(manager);
```

### PodModule

Abstract base class for all modules. Provides virtual methods that subclasses override.

**Virtual methods:**
- `activate()` -- prepare the module for use
- `deactivate()` -- clean up resources
- `get_name()` -- return module name (used in DSL)
- `get_description()` -- return human-readable description
- `configure()` -- receive runtime configuration

**Properties:**
- `priority` (gint) -- activation order (higher = earlier)
- `active` (gboolean, read-only) -- whether the module is active

### PodEventSource (Interface)

Defines the contract for event-producing modules.

**Methods:**
- `start(context, &error)` -- begin producing events on the given GMainContext
- `stop()` -- cease producing events
- `get_event_kind()` -- return a PodEventKind enum value
- `get_supported_events()` -- return NULL-terminated array of event names

**Signal:** `"event-fired"` with parameters `(const gchar *event_name, GVariant *event_data)`

### PodEventHandler (Interface)

Defines the contract for event-consuming modules.

**Methods:**
- `handle_event(event_name, event_data, params, &result)` -- process an event
- `get_supported_handlers()` -- return NULL-terminated array of handler names

The `params` GVariant carries the arguments from the DSL binding. The `event_data` carries the payload from the event source.

### PodMessageBroker (Abstract Class)

Base class for message queue broker implementations. Provides a uniform API for connect, disconnect, publish, subscribe, and unsubscribe operations.

**Signals:**
- `"message-received"` -- emitted when a message arrives on a subscribed topic
- `"connection-changed"` -- emitted when connection state changes

Currently implemented by `PodMqttBroker` for MQTT 3.1.1 support.

### PodPod

A named automation unit declared in the DSL. Each pod has:
- A unique name
- A source module reference (the event producer)
- A constructor name and arguments
- Zero or more bindings (event-to-handler connections)
- Health tracking (HEALTHY/DEGRADED/FAILED/RECOVERING state machine)
- Event dispatch counter

```c
PodPod *pod_pod_new(name, source_module_name, constructor_name, constructor_args);
void    pod_pod_add_binding(pod, binding);
```

**Signals:** `health-changed` (PodPodHealth old, PodPodHealth new), `event-received` (gchar *event_name, GVariant *data)

**Properties:** `health` (PodPodHealth, read), `events-dispatched` (guint64, read)

### PodBinding

Connects an event name to a handler module and function. When the engine dispatches an event matching the binding's event name, the handler function is invoked with the binding's arguments.

```c
PodBinding *pod_binding_new(event_name, handler_module_name,
                             handler_func_name, handler_args);
```

### PodDslParser

Recursive descent parser that consumes the token stream from PodDslLexer and produces a PodDslProgram containing pod declarations and bindings.

**Grammar:**
```
program   = { statement } EOF
statement = pod_decl | binding
pod_decl  = "POD" ID "=" MODULE ":" FUNC "(" args ")" ";"
binding   = ID "->" EVENT "=" MODULE ":" FUNC "(" args ")" ";"
```

**Output structure:**
```c
typedef struct _PodDslProgram {
    GPtrArray *pod_decls;   /* PodDslPodDecl* */
    GPtrArray *bindings;    /* PodDslBinding* */
} PodDslProgram;
```

### PodDslLexer

Tokenizer for the DSL. Produces a stream of PodToken values including identifiers, strings, numbers, punctuation, the `POD` keyword, and an EOF sentinel.

**Token types:** `EOF`, `IDENTIFIER`, `STRING`, `NUMBER`, `EQUALS`, `SEMICOLON`, `ARROW` (`->`), `COLON`, `LPAREN`, `RPAREN`, `COMMA`, `DASH`, `SLASH`, `DOT`, `KEYWORD_POD`, `ERROR`

## GObject Type Hierarchy

```
GObject
  +-- PodEngine             (final)
  +-- PodConfig             (final)
  +-- PodConfigCompiler     (final)
  +-- PodModuleManager      (final)
  +-- PodModule             (derivable, abstract base)
  |     +-- PodTimerModule     (final, implements PodEventSource)
  |     +-- PodCronModule      (final, implements PodEventSource)
  |     +-- PodHttpModule      (final, implements PodEventSource + PodEventHandler)
  |     +-- PodInotifyModule   (final, implements PodEventSource)
  |     +-- PodProcessModule   (final, implements PodEventSource + PodEventHandler)
  |     +-- PodPublicIpModule  (final, implements PodEventSource)
  |     +-- PodGpioModule      (final, implements PodEventSource + PodEventHandler)
  |     +-- PodMqModule        (derivable, implements PodEventSource + PodEventHandler)
  |     |     +-- PodMqttModule   (final)
  |     +-- PodPrintModule     (final, implements PodEventHandler)
  |     +-- PodLogModule       (final, implements PodEventHandler)
  |     +-- PodEmailModule     (final, implements PodEventHandler)
  |     +-- PodNetworkModule   (final, implements PodEventHandler)
  |     +-- PodWebhookModule   (final, implements PodEventHandler)
  |     +-- PodSystemModule    (final, implements PodEventHandler)
  +-- PodMessageBroker      (derivable, abstract base)
  |     +-- PodMqttBroker      (final)
  +-- PodPod                (final)
  +-- PodBinding            (final)
  +-- PodDslParser          (final)
  +-- PodDslLexer           (final)

Interfaces:
  PodEventSource            (start, stop, get_event_kind, get_supported_events)
  PodEventHandler           (handle_event, get_supported_handlers)
  PodLifecycleHook          (on_engine_start, on_engine_stop)
```

## Event Flow

The event dispatch path from source to handler:

```
1. Event source (e.g. timer callback fires)
       |
       | g_signal_emit_by_name(self, "event-fired", "OnTick", data)
       v
2. PodEventSource "event-fired" signal
       |
       | Engine's signal handler receives (source, event_name, event_data)
       v
3. Engine looks up PodPod that owns this source
       |
       | Check pod health — skip if FAILED
       v
4. Inject application context into result_scope (if set)
       |
       | Emit "event-received" on pod, "event-dispatched" on engine
       v
5. For each PodBinding matching event_name:
       |
       | Resolves handler module and function name
       | Start timing (g_get_monotonic_time)
       v
6. pod_event_handler_handle_event(handler, func_name, event_data, params, &result)
       |
       | Handler processes the event
       v
7. Record success/failure on pod health tracker
       |
       | Emit "handler-completed" or "handler-failed" signal
       | Emit "trace" signal (if tracing enabled)
       v
8. Handler returns TRUE/FALSE (success/failure)
```

**Signal connection:** During `pod_engine_start()`, the engine connects to each event source's `"event-fired"` signal and each pod's `"health-changed"` signal. The event handler inspects the event name, finds matching bindings in the pod, and dispatches to the appropriate handler. Recovery timers are managed via the health-changed signal.

## Config Loading Sequence

```
1. pod_engine_load_config() called
       |
       v
2. Search for YAML config file
   (explicit path > XDG_CONFIG_HOME > /etc > /usr/share)
       |
       v
3. pod_config_load_from_file() parses YAML
   Populates: engine settings, module_paths, pods DSL, per-module configs
       |
       v
4. Search for C config file
   (explicit path > XDG_CONFIG_HOME > /etc > /usr/share)
       |
       v
5. pod_config_compiler_compile_and_apply()
   a. SHA-256 hash the source
   b. Check cache for matching .so
   c. If miss: gcc -shared -fPIC config.c -o config.so
   d. g_module_open(config.so)
   e. Resolve and call pod_config_init()
   f. pod_config_init() modifies the PodConfig singleton
       |
       v
6. Apply CLI overrides (--log-level, --module-path)
```

## Module Loading Sequence

```
1. pod_engine_load_modules() called
       |
       v
2. Get module_paths from PodConfig
       |
       v
3. For each path in module_paths:
       |
       v
4. pod_module_manager_load_from_directory(path)
   Scans for *.so files
       |
       v
5. For each .so file:
   a. g_module_open(path)
   b. g_module_symbol("pod_module_register") -> GType
   c. g_object_new(type) -> PodModule instance
   d. pod_module_manager_register(module)
      - Check name uniqueness
      - Detect PodEventSource interface -> add to sources list
      - Detect PodEventHandler interface -> add to handlers list
      - Detect PodLifecycleHook interface -> note for lifecycle calls
       |
       v
6. pod_module_manager_configure_all(config)
   Calls module->configure() on each module with PodModuleConfigs
   Order: descending priority
       |
       v
7. Check enabled flags, skip disabled modules
```

## Startup Sequence

```
1. CLI parses arguments
       |
       v
2. pod_engine_new() -> PodEngine in IDLE state
       |
       v
3. pod_engine_load_config(yaml_path, c_config_path)
   (see Config Loading Sequence above)
       |
       v
4. pod_engine_load_modules()
   (see Module Loading Sequence above)
       |
       v
5. pod_engine_parse_dsl(dsl_text)
   a. PodDslParser tokenizes and parses DSL
   b. Creates PodDslProgram with pod_decls and bindings
   c. For each pod_decl: create PodPod, resolve source module
   d. For each binding: create PodBinding, resolve handler module
   e. Attach bindings to their pods
       |
       v
6. Install SIGINT/SIGTERM signal handlers (g_unix_signal_add)
       |
       v
7. pod_engine_start()
   a. Transition to RUNNING state
   b. pod_module_manager_activate_all() (descending priority order)
   c. For each PodPod: pod_event_source_start() on the source module
   d. Connect "event-fired" signals to engine dispatch handler
   e. Emit "engine-started" signal
   f. Call PodLifecycleHook::on_engine_start() on all hook modules
   g. g_main_loop_run() -- blocks until stopped
```

## Shutdown Sequence

```
1. SIGINT or SIGTERM received (or pod_engine_stop() called)
       |
       v
2. Transition to SHUTTING_DOWN state
       |
       v
3. Save persistent state (if state_persistence_enabled)
       |
       v
4. Call PodLifecycleHook::on_engine_stop() on all hook modules
       |
       v
5. Cancel all recovery timers and disconnect health-changed handlers
       |
       v
6. For each PodPod: disconnect event-fired, stop event source
       |
       v
7. pod_module_manager_deactivate_all() (ascending priority = reverse order)
       |
       v
8. g_main_loop_quit() -- unblocks the main loop
       |
       v
9. Transition to STOPPED state
       |
       v
10. Emit "engine-stopped" signal
       |
       v
11. GObject dispose/finalize cleans up all objects
```

## File Layout

```
podomation/
  Makefile              Top-level build
  config.mk             Build configuration (flags, paths, versions)
  rules.mk              Shared build rules
  LICENSE                AGPLv3
  README.md              Project README

  src/                   Library source (libpodomation-1.0)
    podomation.h           Umbrella header
    pod-types.h            Forward type declarations
    pod-enums.h            Enumerations (PodEventKind, PodModuleRole, ...)
    pod-error.h            Error domain and codes
    pod-version.h.in       Version header template
    config/
      pod-config.h         PodConfig singleton
      pod-config.c
      pod-module-configs.h Per-module config structs
      pod-config-compiler.h C config compilation
      pod-config-compiler.c
    module/
      pod-module.h         Abstract base class
      pod-module.c
      pod-module-manager.h Module loader
      pod-module-manager.c
      pod-module-info.h    Module metadata boxed type
      pod-module-info.c
    interfaces/
      pod-event-source.h   Event producer interface
      pod-event-source.c
      pod-event-handler.h  Event consumer interface
      pod-event-handler.c
      pod-lifecycle-hook.h Engine lifecycle callbacks
      pod-lifecycle-hook.c
      pod-message-broker.h Abstract MQ base class
      pod-message-broker.c
    core/
      pod-engine.h         Central orchestrator
      pod-engine.c
      pod-pod.h            Named automation unit
      pod-pod.c
      pod-binding.h        Event-to-handler connection
      pod-binding.c
    dsl/
      pod-dsl-parser.h     Recursive descent parser
      pod-dsl-parser.c
      pod-dsl-lexer.h      Tokenizer
      pod-dsl-lexer.c

  clients/
    cli/
      main.c               CLI entry point

  modules/               Loadable module shared objects
    timer/                 TimerEvent -- periodic timer
    cron/                  CronEvent -- cron scheduler
    http/                  HttpEvent -- HTTP server (source + handler)
    inotify/               InotifyEvent -- filesystem watcher
    process/               ProcessEvent -- subprocess exec (source + handler)
    public_ip/             PublicIpEvent -- public IP monitor
    gpio/                  Gpio -- GPIO pins (source + handler)
    mq/
      base/                PodMqModule -- abstract MQ base
      mqtt/                mq_mqtt -- MQTT 3.1.1
    print/                 Print -- stdout output handler
    log/                   Log -- structured logging handler
    email/                 Email -- SMTP sender handler
    network/               Network -- HTTP client handler
    webhook/               Webhook -- outbound HTTP POST handler
    system/                System -- hostname, uptime, shell exec handler

  data/
    default-config.yaml    Built-in default configuration
    example-config.c       Example C configuration

  deps/                  Bundled dependencies
    yaml-glib/             GLib YAML parser
    crispy/                C config compiler
    mcp-glib/              MCP client/server library

  tests/                 Unit tests
  docs/                  Documentation
  build/                 Build output (generated)
```
