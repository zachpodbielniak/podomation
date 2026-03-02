# engine_event — Engine Lifecycle & Signals

**Role:** Event Source + Event Handler + Lifecycle Hook
**DSL name:** `engine_event`

The engine event module bridges the podomation engine itself into the automation graph.
It emits events at startup/shutdown and on Unix signals, and exposes handler actions
to control engine behavior at runtime.

This module is automatically available — you do not need to declare it with `->new()`.

---

## Events (Source)

### `on_startup`

Fires once when the engine finishes loading all pods and starts processing.

**Event data:** `a{sv}` (empty)

### `on_shutdown`

Fires when the engine begins a graceful shutdown.

**Event data:** `a{sv}` (empty)

### `on_sigusr1` / `on_sigusr2`

Fires when the process receives SIGUSR1 or SIGUSR2.

### `on_sighup`

Fires when the process receives SIGHUP (commonly used to trigger config reload).

**Event data** (signal events): `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `signal_name` | `s` | e.g. `"SIGUSR1"` |
| `signal_number` | `i` | Numeric signal value |

---

## Handler Actions

### `set_log_level`

Change the GLib log verbosity at runtime.

**Parameters:** string — one of `"debug"`, `"info"`, `"warning"`, `"error"`

### `get_log_level`

Return the current log level.

**Result:** `a{sv}` with `level` key.

### `set_log_file`

Redirect log output to a file.

**Parameters:** string — file path.

### `set_shutdown_timeout`

Set the graceful shutdown timeout in seconds.

**Parameters:** uint32.

### `reload_config`

Trigger a config reload.

---

## Example

```
# Log startup
engine_event->on_startup => log->write_info("Engine started");

# Enable debug logging on SIGUSR1
engine_event->on_sigusr1 => engine_event->set_log_level("debug");

# Reload config on SIGHUP
engine_event->on_sighup => engine_event->reload_config();
```
