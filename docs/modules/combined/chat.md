# chat_event — Matrix Chat

**Role:** Combined (Source + Handler)
**DSL name:** `chat_event`

Polls the Matrix client-server API `/sync` endpoint for new messages, reactions, edits, and redactions. Provides handler actions to send messages (plain and formatted HTML with m.mentions), upload images, react, redact messages, read history, and list room members.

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
| `format` | string | Format identifier (e.g. `"org.matrix.custom.html"`) |
| `formatted_body` | string | HTML body (if formatted) |
| `mentioned_users` | string | Comma-separated list of mentioned user IDs from m.mentions |

### `on_mention`
Fires when the bot's `user_id` appears in the message body or in the `m.mentions.user_ids` array. Emits the same event data as `on_message`.

**Event data:** same as `on_message`

### `on_image`
Fires for `m.room.message` events with `msgtype` of `m.image`.

**Event data:** same as `on_message` (body contains the image caption/filename)

### `on_reaction`
Fires when an `m.reaction` event is received.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `sender` | string | Matrix user ID of the reactor |
| `room_id` | string | Room ID |
| `event_id` | string | Event ID of the reaction itself |
| `relates_to` | string | Event ID of the message being reacted to |
| `reaction_key` | string | The emoji or reaction key |

### `on_redaction`
Fires when an `m.room.redaction` event is received.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `sender` | string | Matrix user ID who performed the redaction |
| `room_id` | string | Room ID |
| `event_id` | string | Event ID of the redaction event |
| `redacts` | string | Event ID of the redacted message |
| `reason` | string | Reason for redaction (if provided) |

### `on_edit`
Fires when a message edit is received (via `m.relates_to` with `rel_type: m.replace`).

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `sender` | string | Matrix user ID of the editor |
| `body` | string | New message body after edit |
| `room_id` | string | Room ID |
| `event_id` | string | Event ID of the edit event |
| `relates_to` | string | Event ID of the original message being edited |

---

## Handler Actions

### `send_message`
Send a plain text message to the configured room.

**Parameters:** `(message_text)` -- string

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `event_id` | string | Matrix event ID of the sent message |
| `sent` | boolean | Whether the message was sent successfully |

### `send_formatted`
Send an HTML-formatted message with optional m.mentions for notifications.

**Parameters:** `(room_id, html_body, mention_user_ids)`

| Arg | Type | Description |
|-----|------|-------------|
| `room_id` | string | Target room ID |
| `html_body` | string | HTML message body |
| `mention_user_ids` | string | Comma-separated Matrix user IDs to mention (triggers notifications) |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `event_id` | string | Matrix event ID of the sent message |
| `sent` | boolean | Whether the message was sent successfully |

### `send_image`
Upload a local image file and send it as an `m.image` message.

**Parameters:** `(room_id, file_path)`

| Arg | Type | Description |
|-----|------|-------------|
| `room_id` | string | Target room ID |
| `file_path` | string | Local path to the image file |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `sent` | boolean | Whether the image was sent successfully |
| `error` | string | Error message (if failed) |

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

### `redact`
Redact (delete) a message from a room.

**Parameters:** `(room_id, event_id, reason)`

| Arg | Type | Description |
|-----|------|-------------|
| `room_id` | string | Room containing the message |
| `event_id` | string | Event ID to redact |
| `reason` | string | Reason for redaction (optional) |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `sent` | boolean | Whether the redaction was sent successfully |
| `error` | string | Error message (if failed) |

### `read_history`
Fetch recent messages from a room using the `/messages` API.

**Parameters:** `(room_id, limit)`

| Arg | Type | Description |
|-----|------|-------------|
| `room_id` | string | Room to fetch history from |
| `limit` | string | Maximum number of messages to retrieve |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `count` | int32 | Number of messages returned |
| `error` | string | Error message (if failed) |

### `get_members`
List the members of a room.

**Parameters:** `(room_id)`

| Arg | Type | Description |
|-----|------|-------------|
| `room_id` | string | Room to list members from |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `count` | int32 | Number of members found |
| `error` | string | Error message (if failed) |

---

## Configuration

```yaml
modules:
  chat:
    enabled: true
    homeserver: "https://matrix.example.com"
    access_token: "syt_..."
    user_id: "@bot:matrix.example.com"
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `enabled` | boolean | `false` | Enable the chat module |
| `homeserver` | string | `null` | Matrix homeserver base URL |
| `access_token` | string | `null` | Matrix access token for authentication |
| `user_id` | string | `null` | Bot's Matrix user ID (used for mention detection) |

---

## Examples

### Simple bot that responds to mentions

```
room = chat_event->new("!ops:matrix.example.com");
room->on_mention => chat_event->send_message("I heard you! How can I help?");
room->on_mention => chat_event->send_reaction("{event_id}", "👀");
```

### Formatted HTML with m.mentions notifications

```
room->on_mention => chat_event->send_formatted(
  "{room_id}",
  "Hello <b>{sender}</b>! Check the <a href=\"https://docs.example.com\">docs</a>.",
  "@admin:matrix.example.com,@oncall:matrix.example.com"
);
```

### Health alerts forwarded to chat

```
pod api = healthcheck->new("https://api.example.com/health", 60);
api->on_unhealthy => chat_event->send_formatted(
  "!ops:matrix.example.com",
  "🚨 <b>DOWN:</b> {url} ({consecutive_failures} failures)",
  "@oncall:matrix.example.com"
);
api->on_recovered => chat_event->send_message("✅ Resolved: {url} is back");
```

### Auto-moderation with redact

```
res spam := room->on_message => transform->filter("body", "contains", "spam-link.com");
if spam->passed == "true" {
  room->on_message => chat_event->redact("{room_id}", "{event_id}", "Spam");
}
```

### Audit trail for reactions, edits, and redactions

```
room->on_reaction => log->write_info("Reaction: {sender} {reaction_key} on {relates_to}");
room->on_edit => log->write_info("Edit by {sender}: {body}");
room->on_redaction => log->write_info("Redacted by {sender}: {redacts}");
```
