# matrix — Matrix Chat

**Role:** Combined (Source + Handler)
**DSL name:** `matrix`

Polls the Matrix client-server API `/sync` endpoint for new messages, reactions, edits, redactions, membership changes, topic/name changes, and typing indicators. Provides a comprehensive set of handler actions covering all common Matrix client-server API operations.

---

## Declaration

```
room = matrix->new("!abc123:matrix.org");
```

**Constructor args:** `(room_id)`

| Arg | Type | Description |
|-----|------|-------------|
| `room_id` | string | Matrix room ID to monitor (e.g. `"!abc123:matrix.org"`) |

---

## Events (Source)

### `on_message`
Fires for each `m.room.message` event with `msgtype` of `m.text`, `m.notice`, or `m.emote`.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `sender` | string | Matrix user ID of the sender |
| `body` | string | Message body text |
| `room_id` | string | Room ID |
| `event_id` | string | Matrix event ID |
| `msgtype` | string | Message type (e.g. `"m.text"`) |
| `format` | string | Format identifier (e.g. `"org.matrix.custom.html"`) — optional |
| `formatted_body` | string | HTML body (if formatted) — optional |
| `mentioned_users` | string | Comma-separated list of mentioned user IDs from m.mentions — optional |

### `on_mention`
Fires when the bot's `user_id` appears in the message body or in the `m.mentions.user_ids` array. Emits the same event data as `on_message`.

**Event data:** same as `on_message`

### `on_image`
Fires for `m.room.message` events with `msgtype` of `m.image`.

**Event data:** same as `on_message` (body contains the image caption/filename)

### `on_file`
Fires for `m.room.message` events with non-image, non-text msgtypes (`m.file`, `m.video`, `m.audio`, etc.).

**Event data:** same as `on_message`

### `on_reaction`
Fires when an `m.reaction` event is received.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `sender` | string | Matrix user ID of the reactor |
| `room_id` | string | Room ID |
| `event_id` | string | Event ID of the reaction itself |
| `target_event_id` | string | Event ID of the message being reacted to |
| `key` | string | The emoji or reaction key |

### `on_redaction`
Fires when an `m.room.redaction` event is received.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `sender` | string | Matrix user ID who performed the redaction |
| `room_id` | string | Room ID |
| `event_id` | string | Event ID of the redaction event |
| `redacted_event_id` | string | Event ID of the redacted message |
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
| `original_event_id` | string | Event ID of the original message being edited |

### `on_join`
Fires when a user joins the room (`m.room.member` with `membership: join`).

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `sender` | string | Matrix user ID of the joining member |
| `room_id` | string | Room ID |
| `event_id` | string | Event ID |
| `display_name` | string | Display name of the joining member (if set) |

### `on_leave`
Fires when a user leaves the room (`m.room.member` with `membership: leave`).

**Event data:** same as `on_join`

### `on_invite`
Fires when the bot is invited to a room (`m.room.member` with `membership: invite`).

**Event data:** same as `on_join`

### `on_topic_change`
Fires when the room topic is changed (`m.room.topic` state event).

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `sender` | string | Matrix user ID who changed the topic |
| `room_id` | string | Room ID |
| `event_id` | string | Event ID |
| `topic` | string | New room topic text |

### `on_room_name_change`
Fires when the room display name is changed (`m.room.name` state event).

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `sender` | string | Matrix user ID who changed the name |
| `room_id` | string | Room ID |
| `event_id` | string | Event ID |
| `name` | string | New room display name |

### `on_typing`
Fires when a typing indicator is received in the room ephemeral events.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `user_ids` | string | Comma-separated list of currently-typing user IDs |
| `room_id` | string | Room ID |

---

## Handler Actions

### `send_message`
Send a plain text message to the configured room.

**Parameters:** `(message_text)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `message_text` | string | yes | Plain text message to send |

**Result:** `a{sv}` — `sent` (boolean), `event_id` (string)

---

### `send_notice`
Send an `m.notice` message (bot-style; many clients suppress desktop notifications for notices).

**Parameters:** `(message_text)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `message_text` | string | yes | Notice text to send |

**Result:** `a{sv}` — `sent` (boolean), `event_id` (string)

---

### `send_emote`
Send an `m.emote` message (displayed as `/me ...` action text).

