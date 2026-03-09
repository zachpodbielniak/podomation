# webhook — Outbound Webhook

**Role:** Event Handler
**DSL name:** `webhook`

Posts the triggering event's data as a JSON payload to an HTTP endpoint via POST.
The entire event data dictionary is serialized automatically — no manual formatting needed.

---

## Handler Actions

### `post`

POST the event data as JSON to a URL.

**Parameters:** `s` — the target URL (first positional argument)

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `status_code` | `u` | HTTP status code from the server |
| `url` | `s` | URL that was POSTed to |
| `response_body` | `s` | Response body from the server |

The request body is the triggering event's data serialized as a JSON object.
The `Content-Type` header is set to `application/json`.

---

## Configuration

```yaml
modules:
  webhook:
    timeout_seconds: 30   # Request timeout (default: 30)
```

---

## Example

```
# Forward file change events to a remote hook
uploads = inotify_event->new("/var/uploads");
uploads->on_create => webhook->post("https://hooks.example.com/new-upload");

# Alert on IP change
ip_watch = public_ip_event->new("203.0.113.42");
ip_watch->on_different => webhook->post("https://hooks.example.com/ip-changed");
```
