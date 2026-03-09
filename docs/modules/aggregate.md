# aggregate — Event Buffering & Debounce

**Role:** Combined (Source + Handler)
**DSL name:** `aggregate`

Buffers incoming events and emits them as batches via `on_flush`. Supports windowed buffering (flush after time or count) and debouncing (delay flush until events stop arriving).

---

## Events (Source)

### `on_flush`
Fires when a buffer is flushed, either by the window timer expiring, the buffer reaching `max_events`, or an explicit `flush` / `debounce` trigger.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `key` | string | Buffer key |
| `count` | uint32 | Number of events in the batch |
| `events` | array of variants | The buffered event data payloads |

---

## Handler Actions

### `buffer`
Add the current event data to a named buffer. When the buffer reaches `max_events` or the time window expires, an `on_flush` event is emitted.

**Parameters:** `(key)` or `(key, window_ms, max_events)`

| Arg | Type | Description |
|-----|------|-------------|
| `key` | string | Buffer key (groups events by key) |
| `window_ms` | uint32 | (optional) Override window duration in milliseconds |
| `max_events` | uint32 | (optional) Override max events before auto-flush |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `key` | string | Buffer key |
| `buffered` | boolean | Always `true` on success |
| `pending_count` | uint32 | Current number of events in the buffer |

### `flush`
Immediately flush a named buffer, emitting `on_flush` with all pending events.

**Parameters:** `(key)` -- string

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `key` | string | Buffer key |
| `flushed_count` | uint32 | Number of events flushed |

### `debounce`
Buffer the event and reset the debounce timer. The buffer only flushes after no new events arrive for `window_ms` milliseconds.

**Parameters:** `(key)` or `(key, window_ms)`

| Arg | Type | Description |
|-----|------|-------------|
| `key` | string | Debounce key |
| `window_ms` | uint32 | (optional) Override debounce delay in milliseconds |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `key` | string | Debounce key |
| `debounced` | boolean | Always `true` on success |

---

## Configuration

```yaml
modules:
  aggregate:
    default_window_ms: 1000
    default_max_events: 100
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `default_window_ms` | uint | `1000` | Default time window before auto-flush (ms) |
| `default_max_events` | uint | `100` | Default max events per buffer before auto-flush |

---

## Example

```
# Batch log entries and flush every 5 seconds or 50 events
journal_event->on_entry => aggregate->buffer("logs", 5000, 50);
aggregate->on_flush => webhook->post("https://log-collector.example.com/batch");

# Debounce file change events (wait 2s after last change)
inotify_event->on_modify => aggregate->debounce("file_changes", 2000);
aggregate->on_flush => system->execute("make build");
```
