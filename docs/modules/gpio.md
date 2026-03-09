# gpio — GPIO Pin Control

**Role:** Combined (Source + Handler)
**DSL name:** `gpio`

Controls and monitors GPIO pins via the Linux sysfs interface (`/sys/class/gpio/`).
As a source, it polls the pin value and fires on state changes. As a handler, it
drives the pin high, low, or toggles it.

---

## Declaration

```
led = gpio->new(17);       # GPIO pin 17
button = gpio->new(27);    # GPIO pin 27
```

The constructor takes the GPIO **pin number**.

---

## Events (Source)

Polling interval: 100ms.

### `on_high`

The pin transitioned to a high state (value = 1).

### `on_low`

The pin transitioned to a low state (value = 0).

### `on_change`

The pin state changed (fires for both high→low and low→high).

**Event data:** positional tuple — `(pin_number, boolean_value)`

| Index | Type | Description |
|-------|------|-------------|
| 0 | `u` | GPIO pin number |
| 1 | `b` | Current pin value (`true` = high) |

---

## Handler Actions

### `set_high`

Drive the pin to a high state (value = 1).

### `set_low`

Drive the pin to a low state (value = 0).

### `toggle`

Invert the current pin state.

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `pin` | `u` | GPIO pin number |
| `state` | `s` | `"high"` or `"low"` |
| `value` | `u` | `1` or `0` |

---

## Requirements

The sysfs GPIO interface must be available (`/sys/class/gpio/`). This is standard on
Raspberry Pi and most Linux SBCs. The process must have write access to the GPIO sysfs
entries (typically via the `gpio` group or running as root).

---

## Example

```
# Blink an LED every second
led = gpio->new(17);
ticker = timer_event->new(1000);
ticker->on_tick => led->toggle();

# Log when a button is pressed
button = gpio->new(27);
button->on_high => log->write_info("Button pressed");
button->on_low  => log->write_info("Button released");
```
