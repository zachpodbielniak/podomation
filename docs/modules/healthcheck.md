# healthcheck — Smart Health Check with State Machine

**Role:** Event Source
**DSL name:** `healthcheck`

Periodically polls a URL via HTTP GET and emits state-transition events based on a HEALTHY -> DEGRADED -> UNHEALTHY state machine. Transitions back to HEALTHY via `on_recovered` after consecutive successes.

---

## Declaration

```
hc = healthcheck->new("https://example.com/health", 30);
```

**Constructor args:** `(url, interval_seconds)`

| Arg | Type | Default | Description |
|-----|------|---------|-------------|
| `url` | string | required | URL to health-check via HTTP GET |
| `interval_seconds` | uint | `30` | Seconds between health checks |

---

## Events (Source)

### `on_healthy`
Fires on each successful check while in the HEALTHY state.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `url` | string | Health check URL |
| `status_code` | uint32 | HTTP status code |
| `state` | string | Current health state (`"healthy"`) |
| `consecutive_failures` | uint32 | Current consecutive failure count (0) |
| `consecutive_successes` | uint32 | Current consecutive success count |
| `response_time_ms` | uint32 | Response time in milliseconds |

### `on_degraded`
Fires on the first failure after being HEALTHY (transitions to DEGRADED).

**Event data:** same as `on_healthy`, plus:

| Key | Type | Description |
|-----|------|-------------|
| `error` | string | Error message (if connection failed) |

### `on_unhealthy`
Fires when consecutive failures reach the threshold (transitions to UNHEALTHY).

**Event data:** same as `on_degraded`

### `on_recovered`
Fires when transitioning from DEGRADED/UNHEALTHY back to HEALTHY after 2 consecutive successes.

**Event data:** same as `on_healthy`

---

## Configuration

```yaml
modules:
  healthcheck:
    default_interval_seconds: 30
    default_timeout_seconds: 10
    consecutive_failures: 3
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `default_interval_seconds` | uint | `30` | Default polling interval |
| `default_timeout_seconds` | uint | `10` | HTTP request timeout |
| `consecutive_failures` | uint | `3` | Failures needed to transition to UNHEALTHY |

---

## State Machine

```
HEALTHY --(1st failure)--> DEGRADED --(threshold failures)--> UNHEALTHY
   ^                                                              |
   +-------- RECOVERED <--(2 consecutive successes)---------------+
```

---

## Example

```
hc = healthcheck->new("https://api.example.com/health", 60);
hc->on_degraded => log->write_warning("Service degraded: {url}");
hc->on_unhealthy => email->send("ops@example.com", "Service DOWN: {url}");
hc->on_recovered => log->write_info("Service recovered: {url}");
```
