# public_ip_event — Public IP Monitor

**Role:** Event Source
**DSL name:** `public_ip_event`

Periodically checks the machine's public IP address and fires an event when it matches
or differs from an expected value. Useful for detecting IP changes on dynamic-IP connections.

---

## Declaration

```
ip_watch = public_ip_event->new("203.0.113.42");
```

The constructor takes the **expected IP address** to compare against.

---

## Events

### `on_same`

The current public IP matches the expected value.

### `on_different`

The current public IP differs from the expected value (IP has changed).

**Event data** (both events): `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `current_ip` | `s` | The IP address returned by the check service |
| `expected_ip` | `s` | The IP address passed to the constructor |

---

## Configuration

```yaml
modules:
  public_ip:
    check_url: "https://api.ipify.org"   # IP check service (default)
    interval_seconds: 300                 # How often to check (default: 300)
```

---

## Example

```
# Alert when IP changes
ip_watch = public_ip_event->new("203.0.113.42");
ip_watch->on_different => webhook->post("https://hooks.example.com/ip-changed");
ip_watch->on_different => log->write_warning("Public IP has changed!");
```
