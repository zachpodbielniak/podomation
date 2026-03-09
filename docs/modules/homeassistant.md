# homeassistant -- Home Assistant

**Role:** Combined (Source + Handler)
**DSL name:** `homeassistant`

Connects to a Home Assistant instance via the WebSocket API for real-time event
subscription and the REST API for service calls and entity control.

---

## Declaration

```
ha = homeassistant->new();
```

No constructor arguments. Connection parameters come from the module config.

---

## Events (Source)

### `on_state_changed`

Fired when any entity's state changes. This is the most commonly used event.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `event_type` | `s` | Always `"state_changed"` |
| `entity_id` | `s` | Entity that changed (e.g. `"light.kitchen"`) |
| `new_state` | `s` | New state value (e.g. `"on"`, `"off"`, `"23.5"`) |
| `old_state` | `s` | Previous state value |
| `attributes` | `a{sv}` | Entity attributes (brightness, friendly_name, etc.) |
| `origin` | `s` | Event origin |
| `time_fired` | `s` | ISO 8601 timestamp |

The entity state cache is automatically updated on every `state_changed` event,
allowing `get_state` to return cached values without a REST API call.

### `on_call_service`

Fired when a service call is made in Home Assistant.

### `on_automation_triggered`

Fired when a Home Assistant automation runs.

**Event data:** `a{sv}` with `event_type`, `data` (nested dict with automation details)

### `on_script_started`

Fired when a Home Assistant script begins execution.

### `on_timer_finished`

Fired when a Home Assistant timer entity expires.

### `on_device_tracker`

Fired when a device tracker entity updates (presence detection, GPS updates).

**Event data:** `a{sv}` with `event_type`, `data` (entity_id, GPS coordinates, etc.)

### `on_scene_activated`

Fired when a scene is activated in Home Assistant.

### `on_tag_scanned`

Fired when an NFC tag or QR code is scanned.

**Event data:** `a{sv}` with `event_type`, `data` (tag_id, device_id, etc.)

### `on_event`

Catch-all event that fires for any Home Assistant event type not matched by the
specific events above. Useful for monitoring custom event types.

**Event data:** `a{sv}` with `event_type` and `data` (full event payload as nested dict)

### `on_connected`

Fired when the WebSocket connection to Home Assistant is established and authenticated.

**Event data:** `a{sv}` with `event_type` = `"connected"`

### `on_disconnected`

Fired when the WebSocket connection is lost.

**Event data:** `a{sv}` with `event_type` = `"disconnected"`

---

## Handler Actions

All handler actions communicate with Home Assistant via the REST API using
Bearer token authentication.

### `call_service`

Call any Home Assistant service directly.

**DSL usage:**
```
ha->on_state_changed => homeassistant->call_service("light", "turn_on", "entity_id: light.kitchen");
```

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `domain` | `s` | Yes | Service domain (e.g. `"light"`, `"switch"`, `"climate"`) |
| `service` | `s` | Yes | Service name (e.g. `"turn_on"`, `"set_temperature"`) |
| `entity_id` | `s` | No | Target entity. Also extracted from event data if not specified. |

Additional keys are passed through as service data (e.g. `brightness`, `temperature`).

**Result:** `a{sv}` with `success`, `domain`, `service`, `response`

### `turn_on`

Turn on an entity (light, switch, fan, etc.).

**DSL usage:**
```
homeassistant->turn_on("light.kitchen");
homeassistant->turn_on("light.kitchen", "brightness: 200");
```

**Parameters:** First positional argument is the `entity_id`. Additional key-value
pairs are passed as service data.

**Result:** `a{sv}` with `success`, `entity_id`, `action`

### `turn_off`

Turn off an entity.

**DSL usage:**
```
homeassistant->turn_off("light.kitchen");
```

**Parameters:** Same as `turn_on`.

### `toggle`

Toggle an entity between on and off states.

**DSL usage:**
```
homeassistant->toggle("switch.garage_door");
```

**Parameters:** Same as `turn_on`.

### `set_state`

Set the state of an entity directly via the REST API.

**DSL usage:**
```
homeassistant->set_state("input_boolean.maintenance_mode", "state: on");
```

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `entity_id` | `s` | Yes | Target entity |
| `state` | `s` | Yes | New state value |

Additional keys are set as entity attributes.

**Result:** `a{sv}` with `success`, `entity_id`, `state`

### `fire_event`

Fire a custom event on the Home Assistant event bus.

**DSL usage:**
```
homeassistant->fire_event("custom_event_type");
```

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `event_type` | `s` | Yes | Event type to fire |

Additional keys are included as event data.

**Result:** `a{sv}` with `success`, `event_type`

### `get_state`

Retrieve the current state of an entity. Checks the in-memory entity cache
first (populated by `state_changed` events), then falls back to a REST API call.

**DSL usage:**
```
res state := ha->on_state_changed => homeassistant->get_state("sensor.temperature");
```

**Parameters:** First positional argument or `entity_id` key.

**Result:** `a{sv}` — full entity state object including `state`, `attributes`,
`entity_id`, `last_changed`, `last_updated`, etc.

### `notify`

Send a notification via Home Assistant's notification services.

**DSL usage:**
```
homeassistant->notify("Front door opened!");
homeassistant->notify("Alert!", "title: Security", "target: mobile_app_phone");
```

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `message` | `s` | Yes | Notification message text |
| `title` | `s` | No | Notification title |
| `target` | `s` | No | Specific notify service (e.g. `"mobile_app_phone"`). Defaults to `notify.notify`. |

