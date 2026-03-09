# cert_monitor — TLS Certificate Expiry Monitoring

**Role:** Event Source
**DSL name:** `cert_monitor`

Periodically connects to a remote host via TLS, inspects the peer certificate, and emits events based on whether the certificate is expiring soon, still valid, or unreachable.

---

## Declaration

```
tls = cert_monitor->new("example.com", 443);
```

**Constructor args:** `(hostname, port)`

| Arg | Type | Default | Description |
|-----|------|---------|-------------|
| `hostname` | string | `"localhost"` | Hostname to monitor |
| `port` | uint | `443` | TLS port to connect to |

---

## Events (Source)

### `on_expiring`
Fires when the certificate will expire within the configured `warning_days` threshold.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `hostname` | string | Monitored hostname |
| `port` | uint32 | TLS port |
| `days_remaining` | int32 | Days until certificate expires |
| `expiry_date` | string | ISO 8601 expiry date |
| `issuer` | string | Certificate issuer name |
| `subject` | string | Certificate subject name |

### `on_valid`
Fires when the certificate is valid and not within the warning threshold.

**Event data:** same as `on_expiring`

### `on_error`
Fires when the TLS connection fails or the certificate cannot be retrieved.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `hostname` | string | Monitored hostname |
| `port` | uint32 | TLS port |
| `error` | string | Error message |

---

## Configuration

```yaml
modules:
  cert_monitor:
    warning_days: 30
    check_interval_seconds: 86400
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `warning_days` | uint | `30` | Fire `on_expiring` when days remaining <= this value |
| `check_interval_seconds` | uint | `86400` | Seconds between certificate checks |

---

## Example

```
tls = cert_monitor->new("example.com", 443);
tls->on_expiring => email->send("admin@example.com", "Certificate expires in {days_remaining} days");
tls->on_error => log->write_error("TLS check failed: {error}");
```
