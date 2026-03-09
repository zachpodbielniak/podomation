# event_store — Event Recording and Replay

**Role:** Combined (Source + Handler)
**DSL name:** `event_store`

Records events to a JSONL file with microsecond-precision timestamps. Supports replay with time range filtering, making it useful for debugging, testing, and audit trails. The engine can also automatically record all events when configured.

---

## Declaration

```
pod recorder = event_store->new();
```

No constructor arguments. Configuration is via YAML.

---

## Events (Source)

### `on_replay`
Emitted for each event during a replay operation.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `original_event_name` | string | Name of the recorded event |
| `original_source` | string | Name of the source that produced the event |
| `timestamp` | string | ISO 8601 timestamp when the event was recorded |
| `event_data` | string | JSON-serialized original event payload |

---

## Handler Actions

### `record`
Record an event to the store file.

**Parameters:** `(event_name, source_name, event_data_json)`

| Arg | Type | Description |
|-----|------|-------------|
| `event_name` | string | Name of the event to record |
| `source_name` | string | Name of the source module |
| `event_data_json` | string | JSON string of the event payload |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `recorded` | boolean | Whether the event was recorded (false if recording is disabled) |

### `start_recording`
Enable event recording at runtime.

**Parameters:** none

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `recording` | boolean | Always `true` after this call |

### `stop_recording`
Disable event recording at runtime.

**Parameters:** none

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `recording` | boolean | Always `false` after this call |

### `replay`
Replay recorded events, optionally filtered by time range. Emits `on_replay` for each matching event.

**Parameters:** `(from_iso, to_iso)` -- both optional

| Arg | Type | Description |
|-----|------|-------------|
| `from_iso` | string | ISO 8601 lower bound (inclusive). Empty string = no lower bound. |
| `to_iso` | string | ISO 8601 upper bound (inclusive). Empty string = no upper bound. |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `replayed` | int32 | Number of events replayed |
| `total` | int32 | Total events in the store file |

### `count`
Count the total number of recorded events.

**Parameters:** none

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `count` | int32 | Total number of events in the store |

### `clear`
Truncate the event store file, removing all recorded events.

**Parameters:** none

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `cleared` | boolean | Whether the file was truncated successfully |

---

## Configuration

```yaml
modules:
  event_store:
    enabled: true
    recording: true
    store_path: "/var/lib/podomation/events.jsonl"
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `enabled` | boolean | `false` | Enable the event store module |
| `recording` | boolean | `false` | Start recording events immediately |
| `store_path` | string | `/var/lib/podomation/events.jsonl` | Path to the JSONL storage file |

### Engine-Level Recording

When `event_store.enabled` and `event_store.recording` are both `true`, the engine automatically records **all** events in `on_event_fired_cb`. This captures every event that flows through the system without requiring explicit DSL wiring.

---

## CLI Replay

The `podomation replay` command reads the event store file directly:

```bash
# Replay all events
podomation replay

# With explicit store file
podomation replay --store /path/to/events.jsonl

# Filter by time range
podomation replay --from 2026-03-01T00:00:00Z --to 2026-03-02T00:00:00Z

# Pipe to jq for analysis
podomation replay | jq -r '.event_name' | sort | uniq -c | sort -rn
```

---

## JSONL Format

Each line in the store file is a JSON object:

```json
{"timestamp":"2026-03-06T14:30:00.123456Z","event_name":"on_tick","source_name":"timer_1","event_data":"{}"}
```

---

## Examples

### Runtime recording control via HTTP

```
pod api = http_event->new(9090);
api->on_request where result->path == "/recording/start" => event_store->start_recording();
api->on_request where result->path == "/recording/stop" => event_store->stop_recording();
api->on_request where result->path == "/replay" => event_store->replay();
api->on_request where result->path == "/events/count" => event_store->count();
api->on_request where result->path == "/events/clear" => event_store->clear();
```

### Replay with time range and react to replayed events

```
pod recorder = event_store->new();
recorder->on_replay => log->write_info("Replay: {original_event_name} from {original_source} at {timestamp}");
```

### Replay a specific time window via DSL

```
pod trigger = timer_event->new_oneshot(1000);
trigger->on_tick => event_store->replay("2026-03-06T00:00:00Z", "2026-03-06T23:59:59Z");
```
