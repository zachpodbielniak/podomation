# Module Development Guide

This guide explains how to create custom modules for podomation. Modules are shared objects (`.so` files) loaded at runtime by the engine. A module can be an **event source** (produces events), an **event handler** (consumes events), or both.

## Architecture Overview

Every module is a GObject subclass of `PodModule`. The module system uses GObject interfaces to declare capabilities:

- **`PodEventSource`** -- implement this to produce events
- **`PodEventHandler`** -- implement this to consume events
- **`PodLifecycleHook`** -- implement this to receive engine start/stop callbacks

The module manager auto-detects which interfaces a module implements when it is registered.

## Step-by-Step Guide

### Step 1: Create Module Directory

```
modules/
  weather/
    pod-weather-module.h
    pod-weather-module.c
    Makefile
```

### Step 2: Write the Header

The header declares the GObject type using `G_DECLARE_FINAL_TYPE` and exports the `pod_module_register()` entry point.

```c
/* pod-weather-module.h */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_WEATHER_MODULE (pod_weather_module_get_type())

G_DECLARE_FINAL_TYPE(PodWeatherModule, pod_weather_module,
                     POD, WEATHER_MODULE, PodModule)

/**
 * pod_weather_module_new:
 * @city: the city name to monitor
 * @interval_seconds: polling interval in seconds
 *
 * Creates a new weather monitoring event source.
 *
 * Returns: (transfer full): a new #PodWeatherModule
 */
PodWeatherModule *pod_weather_module_new(const gchar *city,
                                         guint        interval_seconds);

/**
 * pod_module_register:
 *
 * Module entry point. Called by the module loader.
 *
 * Returns: the #GType for #PodWeatherModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
```

### Step 3: Write the Implementation

The implementation defines the GObject type, implements the interfaces, and overrides `PodModule` virtual methods.

```c
/* pod-weather-module.c */

#define POD_COMPILATION
#include <podomation.h>
#undef POD_COMPILATION

#include "pod-weather-module.h"

/* ------------------------------------------------------------- */
/* Instance structure                                            */
/* ------------------------------------------------------------- */

struct _PodWeatherModule
{
    PodModule parent_instance;

    gchar *city;
    guint  interval_seconds;
    guint  source_id;       /* GSource ID for the timer */
};

/* Forward declarations for interface init functions */
static void weather_event_source_init(PodEventSourceInterface *iface);

/* ------------------------------------------------------------- */
/* GObject type registration with interface                      */
/* ------------------------------------------------------------- */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodWeatherModule,
    pod_weather_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          weather_event_source_init))

/* ------------------------------------------------------------- */
/* Supported events                                              */
/* ------------------------------------------------------------- */

static const gchar *supported_events[] = {
    "OnTemperatureChange",
    "OnAlert",
    NULL
};

/* ------------------------------------------------------------- */
/* Timer callback -- polls weather and emits events              */
/* ------------------------------------------------------------- */

static gboolean
weather_poll_callback(gpointer user_data)
{
    PodWeatherModule *self = POD_WEATHER_MODULE(user_data);

    /*
     * In a real implementation you would make an HTTP request here
     * (e.g. via libsoup) and parse the response. For this example
     * we emit a dummy event.
     */

    GVariant *data = g_variant_new("(sd)",
                                   self->city, 22.5);

    g_signal_emit_by_name(self, "event-fired",
                          "OnTemperatureChange", data);

    return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------- */
/* PodEventSource interface implementation                       */
/* ------------------------------------------------------------- */

static gboolean
weather_start(PodEventSource  *source,
              GMainContext    *context,
              GError         **error)
{
    PodWeatherModule *self = POD_WEATHER_MODULE(source);
    GSource *gsource;

    (void)error;

    if (self->source_id != 0)
        return TRUE;    /* already running */

    gsource = g_timeout_source_new_seconds(self->interval_seconds);
    g_source_set_callback(gsource, weather_poll_callback, self, NULL);
    self->source_id = g_source_attach(
        gsource,
        context != NULL ? context : g_main_context_default());
    g_source_unref(gsource);

    return TRUE;
}

static void
weather_stop(PodEventSource *source)
{
    PodWeatherModule *self = POD_WEATHER_MODULE(source);

    if (self->source_id != 0)
    {
        g_source_remove(self->source_id);
        self->source_id = 0;
    }
}

static PodEventKind
weather_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar *const *
weather_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static void
weather_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = weather_start;
    iface->stop                 = weather_stop;
    iface->get_event_kind       = weather_get_event_kind;
    iface->get_supported_events = weather_get_supported_events;
}

/* ------------------------------------------------------------- */
/* PodModule virtual method overrides                            */
/* ------------------------------------------------------------- */

static const gchar *
weather_get_name(PodModule *module)
{
    (void)module;
    return "WeatherEvent";
}

static const gchar *
weather_get_description(PodModule *module)
{
    (void)module;
    return "Weather monitoring event source";
}

static gboolean
weather_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
weather_deactivate(PodModule *module)
{
    weather_stop(POD_EVENT_SOURCE(module));
}

static void
weather_configure(PodModule *module, gpointer config)
{
    (void)module;
    (void)config;
    /* Read from PodModuleConfigs if you add a weather config struct */
}

/* ------------------------------------------------------------- */
/* GObject overrides                                             */
/* ------------------------------------------------------------- */

static void
pod_weather_module_dispose(GObject *object)
{
    PodWeatherModule *self = POD_WEATHER_MODULE(object);

    if (self->source_id != 0)
    {
        g_source_remove(self->source_id);
        self->source_id = 0;
    }

    G_OBJECT_CLASS(pod_weather_module_parent_class)->dispose(object);
}

static void
pod_weather_module_finalize(GObject *object)
{
    PodWeatherModule *self = POD_WEATHER_MODULE(object);

    g_free(self->city);

    G_OBJECT_CLASS(pod_weather_module_parent_class)->finalize(object);
}

/* ------------------------------------------------------------- */
/* Class and instance init                                       */
/* ------------------------------------------------------------- */

static void
pod_weather_module_class_init(PodWeatherModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->dispose  = pod_weather_module_dispose;
    object_class->finalize = pod_weather_module_finalize;

    module_class->get_name        = weather_get_name;
    module_class->get_description = weather_get_description;
    module_class->activate        = weather_activate;
    module_class->deactivate      = weather_deactivate;
    module_class->configure       = weather_configure;
}

static void
pod_weather_module_init(PodWeatherModule *self)
{
    self->city              = NULL;
    self->interval_seconds  = 300;
    self->source_id         = 0;
}

/* ------------------------------------------------------------- */
/* Public API                                                    */
/* ------------------------------------------------------------- */

PodWeatherModule *
pod_weather_module_new(const gchar *city,
                       guint        interval_seconds)
{
    PodWeatherModule *self;

    self = g_object_new(POD_TYPE_WEATHER_MODULE, NULL);
    self->city = g_strdup(city);
    self->interval_seconds = interval_seconds;

    return self;
}

/* ------------------------------------------------------------- */
/* Module entry point                                            */
/* ------------------------------------------------------------- */

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_WEATHER_MODULE;
}
```