**Parameters:** `(action_text)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `action_text` | string | yes | Emote action text |

**Result:** `a{sv}` — `sent` (boolean), `event_id` (string)

---

### `send_formatted`
Send an HTML-formatted message with optional `m.mentions` for notifications.

**Parameters:** `(plain_body, html_body, mention_user_ids)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `plain_body` | string | yes | Plain text fallback body |
| `html_body` | string | yes | HTML formatted message body |
| `mention_user_ids` | string | no | Comma-separated Matrix user IDs to mention |

**Result:** `a{sv}` — `sent` (boolean), `event_id` (string)

---

### `send_image`
Upload a local image file and send it as an `m.image` message.

**Parameters:** `(file_path, alt_text)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `file_path` | string | yes | Local path to the image file |
| `alt_text` | string | no | Alt text / caption for the image |

**Result:** `a{sv}` — `sent` (boolean), `event_id` (string), `content_uri` (string)

---

### `upload_file`
Upload a file to the Matrix content repository and return its `mxc://` URI without sending a room message.

**Parameters:** `(file_path, mime_type)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `file_path` | string | yes | Local path to the file |
| `mime_type` | string | no | MIME type (default: `application/octet-stream`) |

**Result:** `a{sv}` — `success` (boolean), `content_uri` (string)

---

### `edit_message`
Edit an existing message using the `m.replace` relationship.

**Parameters:** `(original_event_id, new_body, new_html_body)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `original_event_id` | string | yes | Event ID of the message to edit |
| `new_body` | string | yes | New plain text body |
| `new_html_body` | string | no | New HTML formatted body |

**Result:** `a{sv}` — `sent` (boolean), `event_id` (string)

---

### `send_reaction`
Send an emoji reaction to a message.

**Parameters:** `(event_id, emoji)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `event_id` | string | yes | Event ID of the message to react to |
| `emoji` | string | yes | Emoji reaction key |

**Result:** `a{sv}` — `sent` (boolean), `event_id` (string)

---

### `redact`
Redact (delete) a message from the room.

**Parameters:** `(event_id, reason)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `event_id` | string | yes | Event ID to redact |
| `reason` | string | no | Reason for redaction |

**Result:** `a{sv}` — `sent` (boolean), `event_id` (string)

---

### `set_topic`
Set the room topic via a state event.

**Parameters:** `(topic)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `topic` | string | yes | New room topic text |

**Result:** `a{sv}` — `success` (boolean)

---

### `set_room_name`
Set the room display name via a state event.

**Parameters:** `(name)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `name` | string | yes | New room display name |

**Result:** `a{sv}` — `success` (boolean)

---

### `invite_user`
Invite a user to the configured room.

**Parameters:** `(user_id)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `user_id` | string | yes | Matrix user ID to invite |

**Result:** `a{sv}` — `success` (boolean)

---

### `kick_user`
Kick a user from the configured room.

**Parameters:** `(user_id, reason)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `user_id` | string | yes | Matrix user ID to kick |
| `reason` | string | no | Reason for kick |

**Result:** `a{sv}` — `success` (boolean)

---

### `ban_user`
Ban a user from the configured room.

**Parameters:** `(user_id, reason)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `user_id` | string | yes | Matrix user ID to ban |
| `reason` | string | no | Reason for ban |

**Result:** `a{sv}` — `success` (boolean)

---

### `unban_user`
Unban a previously banned user.

**Parameters:** `(user_id)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `user_id` | string | yes | Matrix user ID to unban |

**Result:** `a{sv}` — `success` (boolean)

---

### `join_room`
Join a room by room ID or room alias.

**Parameters:** `(room_id_or_alias)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `room_id_or_alias` | string | yes | Room ID (`!abc:server.com`) or alias (`#name:server.com`) |

**Result:** `a{sv}` — `success` (boolean), `response` (string, JSON)

---

### `leave_room`
Leave the currently configured room.

**Parameters:** none

**Result:** `a{sv}` — `success` (boolean)

---

### `send_typing`
Send a typing notification to the room.

**Parameters:** `(typing, timeout_ms)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `typing` | string | yes | `"true"` to start typing, `"false"` to stop |
| `timeout_ms` | string | no | Timeout in milliseconds (default: `30000`) |

**Result:** `a{sv}` — `success` (boolean)

---

### `get_event`
Fetch a specific Matrix event by ID.

**Parameters:** `(event_id)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `event_id` | string | yes | Matrix event ID to fetch |

