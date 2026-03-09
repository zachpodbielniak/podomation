# gotify -- Gotify Push Notifications

**Role:** Combined (Source + Handler)
**DSL name:** `gotify`

Connects to a [Gotify](https://gotify.net/) server for real-time push notification
streaming via WebSocket and message management via the REST API.

---

## Declaration

```
g = gotify->new();
```

No constructor arguments. Connection parameters come from the module config.

---

## Events (Source)

The source connects to Gotify's WebSocket `/stream` endpoint using a **client token**
to receive real-time push notifications.

### `on_message`

Fired when a new push notification is received.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `id` | `x` (int64) | Gotify message ID |
| `appid` | `x` (int64) | Application ID that sent the message |
| `message` | `s` | Message body text |
| `title` | `s` | Message title |
| `priority` | `x` (int64) | Priority level (0-10) |
| `date` | `s` | ISO 8601 timestamp |
| `extras` | `a{sv}` | Optional extra metadata (present only if non-null) |

### `on_connected`

Fired when the WebSocket connection to Gotify is established.

**Event data:** `a{sv}` with `event_type` = `"connected"`

### `on_disconnected`

Fired when the WebSocket connection is lost.

**Event data:** `a{sv}` with `event_type` = `"disconnected"`

---

## Handler Actions

All handler actions communicate with Gotify via the REST API using an
**application token** for authentication (via the `X-Gotify-Key` header).

### `send_message`

Send a push notification through Gotify.

**DSL usage:**
```
gotify->send_message("Server backup completed");
gotify->send_message("Disk full!", "title: Alert", "priority: 8");
```

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `message` | `s` | Yes | Message body. Also falls back to `event_data` message if not in params. |
| `title` | `s` | No | Message title |
| `priority` | `x` | No | Priority level (0-10). Defaults to module `default_priority`. |

**Requires:** `app_token` must be configured.

**Result:** `a{sv}` with `success` (boolean), `id` (assigned message ID)

### `delete_message`

Delete a specific message by ID.

**DSL usage:**
```
gotify->delete_message("42");
```

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `id` | `x` | Yes | Message ID to delete. Also extracted from `event_data` if not in params. |

**Result:** `a{sv}` with `success`

### `delete_all`

Delete all messages, optionally scoped to a specific application.

**DSL usage:**
```
gotify->delete_all();
gotify->delete_all("appid: 5");
```

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `appid` | `x` | No | If provided, deletes only messages for this application |

**Result:** `a{sv}` with `success`

### `list_messages`

Retrieve messages from the server.

**DSL usage:**
```
res msgs := g->on_connected => gotify->list_messages("limit: 20");
```

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `limit` | `x` | No | Maximum number of messages to return |
| `since` | `x` | No | Return only messages with ID greater than this |
| `appid` | `x` | No | Filter by application ID |

**Result:** `a{sv}` with `success`, `body` (raw JSON response)

### `health`

Check the Gotify server health status. No authentication required.

**DSL usage:**
```
gotify->health();
```

**Result:** `a{sv}` with `success`, `body` (health response)

---

## Configuration

```yaml
modules:
  gotify:
    enabled: true
    url: "http://gotify.example.com:8080"
    client_token: "your_client_token_here"
    app_token: "your_app_token_here"
    auto_reconnect: true
    reconnect_interval_s: 10
    default_priority: 5
```

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `enabled` | `bool` | `false` | Enable the module |
| `url` | `string` | `http://localhost:8080` | Gotify server base URL |
| `client_token` | `string` | *(none)* | Client token for WebSocket streaming (receiving messages) |
| `app_token` | `string` | *(none)* | Application token for REST API (sending messages) |
| `auto_reconnect` | `bool` | `true` | Reconnect automatically on disconnection |
| `reconnect_interval_s` | `uint` | `10` | Seconds between reconnection attempts |
| `default_priority` | `int64` | `5` | Default priority for sent messages (0-10) |

### Token Types

Gotify uses two different token types:

- **Client tokens** are for *receiving* messages. Used by the WebSocket `/stream` endpoint. Create one under Clients in the Gotify web UI.
- **Application tokens** are for *sending* messages. Used by the REST API. Create one under Apps in the Gotify web UI.

You can configure both (combined source + handler), or just one depending on your use case.

### Using Secrets

Avoid putting tokens directly in config files:

```yaml
modules:
  gotify:
    client_token: "${secret:gotify/client_token}"
    app_token: "${secret:gotify/app_token}"
  secrets:
    provider: "pass"
```

---

## Architecture

The module uses a split architecture with three source files sharing a private header:

- **module.c** -- GObject boilerplate, properties, activation, shared helpers
- **source.c** -- WebSocket event source (connects to `/stream`, parses messages, backfills)
- **handler.c** -- REST API handler (send, delete, list messages, health check)

### WebSocket Connection Flow

```
1. Build WebSocket URL: http://host:8080 -> ws://host:8080/stream?token=CLIENT_TOKEN
2. Connect via libsoup WebSocket client
3. Receive JSON messages directly (no handshake/auth required beyond token in URL)
4. Parse each JSON message into GVariant event data
5. Fire "on_message" event
```

### URL Scheme Conversion

The module automatically converts HTTP URLs to WebSocket URLs:

| Input | WebSocket URL |
|-------|---------------|
| `http://host:8080` | `ws://host:8080/stream?token=...` |
| `https://host:8080` | `wss://host:8080/stream?token=...` |
| `ws://host:8080` | `ws://host:8080/stream?token=...` |

### Message Backfill

After a reconnection, the module automatically fetches any messages that were sent
while disconnected using `GET /message?since=<last_id>`. This ensures no messages
are lost during brief connection interruptions. The `last_message_id` is tracked
across the session lifetime.

### REST API Mapping

| Handler | HTTP Method | Endpoint |
|---------|-------------|----------|
| `send_message` | POST | `/message` |
| `delete_message` | DELETE | `/message/{id}` |
| `delete_all` | DELETE | `/message` |
| `list_messages` | GET | `/message` |
| `health` | GET | `/health` |

---

## Examples

### Forward notifications to log

```
pod notifier = gotify->new();
notifier->on_message
  => log->write_info("Gotify [{event->priority}]: {event->title} - {event->message}");
```

### Send notification on cron schedule

```
pod daily = cron->new("0 9 * * *");
daily->on_tick => gotify->send_message(
  "Good morning!", "title: Daily Report", "priority: 3");
```

### Relay webhook to Gotify

```
pod api = http_event->new(8080);
api->on_post("/alert")
  => gotify->send_message("{event->body}", "title: Webhook Alert", "priority: 8");
```

### Connection monitoring

```
pod status = gotify->new();
status->on_connected
  => log->write_info("Gotify WebSocket connected");
status->on_disconnected
  => log->write_warning("Gotify disconnected -- will reconnect");
```

### High-priority message alert

```
pod alerts = gotify->new();
res msg := alerts->on_message
  => log->write_info("Gotify message: {event->title}");
if msg->priority >= "8" {
  alerts->on_message
    => exec->run("notify-send", "URGENT: {event->title}", "{event->message}");
}
```

### Health check via HTTP endpoint

```
pod health = http_event->new(9090);
health->on_get("/health/gotify")
  => gotify->health();
```

### Delete all messages on command

```
pod admin = http_event->new(8080);
admin->on_post("/gotify/clear")
  => gotify->delete_all();
admin->on_post("/gotify/clear")
  => http_event->serve_text("All Gotify messages cleared");
```

---

## Reconnection

When `auto_reconnect` is enabled (default), the module automatically reconnects
after a disconnection. The reconnection flow:

1. WebSocket closes or connection fails
2. `on_disconnected` event fires
3. Timer starts with `reconnect_interval_s` delay
4. Reconnect attempt starts
5. On success: connection established, missed messages backfilled
6. On failure: schedules another attempt

The reconnect timer is properly cancelled during module deactivation and engine
shutdown to prevent use-after-free.

---

## Gotify Priority Levels

Gotify uses numeric priorities. Common conventions:

| Priority | Meaning |
|----------|---------|
| 0 | Minimum -- no notification on clients |
| 1-3 | Low -- quiet notification |
| 4-7 | Normal -- standard notification |
| 8-10 | High -- urgent, may trigger sound/vibration |

The `default_priority` config sets the default for `send_message` when no explicit
priority is provided.
