# network — HTTP Client

**Role:** Event Handler
**DSL name:** `network`

Makes outbound HTTP requests using libsoup. Useful for polling APIs, health checks,
and triggering remote actions.

---

## Handler Actions

### `http_get`

Perform an HTTP GET request.

**Parameters:** `s` — URL

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `status_code` | `u` | HTTP status code |
| `message_body` | `s` | Response body |
| `response_header` | `a{ss}` | Response headers as a string dict |

### `http_post`

Perform an HTTP POST request.

**Parameters:** positional tuple — `(url, body)`

| Position | Type | Description |
|----------|------|-------------|
| 0 | `s` | URL |
| 1 | `s` | Request body |

**Result:** same as `http_get`

---

## Configuration

```yaml
modules:
  network:
    timeout_seconds: 30   # Request timeout (default: 30)
```

---

## Example

```
# Poll a health endpoint every minute
ticker = timer_event->new(60000);
ticker->on_tick => network->http_get("http://localhost:8080/health");

# Post sensor data on file change
sensor = inotify_event->new("/tmp/sensor.json");
sensor->on_modify => network->http_post("https://api.example.com/ingest", "data");
```
