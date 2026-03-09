# state_store — Persistent Key-Value Store

**Role:** Event Handler
**DSL name:** `state_store`

In-memory key-value store backed by optional flat-file persistence. Supports set, get, delete, increment, and existence checks.

---

## Handler Actions

### `set`
Store a key-value pair.

**Parameters:** `(key, value)` -- both strings

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `key` | string | The stored key |
| `value` | string | The stored value |
| `stored` | boolean | Always `true` on success |

### `get`
Retrieve a value by key.

**Parameters:** `(key)` -- string

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `key` | string | The requested key |
| `value` | string | The value (empty string if not found) |
| `found` | boolean | Whether the key exists |

### `delete`
Remove a key from the store.

**Parameters:** `(key)` -- string

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `key` | string | The deleted key |
| `deleted` | boolean | Whether the key existed and was removed |

### `increment`
Atomically increment a numeric value. Creates the key with value `1` if it does not exist.

**Parameters:** `(key)` -- string

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `key` | string | The incremented key |
| `value` | string | String representation of the new value |
| `new_value` | int32 | The new numeric value |

### `has`
Check whether a key exists without retrieving its value.

**Parameters:** `(key)` -- string

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `key` | string | The checked key |
| `exists` | boolean | Whether the key exists in the store |

---

## Configuration

```yaml
modules:
  state_store:
    db_path: "/var/lib/podomation/state.db"
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `db_path` | string | `null` | File path for flat-file persistence (loaded on activate, saved on deactivate) |

---

## Example

```
engine_event->on_startup => state_store->set("boot_count", "0");
cron_event->on_schedule => state_store->increment("request_count");
timer_event->on_tick => state_store->get("request_count");
```
