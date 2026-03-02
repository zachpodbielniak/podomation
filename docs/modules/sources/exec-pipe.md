# exec_pipe — Streaming Process Stdout

**Role:** Event Source
**DSL name:** `exec_pipe`

Spawns a child process and reads its stdout line by line. Each line fires an `on_line` event. When the process exits, an `on_exit` event fires with the exit code and total line count.

---

## Declaration

```
tail = exec_pipe->new("tail -f /var/log/syslog");
```

**Constructor args:** `(command)`

| Arg | Type | Description |
|-----|------|-------------|
| `command` | string | Shell command to execute (parsed with `g_shell_parse_argv`) |

---

## Events (Source)

### `on_line`
Fires for each line of stdout output from the child process.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `line` | string | The line content (may be truncated by `max_line_length`) |
| `line_number` | uint32 | 1-based line counter |

### `on_exit`
Fires when the child process exits.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `exit_code` | int32 | Process exit code (-1 if not cleanly exited) |
| `total_lines` | uint32 | Total number of lines read before exit |

---

## Configuration

```yaml
modules:
  exec_pipe:
    max_line_length: 4096
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `max_line_length` | uint | `0` (unlimited) | Truncate lines exceeding this length |

---

## Example

```
tail = exec_pipe->new("tail -f /var/log/syslog");
tail->on_line => log->write_info("{line}");
tail->on_exit => log->write_warning("Process exited with code {exit_code}");
```
