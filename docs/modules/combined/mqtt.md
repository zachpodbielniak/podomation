# mqtt_event — MQTT Message Queue

**Role:** Combined (Source + Handler)
**DSL name:** `mqtt_event`

Connects to an MQTT 3.1.1 broker for pub/sub messaging. As a source, it fires
`on_message` for every received message. As a handler, it publishes messages
to a topic.

---

## Events (Source)

### `on_message`

Fires when a message is received on a subscribed topic.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `topic` | `s` | The topic the message arrived on |
| `payload` | `s` | Message payload as a string |

---

## Handler Actions

### `publish`

Publish a message to a topic.

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `topic` | `s` | yes | Topic to publish to |
| `payload` | `s` | no | Message payload |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `success` | `b` | Whether the publish succeeded |
| `topic` | `s` | Topic published to |
| `error` | `s` | Error message (only present on failure) |

---

## Configuration

```yaml
modules:
  mqtt:
    broker_uri: "mqtt://broker.example.com:1883"
    client_id: "podomation"
    keepalive_seconds: 60
```

| Field | Default | Description |
|-------|---------|-------------|
| `broker_uri` | — | MQTT broker URI (required) |
| `client_id` | `"podomation"` | MQTT client identifier |
| `keepalive_seconds` | `60` | Keepalive ping interval |

---

## Example

```
mq = mqtt_event->new();

# Forward sensor readings to a webhook
mq->on_message => webhook->post("https://api.example.com/sensor");

# Publish a heartbeat every minute
ticker = timer_event->new(60000);
ticker->on_tick => mq->publish({"topic": "status/heartbeat", "payload": "ok"});
```
