# rate_limiter — Event Rate Limiting & Throttling

**Role:** Event Handler
**DSL name:** `rate_limiter`

Provides sliding-window rate limiting per key using monotonic time. Use it to throttle events before they reach downstream handlers.

---

## Handler Actions

### `check`
Check whether an event is allowed under the rate limit for a given key. Automatically increments the counter if allowed.

**Parameters:** `(key)` or `(key, max_events, window_seconds)`

| Arg | Type | Description |
|-----|------|-------------|
| `key` | string | Rate limit bucket key |
| `max_events` | uint32 | (optional) Override default max events per window |
| `window_seconds` | uint32 | (optional) Override default window duration |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `key` | string | The bucket key |
| `allowed` | boolean | Whether the event is within the rate limit |
| `count` | uint32 | Current event count in the window |
| `remaining` | uint32 | Events remaining before limit is reached |
| `window_reset` | int32 | Seconds until the current window resets |

### `reset`
Clear the rate limit state for a given key.

**Parameters:** `(key)` -- string

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `key` | string | The bucket key |
| `reset` | boolean | Whether the key had existing state that was cleared |

---

## Configuration

```yaml
modules:
  rate_limiter:
    default_max_events: 100
    default_window_seconds: 60
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `default_max_events` | uint | `100` | Maximum events allowed per window |
| `default_window_seconds` | uint | `60` | Window duration in seconds |

---

## Example

```
http_event->on_post => rate_limiter->check("api_calls");
http_event->on_post => rate_limiter->check("per_ip", 10, 60);
engine_event->on_sigusr1 => rate_limiter->reset("api_calls");
```
