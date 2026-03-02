# process_event — Subprocess Execution

**Role:** Combined (Source + Handler)
**DSL name:** `process_event`

Runs subprocesses using GSubprocess. As a source, it launches a configured command
and fires when it completes. As a handler, it runs arbitrary commands on demand,
either fire-and-forget or with captured output.

---

## Declaration (as Source)

```
backup = process_event->new("rsync");
```

The constructor takes the command name. Arguments can be passed via configuration
or the `args` property.

---

## Events (Source)

### `on_success`

The subprocess exited with code 0.

### `on_error`

The subprocess exited with a non-zero code, or failed to launch.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `exit_code` | `i` | Process exit code (`-1` on launch failure) |
| `stdout` | `s` | Captured standard output |
| `stderr` | `s` | Captured standard error |

---

## Handler Actions

### `execute`

Launch a command and return immediately (fire-and-forget).

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `command` | `s` | yes | Program to run |
| `args` | `as` | no | Argument list |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `spawned` | `b` | `true` if the process launched successfully |
| `error` | `s` | Error message (only present if `spawned` is `false`) |

### `execute_and_capture`

Launch a command, wait for it to finish, and return its output.

**Parameters:** same as `execute`

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `exit_code` | `i` | Process exit code |
| `stdout` | `s` | Captured standard output |
| `stderr` | `s` | Captured standard error |

> **Note:** `execute_and_capture` blocks the event loop until the process finishes.
> Use it for short-lived commands only.

---

## Example

```
# Run a backup script on a schedule
schedule = cron_event->new("0 2 * * *");
schedule->on_schedule => process_event->execute({"command": "rsync", "args": ["-av", "/data", "/backup"]});

# Capture script output and log it
ticker = timer_event->new(60000);
ticker->on_tick => process_event->execute_and_capture({"command": "df", "args": ["-h"]});
```
