# dns_monitor — DNS Record Change Detection

**Role:** Event Source
**DSL name:** `dns_monitor`

Periodically resolves a hostname and compares the result against the previously observed value. Emits `on_changed` when the records differ or `on_same` when they match.

---

## Declaration

```
dns = dns_monitor->new("example.com", "A");
```

**Constructor args:** `(hostname, record_type)`

| Arg | Type | Default | Description |
|-----|------|---------|-------------|
| `hostname` | string | `"localhost"` | Hostname to monitor |
| `record_type` | string | `"A"` | DNS record type: `A`, `AAAA`, `MX`, `SRV`, `TXT`, `NS`, `SOA` |

---

## Events (Source)

### `on_changed`
Fires when the DNS resolution result differs from the previous check.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `hostname` | string | Monitored hostname |
| `record_type` | string | Record type queried |
| `current` | string | Current resolved value(s), comma-separated |
| `previous` | string | Previous resolved value(s), comma-separated |

### `on_same`
Fires when the DNS resolution result matches the previous check.

**Event data:** same as `on_changed`

---

## Configuration

```yaml
modules:
  dns_monitor:
    check_interval_seconds: 300
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `check_interval_seconds` | uint | `300` | Seconds between DNS checks |

---

## Example

```
dns = dns_monitor->new("example.com", "A");
dns->on_changed => log->write_warning("DNS changed: {previous} -> {current}");
dns->on_changed => webhook->post("https://notify.example.com/dns-change");
```
