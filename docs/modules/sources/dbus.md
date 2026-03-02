# dbus_event — D-Bus Signal Subscription

**Role:** Event Source
**DSL name:** `dbus_event`

Subscribes to D-Bus signals on the session or system bus. When a matching signal arrives, it fires an `on_signal` event with the signal details as event data.

---

## Declaration

```
bus = dbus_event->new("org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager", "org.freedesktop.NetworkManager");
```

**Constructor args:** `(bus_name, object_path, interface_name)`

| Arg | Type | Description |
|-----|------|-------------|
| `bus_name` | string | D-Bus well-known bus name |
| `object_path` | string | D-Bus object path to filter signals on |
| `interface_name` | string | D-Bus interface name to filter signals from |

---

## Events (Source)

### `on_signal`
Fires when a matching D-Bus signal is received.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `sender` | string | Bus name of the signal sender |
| `signal_name` | string | Name of the D-Bus signal |
| `interface` | string | Interface the signal belongs to |
| `object_path` | string | Object path of the signal source |
| `parameters` | string | GVariant print representation of the signal parameters |

---

## Configuration

```yaml
modules:
  dbus:
    use_system_bus: false
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `use_system_bus` | bool | `false` | Connect to the system bus instead of the session bus |

---

## Example

```
nm = dbus_event->new("org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager", "org.freedesktop.NetworkManager");
nm->on_signal => log->write_info("D-Bus signal: {signal_name}");
```
