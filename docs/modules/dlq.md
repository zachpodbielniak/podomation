# dlq — Dead Letter Queue

**Role:** Combined (Source + Handler)
**DSL name:** `dlq`

Stores failed events to a JSONL file for later inspection and replay. Designed to be wired into `on_failure` blocks of `retry` statements so that events that exhaust all retries are preserved rather than silently dropped.

---

## Declaration

```
pod deadletter = dlq->new();
```

No constructor arguments. The store path is configured via YAML.

---

## Events (Source)

### `on_failed_event`
Emitted when a new item is added to the dead letter queue via the `store` handler.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `event_name` | string | Name of the original event that failed |
| `handler_name` | string | Name of the handler that failed |
| `error` | string | Error message from the failure |
| `timestamp` | string | ISO 8601 timestamp of when the failure was stored |
| `params` | string | Serialized parameters from the original event |
| `attempt_count` | string | Number of retry attempts before exhaustion |

---

## Handler Actions

### `store`
Store a failed event in the dead letter queue.

**Parameters:** `(event_name, handler_name, error_msg, params_str)`

| Arg | Type | Description |
|-----|------|-------------|
| `event_name` | string | Name of the failed event |
| `handler_name` | string | Handler that failed |
| `error_msg` | string | Error description |
| `params_str` | string | Serialized event parameters |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `stored` | boolean | Whether the entry was stored successfully |
| `path` | string | Path to the JSONL store file |

### `replay`
Re-emit all stored dead letter entries as `on_failed_event` source events.

**Parameters:** none

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `replayed` | int32 | Number of entries replayed |
| `path` | string | Path to the JSONL store file |

### `list`
Count the number of entries in the dead letter queue.

**Parameters:** none

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `count` | int32 | Number of entries in the DLQ |
| `path` | string | Path to the JSONL store file |

### `clear`
Truncate the dead letter queue file, removing all entries.

**Parameters:** none

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `cleared` | boolean | Whether the file was truncated successfully |

---

## Configuration

```yaml
modules:
  dlq:
    enabled: true
    store_path: "/var/lib/podomation/dlq.jsonl"
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `enabled` | boolean | `false` | Enable the DLQ module |
| `store_path` | string | `/var/lib/podomation/dlq.jsonl` | Path to the JSONL storage file |

---

## JSONL Format

Each line in the store file is a JSON object:

```json
{"timestamp":"2026-03-06T14:30:00Z","event_name":"on_tick","handler_name":"http_get","error":"Connection refused","params":"","attempt_count":3}
```

---

## Examples

### Retry with DLQ fallback

```
retry 3 backoff exponential {
  monitor->on_tick => network->http_get("https://api.example.com");
} on_failure {
  monitor->on_tick => dlq->store("{event_name}", "http_get", "{error}", "");
}
```

### Admin endpoints for DLQ management

```
pod admin = http_event->new(9090);
admin->on_request where result->path == "/dlq/replay" => dlq->replay();
admin->on_request where result->path == "/dlq/list" => dlq->list();
admin->on_request where result->path == "/dlq/clear" => dlq->clear();
```

### React to DLQ entries

```
pod deadletter = dlq->new();
deadletter->on_failed_event => log->write_warning("DLQ: {event_name} failed at {handler_name}: {error}");
deadletter->on_failed_event => email->send("ops@example.com", "alerts@example.com", "DLQ Alert", "{error}");
```