### Step 4: Create the Makefile

```makefile
# Module Makefile for weather
MODULE_NAME = weather
MODULE_SO = $(OUTDIR)/libpod-module-$(MODULE_NAME).so
SOURCES = $(wildcard *.c)

.PHONY: all
all: $(MODULE_SO)

$(MODULE_SO): $(SOURCES)
	$(CC) $(MODULE_CFLAGS) -I$(SRCDIR) -shared -fPIC $^ -o $@ $(MODULE_LDFLAGS)
```

The module Makefile receives these variables from the top-level build:

| Variable | Contents |
|----------|----------|
| `OUTDIR` | Output directory for the `.so` file |
| `MODULE_CFLAGS` | Compiler flags including `-fPIC`, optimization, pkg-config flags |
| `MODULE_LDFLAGS` | Linker flags (`-shared` + pkg-config libs) |
| `SRCDIR` | Path to `src/` for `#include <podomation.h>` resolution |
| `LIB_STATIC` | Path to `libpodomation-1.0.a` (for linking if needed) |

### Step 5: Build

The top-level `make modules` target automatically discovers and builds all subdirectories under `modules/` that contain a `Makefile`:

```bash
make modules
# Output: build/release/modules/libpod-module-weather.so
```

### Step 6: Use in DSL

```
POD weather = WeatherEvent:New("London", 600);
weather->OnTemperatureChange = Print:StringLine("temperature changed");
weather->OnAlert = Email:Send("admin@example.com", "Weather Alert", "Check conditions");
```

The module name in the DSL (`WeatherEvent`) matches the string returned by `weather_get_name()`.

## Interface Reference

### PodEventSource

Implement this interface if your module produces events.

```c
struct _PodEventSourceInterface
{
    GTypeInterface parent_iface;

    gboolean            (*start)                (PodEventSource  *self,
                                                 GMainContext    *context,
                                                 GError         **error);
    void                (*stop)                 (PodEventSource  *self);
    PodEventKind        (*get_event_kind)       (PodEventSource  *self);
    const gchar *const *(*get_supported_events) (PodEventSource  *self);

    gpointer padding[4];
};
```

