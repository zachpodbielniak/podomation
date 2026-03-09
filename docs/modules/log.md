# log — Structured Logger

**Role:** Event Handler
**DSL name:** `log`

Writes log messages using GLib's log subsystem. Output goes to the configured log
destination (stderr by default; use `engine_event->set_log_file` to redirect).

---

## Handler Actions

All actions accept a single string message or a tuple whose first element is the message.

### `write_info`

Write an informational message.

### `write_warning`

Write a warning message.

### `write_error`

Write an error message.

### `write_debug`

Write a debug message (only visible when log level is `debug`).

**Parameters:** `s` — the message string

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `level` | `s` | Log level used (`"info"`, `"warning"`, `"error"`, `"debug"`) |
| `message` | `s` | The message that was logged |

---

## Example

```
ticker = timer_event->new(60000);
ticker->on_tick => log->write_info("Heartbeat");

watcher = inotify_event->new("/etc/app/config.yaml");
watcher->on_modify => log->write_warning("Config file changed — consider reloading.");
```
