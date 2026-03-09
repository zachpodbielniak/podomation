# email — Email Sender

**Role:** Event Handler
**DSL name:** `email`

Sends email via SMTP using libetpan. Supports STARTTLS and SSL/TLS.

---

## Handler Actions

### `send`

Send an email.

**Parameters:** positional tuple — `(to, from, subject, body)`

| Position | Type | Description |
|----------|------|-------------|
| 0 | `s` | Recipient address |
| 1 | `s` | Sender address |
| 2 | `s` | Subject line |
| 3 | `s` | Message body |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `success` | `b` | Whether the send succeeded |
| `to` | `s` | Recipient |
| `from` | `s` | Sender |
| `subject` | `s` | Subject |

---

## Configuration

```yaml
modules:
  email:
    smtp_server: "smtp.example.com"
    smtp_port: 587
    smtp_protocol: "starttls"   # "starttls", "ssl", or omit for plain
    smtp_user: "user@example.com"
    smtp_pass: "secret"
```

---

## Example

```
# Email an alert when a file changes
watcher = inotify_event->new("/var/log/errors.log");
watcher->on_modify => email->send("ops@example.com", "alerts@example.com", "Log changed", "Check the error log.");
```
