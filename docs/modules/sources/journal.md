# journal_event — Systemd Journal Watcher

**Role:** Event Source
**DSL name:** `journal_event`

Watches the systemd journal by spawning `journalctl --follow --output=json` and parsing each JSON line. When a matching entry is found, it fires an `on_entry` event with the journal fields as event data.

---

## Declaration

```
j = journal_event->new("sshd");
```

**Constructor args:** `(match_filter)`

| Arg | Type | Description |
|-----|------|-------------|
| `match_filter` | string | Journal match filter string (e.g. unit name or pattern) |

---

## Events (Source)

### `on_entry`
Fires for each journal entry that passes the configured filters.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `message` | string | The `MESSAGE` field from the journal entry |
| `unit` | string | The `_SYSTEMD_UNIT` field |
| `priority` | string | The `PRIORITY` field (0-7) |
| `identifier` | string | The `SYSLOG_IDENTIFIER` field |
| `pid` | string | The `_PID` field |

---

## Configuration

```yaml
modules:
  journal:
    match_unit: "sshd.service"
    match_pattern: "Failed password"
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `match_unit` | string | `null` | Systemd unit to filter with `--unit` |
| `match_pattern` | string | `null` | Regex pattern to match against `MESSAGE` field |

---

## Example

```
j = journal_event->new("sshd");
j->on_entry => log->write_warning("Journal: {message}");
```