**Result:** `a{sv}` — `success` (boolean), `response` (string, JSON event object)

---

### `get_profile`
Fetch a user's Matrix profile (display name and avatar URL).

**Parameters:** `(user_id)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `user_id` | string | yes | Matrix user ID to look up |

**Result:** `a{sv}` — `success` (boolean), `response` (string, JSON with `displayname`, `avatar_url`)

---

### `get_room_info`
Fetch the full room state (name, topic, canonical alias, members, etc.).

**Parameters:** none

**Result:** `a{sv}` — `success` (boolean), `response` (string, JSON array of state events)

---

### `resolve_alias`
Resolve a Matrix room alias to a room ID and server list.

**Parameters:** `(alias)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `alias` | string | yes | Room alias (e.g. `#room:server.com`) |

**Result:** `a{sv}` — `success` (boolean), `response` (string, JSON with `room_id`, `servers`)

---

### `set_read_marker`
Mark messages as read up to a given event (sets both `m.fully_read` and `m.read`).

**Parameters:** `(event_id)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `event_id` | string | yes | Event ID to mark as read up to |

**Result:** `a{sv}` — `success` (boolean)

---

### `read_history`
Fetch recent messages from the room using the `/messages` API.

**Parameters:** `(limit)`

| Arg | Type | Required | Description |
|-----|------|----------|-------------|
| `limit` | string | no | Maximum number of messages (default 10, max 100) |

**Result:** `a{sv}` — `success` (boolean), `messages` (string, JSON)

---

### `get_members`
List the joined members of the room.

**Parameters:** none

**Result:** `a{sv}` — `success` (boolean), `members` (string, JSON)

---

## Configuration

```yaml
modules:
  matrix:
    enabled: true
    homeserver: "https://matrix.example.com"
    access_token: "syt_..."
    user_id: "@bot:matrix.example.com"
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `enabled` | boolean | `false` | Enable the matrix module |
| `homeserver` | string | `null` | Matrix homeserver base URL |
| `access_token` | string | `null` | Matrix access token for authentication |
| `user_id` | string | `null` | Bot's Matrix user ID (used for mention detection and typing notifications) |

---

## Examples

### Simple bot that responds to mentions

```
room = matrix->new("!ops:matrix.example.com");
room->on_mention => matrix->send_message("I heard you! How can I help?");
room->on_mention => matrix->send_reaction("{event_id}", "👀");
```

### Formatted HTML with m.mentions notifications

```
room->on_mention => matrix->send_formatted(
  "Hello {sender}! Check the docs.",
  "Hello <b>{sender}</b>! Check the <a href=\"https://docs.example.com\">docs</a>.",
  "@admin:matrix.example.com"
);
```

### Welcome new joiners

```
room->on_join => matrix->send_notice("Welcome, {display_name}!");
```

### Health alerts forwarded to Matrix

```
pod api = healthcheck->new("https://api.example.com/health", 60);
api->on_unhealthy => matrix->send_formatted(
  "ALERT: {url} is DOWN ({consecutive_failures} failures)",
  "🚨 <b>DOWN:</b> {url} ({consecutive_failures} failures)",
  "@oncall:matrix.example.com"
);
api->on_recovered => matrix->send_message("Resolved: {url} is back");
```

### Auto-moderation with redact and ban

```
res spam := room->on_message => transform->filter("body", "contains", "spam-link.com");
if spam->passed == "true" {
  room->on_message => matrix->redact("{event_id}", "Spam");
  room->on_message => matrix->ban_user("{sender}", "Spam");
}
```

### Invite an admin to newly joined rooms

```
room->on_invite => matrix->invite_user("@admin:matrix.example.com");
```

### Edit a bot response

```
res sent := room->on_mention => matrix->send_message("Thinking...");
room->on_mention => matrix->edit_message("{sent.event_id}", "Done! Here is your answer.");
```

### Audit trail for all room events

```
room->on_reaction    => log->write_info("Reaction: {sender} {key} on {target_event_id}");
room->on_edit        => log->write_info("Edit by {sender}: {body}");
room->on_redaction   => log->write_info("Redacted by {sender}: {redacted_event_id}");
room->on_join        => log->write_info("Joined: {display_name} ({sender})");
room->on_leave       => log->write_info("Left: {display_name} ({sender})");
room->on_topic_change => log->write_info("Topic changed to: {topic}");
```
