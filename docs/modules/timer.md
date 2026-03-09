# timer — Periodic Timer

**Role:** Event Source
**DSL name:** `timer`

Fires `on_tick` at a fixed interval. The simplest way to run something repeatedly.

---

## Declaration

```
ticker = timer->new(1000);
```

The constructor takes the interval in **milliseconds**.

| Value | Interval |
|-------|----------|
| `100` | 10 Hz |
| `1000` | 1 second |
| `60000` | 1 minute |

---

## Events

### `on_tick`

Fires once per interval.

**Event data:** `a{sv}` (empty — no payload)

```
ticker->on_tick => print->string_line("hello");
```

---

## Configuration

No global config fields. The interval is set entirely via the constructor argument.

---

## Example

```
# Print a status line every 5 seconds
slow = timer->new(5000);
slow->on_tick => network->http_get("http://localhost:8080/status");

# Fast heartbeat
fast = timer->new(500);
fast->on_tick => log->write_debug("heartbeat");
```