**Result:** `a{sv}` with `success`, `message`

---

## Configuration

```yaml
modules:
  homeassistant:
    enabled: true
    url: "ws://192.168.1.100:8123/api/websocket"
    access_token: "your_long_lived_access_token"
    auto_reconnect: true
    reconnect_interval_s: 10
    event_filters:
      - state_changed
      - automation_triggered
```

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `enabled` | `bool` | `false` | Enable the module |
| `url` | `string` | `ws://localhost:8123/api/websocket` | WebSocket URL of your HA instance |
| `access_token` | `string` | *(none)* | Long-lived access token for authentication |
| `auto_reconnect` | `bool` | `true` | Reconnect automatically on disconnection |
| `reconnect_interval_s` | `uint` | `10` | Seconds between reconnection attempts |
| `event_filters` | `string[]` | *(none)* | List of HA event types to subscribe to. If empty, subscribes to all events. |

### Getting an Access Token

1. Open your Home Assistant web UI
2. Click your profile icon (bottom-left)
3. Scroll to "Long-Lived Access Tokens"
4. Click "Create Token", give it a name, and copy the token

### Using Secrets

Avoid putting tokens directly in config files. Use the secrets provider:

```yaml
modules:
  homeassistant:
    access_token: "${secret:homeassistant/api_token}"
  secrets:
    provider: "pass"
```

---

## Architecture

The module uses a split architecture with three source files sharing a private header:

- **module.c** — GObject boilerplate, properties, activation, shared helpers
- **source.c** — WebSocket event source (connects, authenticates, subscribes, dispatches)
- **handler.c** — REST API handler (service calls, state queries, notifications)

### WebSocket Connection Flow

```
1. Connect to ws://host:8123/api/websocket
2. Receive {"type": "auth_required"}
3. Send    {"type": "auth", "access_token": "..."}
4. Receive {"type": "auth_ok"}
5. Subscribe to events:
   Send {"id": N, "type": "subscribe_events", "event_type": "state_changed"}
6. Receive event messages:
   {"id": N, "type": "event", "event": {...}}
```

### Entity State Cache

The module maintains an in-memory cache of entity states, updated in real-time
by `state_changed` events. The `get_state` handler checks this cache first,
avoiding a REST API round-trip for recently-changed entities. The cache is
populated automatically — no configuration needed.

### REST API Mapping

Handler actions map to the Home Assistant REST API:

| Handler | HTTP Method | Endpoint |
|---------|-------------|----------|
| `call_service` | POST | `/api/services/{domain}/{service}` |
| `turn_on` | POST | `/api/services/{domain}/turn_on` |
| `turn_off` | POST | `/api/services/{domain}/turn_off` |
| `toggle` | POST | `/api/services/{domain}/toggle` |
| `set_state` | POST | `/api/states/{entity_id}` |
| `fire_event` | POST | `/api/events/{event_type}` |
| `get_state` | GET | `/api/states/{entity_id}` |
| `notify` | POST | `/api/services/notify/{target}` |

The domain is extracted automatically from the `entity_id` (e.g. `light.kitchen` → domain `light`).

---

## Examples

### Motion-activated lights

```
pod motion = homeassistant->new();
res state := motion->on_state_changed
  => homeassistant->get_state("binary_sensor.hallway_motion");
if state->state == "on" {
  motion->on_state_changed
    => homeassistant->turn_on("light.hallway", "brightness: 255");
}
```

### Temperature alert with notification

```
pod temp = homeassistant->new();
res reading := temp->on_state_changed
  => homeassistant->get_state("sensor.outdoor_temp");
if reading->state > "35" {
  temp->on_state_changed
    => homeassistant->notify("High temp: {reading->state}C",
                             "title: Weather Alert",
                             "target: mobile_app_phone");
}
```

### Nightly lights-off via cron

```
pod nightly = cron->new("0 22 * * *");
nightly->on_tick => homeassistant->call_service(
  "light", "turn_off", "entity_id: group.all_lights");
```

### HTTP webhook to toggle a switch

```
pod api = http_event->new(8080);
api->on_post("/toggle/garage")
  => homeassistant->toggle("switch.garage_door");
api->on_post("/toggle/garage")
  => http_event->serve_text("Garage toggled");
```

### Logging all automation triggers

```
pod auto_log = homeassistant->new();
auto_log->on_automation_triggered
  => log->write_info("Automation: {event->entity_id}");
```

### Connection monitoring

```
pod status = homeassistant->new();
status->on_connected
  => log->write_info("HA connected");
status->on_disconnected
  => log->write_warning("HA disconnected — will reconnect");
```

---

## Event Filtering

By default, the module subscribes to **all** Home Assistant events, which can be
noisy. Use `event_filters` to subscribe only to specific event types:

```yaml
modules:
  homeassistant:
    event_filters:
      - state_changed
      - automation_triggered
      - tag_scanned
```

Only events matching the filter list will be received. Connection lifecycle events
(`on_connected`, `on_disconnected`) are always available regardless of filters.

---

## Reconnection

When `auto_reconnect` is enabled (default), the module automatically reconnects
after a disconnection. The reconnection flow:

1. WebSocket closes or connection fails
2. `on_disconnected` event fires
3. Timer starts with `reconnect_interval_s` delay
4. Reconnect attempt starts
5. On success: re-authenticates and re-subscribes to events
6. On failure: schedules another attempt

The reconnect timer is properly cancelled during module deactivation and engine
shutdown to prevent use-after-free.