| Method | Required | Description |
|--------|----------|-------------|
| `start` | Yes | Begin producing events. Attach GSource objects to the given GMainContext. Return TRUE on success. |
| `stop` | Yes | Stop producing events. Remove all GSource objects. |
| `get_event_kind` | Yes | Return a `PodEventKind` enum value identifying the type of events. Use `POD_EVENT_KIND_CUSTOM` for custom modules. |
| `get_supported_events` | Yes | Return a NULL-terminated array of event name strings (e.g. `{"OnTick", NULL}`). |

**Emitting events:**

Events are emitted via the `"event-fired"` GObject signal:

```c
g_signal_emit_by_name(self, "event-fired", "OnTick", event_data_variant);
```

The signal carries:
- `event_name` (`const gchar *`): the event name (must match one from `get_supported_events`)
- `event_data` (`GVariant *`, nullable): the event payload

### PodEventHandler

Implement this interface if your module consumes events.

```c
struct _PodEventHandlerInterface
{
    GTypeInterface parent_iface;

    gboolean            (*handle_event)          (PodEventHandler  *self,
                                                  const gchar      *event_name,
                                                  GVariant         *event_data,
                                                  GVariant         *params,
                                                  GVariant        **result);
    const gchar *const *(*get_supported_handlers)(PodEventHandler  *self);

    gpointer padding[4];
};
```

| Method | Required | Description |
|--------|----------|-------------|
| `handle_event` | Yes | Process an incoming event. `event_name` is the handler function name (e.g. "StringLine"), `event_data` is the payload from the source, `params` are the DSL arguments as a GVariant tuple. Return TRUE on success. Optionally set `*result`. |
| `get_supported_handlers` | Yes | Return a NULL-terminated array of handler function names (e.g. `{"StringLine", "String", NULL}`). |

### PodLifecycleHook

Implement this interface to receive engine lifecycle callbacks.

```c
struct _PodLifecycleHookInterface
{
    GTypeInterface parent_iface;

    void (*on_engine_start) (PodLifecycleHook *self);
    void (*on_engine_stop)  (PodLifecycleHook *self);

    gpointer padding[4];
};
```

| Method | Required | Description |
|--------|----------|-------------|
| `on_engine_start` | Yes | Called when the engine transitions to running state. Use for one-time initialization that depends on the engine being ready. |
| `on_engine_stop` | Yes | Called when the engine stops. Use for cleanup or flushing pending data. |

### PodMessageBroker

Abstract base class for message queue implementations (MQTT, AMQP, etc.).

```c
struct _PodMessageBrokerClass
{
    GObjectClass parent_class;

    gboolean (*connect)      (PodMessageBroker *self, const gchar *uri, GError **error);
    void     (*disconnect)   (PodMessageBroker *self);
    gboolean (*is_connected) (PodMessageBroker *self);
    gboolean (*publish)      (PodMessageBroker *self, const gchar *topic,
                              const gchar *payload, GError **error);
    gboolean (*subscribe)    (PodMessageBroker *self, const gchar *topic, GError **error);
    gboolean (*unsubscribe)  (PodMessageBroker *self, const gchar *topic, GError **error);

    gpointer padding[8];
};
```

To create a new MQ module:

1. Subclass `PodMessageBroker` with a concrete implementation (see `PodMqttBroker`)
2. Subclass `PodMqModule` and override `create_broker` to return your broker instance
3. `PodMqModule` already implements `PodEventSource` (emits `OnMessage`) and `PodEventHandler` (handles `Publish`)

## PodModule Virtual Methods

Every module must subclass `PodModule` and override these virtual methods in `class_init`:

```c
struct _PodModuleClass
{
    GObjectClass parent_class;

    gboolean     (*activate)        (PodModule *self);
    void         (*deactivate)      (PodModule *self);
    const gchar *(*get_name)        (PodModule *self);
    const gchar *(*get_description) (PodModule *self);
    void         (*configure)       (PodModule *self, gpointer config);

    gpointer padding[8];
};
```

| Method | Required | Description |
|--------|----------|-------------|
| `activate` | Yes | Called by the module manager during startup. Return TRUE on success. |
| `deactivate` | Yes | Called during shutdown. Clean up resources. |
| `get_name` | Yes | Return the module name string. This is the name used in the DSL. |
| `get_description` | Yes | Return a human-readable description. |
| `configure` | Optional | Receive per-module configuration. The `config` pointer is a `PodModuleConfigs *`. |

## Module Configuration

To add configuration for a custom module:

