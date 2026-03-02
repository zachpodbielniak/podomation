# print — Console Output

**Role:** Event Handler
**DSL name:** `print`

Writes text to stdout. Handy for debugging, demos, and simple CLI scripts.

---

## Handler Actions

### `string_line`

Print a message followed by a newline.

### `string`

Print a message without a trailing newline.

**Parameters:** `s` — the string to print

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `message` | `s` | The string that was printed |

---

## Example

```
ticker = timer_event->new(1000);
ticker->on_tick => print->string_line("tick");

engine_event->on_startup => print->string_line("Ready.");
engine_event->on_shutdown => print->string_line("Goodbye.");
```
