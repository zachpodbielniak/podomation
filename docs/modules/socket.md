# socket_event — TCP Socket Server

**Role:** Combined (Source + Handler)
**DSL name:** `socket_event`

Listens for TCP connections, emits events on connect/disconnect/message, and can broadcast messages to all connected clients.

---

## Declaration

```
srv = socket_event->new("0.0.0.0", 9000);
```

**Constructor args:** `(address, port)`

| Arg | Type | Default | Description |
|-----|------|---------|-------------|
| `address` | string | `"0.0.0.0"` | Address to bind the socket server to |
| `port` | uint | `0` | TCP port to listen on |

---

## Events (Source)

### `on_connect`
Fires when a new client connects.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `remote_address` | string | Client IP address |
| `remote_port` | uint32 | Client port |

### `on_message`
Fires for each newline-delimited message received from a client.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `message` | string | The received line |
| `remote_address` | string | Client IP address |
| `remote_port` | uint32 | Client port |

### `on_disconnect`
Fires when a client disconnects.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `remote_address` | string | Client IP address |
| `remote_port` | uint32 | Client port |

---

## Handler Actions

### `send`
Broadcast a message to all connected clients (appends a newline).

**Parameters:** `(message)` -- string

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `sent` | boolean | Whether at least one client received the message |
| `client_count` | uint32 | Number of clients the message was sent to |

---

## Configuration

```yaml
modules:
  socket:
    default_address: "0.0.0.0"
    default_port: 9000
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `default_address` | string | `"0.0.0.0"` | Default bind address |
| `default_port` | uint | `0` | Default TCP port |

---

## Example

```
srv = socket_event->new("0.0.0.0", 9000);
srv->on_connect => log->write_info("Client connected: {remote_address}");
srv->on_message => log->write_info("Received: {message}");
srv->on_disconnect => log->write_info("Client disconnected: {remote_address}");
cron_event->on_schedule => srv->send("heartbeat");
```