1. Define a config struct in `src/config/pod-module-configs.h`:

```c
typedef struct _PodWeatherConfig {
    gboolean  enabled;
    gchar    *api_key;
    guint     poll_interval;
} PodWeatherConfig;
```

2. Add the field to `PodModuleConfigs`:

```c
typedef struct _PodModuleConfigs {
    /* ... existing fields ... */
    PodWeatherConfig weather;
} PodModuleConfigs;
```

3. Add YAML parsing support in `pod-config.c` for the `modules.weather` section.

4. Read the config in your module's `configure` virtual method:

```c
static void
weather_configure(PodModule *module, gpointer config)
{
    PodModuleConfigs *cfgs = (PodModuleConfigs *)config;
    PodWeatherConfig *wc = &cfgs->weather;

    /* Use wc->api_key, wc->poll_interval, etc. */
}
```

### DSL Inline Configuration

Modules with GObject properties can also be configured directly from the DSL using `->config()` kwargs. This sets properties on the template module before pod instances are created:

```pod
# Set properties via named arguments (kwargs)
email->config(smtp_server: "smtp.example.com", smtp_port: 587,
              smtp_protocol: "starttls");

# Or load from a YAML file
email->config_from_file("/etc/podomation/email.yaml");
```

**How it works:** The engine converts underscore-separated kwarg names (e.g., `smtp_server`) to GObject property names (e.g., `smtp-server`) and calls `g_object_set()` on the template module. Type coercion from GVariant to GValue is automatic (string, boolean, integer, double).

**Pod constructors also support kwargs:**

```pod
# Classic positional args
pod ticker = timer->new(2000);

# Named args (kwargs) — more readable
pod ticker = timer->new(interval_ms: 2000);

# Load config from YAML file
pod ticker = timer->new_from_config("/etc/podomation/timer.yaml");
```

To support DSL kwargs in a custom module:

1. Define GObject properties in `class_init()` using `g_param_spec_*()` and `g_object_class_install_properties()`.
2. Implement `set_property()` and `get_property()` on the GObject class.
3. The engine handles the rest — no additional code needed for `->config()` kwargs.

For `->config_from_file()`, the engine loads the YAML via `pod_config_load_from_file()` and passes it to the module's `configure()` vfunc.

## Module Loading

### Search Paths

Modules are loaded from directories listed in the `module_paths` YAML config. The module manager scans each directory for files matching `*.so`.

Default search paths:
- `/usr/lib64/podomation/modules`
- `/usr/lib/podomation/modules`

Additional paths can be added via:
- YAML `module_paths` array
- `--module-path` CLI flag (can be repeated)

### Discovery Process

1. `PodModuleManager` iterates each path in `module_paths`
2. For each `*.so` file, it calls `g_module_open()` to load the shared object
3. It resolves the `pod_module_register` symbol, which must return a `GType`
4. The manager instantiates the module from the returned GType
5. It calls `pod_module_manager_register()` which:
   - Inspects the instance for `PodEventSource`, `PodEventHandler`, `PodLifecycleHook` interfaces
   - Adds the module to the appropriate internal lists
   - Checks for name conflicts

### Naming Convention

Module shared objects should be named `libpod-module-<name>.so`:

```
libpod-module-timer.so
libpod-module-print.so
libpod-module-weather.so
```

## Implementing Both Source and Handler

A module can implement both `PodEventSource` and `PodEventHandler`. The HTTP module does this: as a source it emits request events, as a handler it serves responses.

```c
G_DEFINE_FINAL_TYPE_WITH_CODE(PodHttpModule,
    pod_http_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          http_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          http_event_handler_init))
```

The module manager assigns such modules the `POD_MODULE_ROLE_DUAL` role.

## Testing Modules

Build and test a module in isolation:

```bash
# Build just the module
make modules

# List loaded modules to verify yours appears
./build/release/podomation list-modules -M ./build/release/modules

# Validate a config that uses your module
./build/release/podomation validate --config test-config.yaml -M ./build/release/modules

# Run with verbose logging
./build/release/podomation run --config test-config.yaml \
    -M ./build/release/modules --log-level debug
```

For unit tests, link against `libpodomation-1.0.a` and use the GLib testing framework:

```c
#include <podomation.h>

static void
test_weather_module_new(void)
{
    PodWeatherModule *mod = pod_weather_module_new("London", 300);
    g_assert_nonnull(mod);
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(mod)), ==, "WeatherEvent");
    g_assert_true(POD_IS_EVENT_SOURCE(mod));
    g_object_unref(mod);
}

int main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/weather/new", test_weather_module_new);
    return g_test_run();
}
```
