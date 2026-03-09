# system — System Commands

**Role:** Event Handler
**DSL name:** `system`

Exposes system-level information and shell command execution.

---

## Handler Actions

### `hostname`

Return the machine's hostname.

**Parameters:** none

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `hostname` | `s` | The system hostname |

### `uptime`

Return the system uptime.

**Parameters:** none

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `uptime` | `s` | Formatted uptime string, e.g. `"2d 4h 13m 7s"` |

### `execute`

Run a shell command (fire-and-forget; stdout is captured but not propagated as an event).

**Parameters:** `s` — the command string (passed to `/bin/sh -c`)

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `stdout` | `s` | Captured stdout output |
| `command` | `s` | The command that was run |

---

## Example

```
# Reload nginx config when certificates change
cert_watch = inotify_event->new("/etc/letsencrypt/live/example.com");
cert_watch->on_modify => system->execute("systemctl reload nginx");

# Log hostname at startup
engine_event->on_startup => system->hostname();
```
