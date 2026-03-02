# chat_event — Matrix Chat

**Role:** Combined (Source + Handler)
**DSL name:** `chat_event`

Polls the Matrix client-server API `/sync` endpoint for new messages and emits source events. Provides handler actions to send messages and reactions via the Matrix API.

---

## Declaration

```
room = chat_event->new("!abc123:matrix.org");
```

**Constructor args:** `(room_id)`

| Arg | Type | Description |
|-----|------|-------------|
| `room_id` | string | Matrix room ID to monitor (e.g. `"!abc123:matrix.org"`) |

---

## Events (Source)

### `on_message`
Fires for each `m.room.message` event received in the room.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `sender` | string | Matrix user ID of the sender |
| `body` | string | Message body text |
| `room_id` | string | Room ID |
| `event_id` | string | Matrix event ID |
| `msgtype` | string | Message type (e.g. `"m.text"`) |

### `on_mention`
Fires when the bot's `user_id` appears in the message body. Emits the same event data as `on_message`.

**Event data:** same as `on_message`

---

## Handler Actions

### `send_message`
Send a text message to the configured room.

**Parameters:** `(message_text)` -- string

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `event_id` | string | Matrix event ID of the sent message |
| `sent` | boolean | Whether the message was sent successfully |

### `send_reaction`
Send an emoji reaction to a message in the configured room.

**Parameters:** `(event_id, emoji)`

| Arg | Type | Description |
|-----|------|-------------|
| `event_id` | string | Matrix event ID of the message to react to |
| `emoji` | string | Emoji reaction key |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `event_id` | string | Target event ID |
| `sent` | boolean | Whether the reaction was sent successfully |

---

## Configuration

```yaml
modules:
  chat:
    homeserver: "https://matrix.example.com"
    access_token: "syt_..."
    user_id: "@bot:matrix.example.com"
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `homeserver` | string | `null` | Matrix homeserver base URL |
| `access_token` | string | `null` | Matrix access token for authentication |
| `user_id` | string | `null` | Bot's Matrix user ID (used for mention detection) |

---

## Example

```
room = chat_event->new("!ops-room:matrix.example.com");
room->on_mention => chat_event->send_message("I heard you! How can I help?");
healthcheck->on_unhealthy => chat_event->send_message("Service DOWN: {url}");
room->on_message => log->write_info("Chat [{sender}]: {body}");
```
