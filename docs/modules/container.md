# container_event — Container Lifecycle & Management

**Role:** Combined (Source + Handler)
**DSL name:** `container_event`

Watches container runtime events (Podman or Docker) via `<runtime> events --format json` and emits source events for container lifecycle changes. Also provides handler actions to start, stop, and restart containers.

---

## Events (Source)

### `on_start`
Fires when a container starts.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `container_id` | string | Container ID |
| `container_name` | string | Container name |
| `image` | string | Container image |
| `action` | string | The runtime action (`"start"`) |
| `status` | string | Status string |

### `on_stop`
Fires when a container is stopped or killed.

**Event data:** same as `on_start`

### `on_die`
Fires when a container process dies.

**Event data:** same as `on_start`

### `on_health`
Fires on container health status changes.

**Event data:** same as `on_start`

---

## Handler Actions

### `start`
Start a new container from an image (runs `<runtime> run -d <target>`).

**Parameters:** `(image_name)` -- string

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `container_id` | string | ID of the newly started container |
| `started` | boolean | Whether the container started successfully |

### `stop`
Stop a running container.

**Parameters:** `(container_id_or_name)` -- string

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `container_id` | string | Container ID or name |
| `stopped` | boolean | Whether the stop succeeded |

### `restart`
Restart a container.

**Parameters:** `(container_id_or_name)` -- string

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `container_id` | string | Container ID or name |
| `restarted` | boolean | Whether the restart succeeded |

---

## Configuration

```yaml
modules:
  container:
    runtime: "podman"
    socket_path: null
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `runtime` | string | `"podman"` | Container runtime: `"podman"` or `"docker"` |
| `socket_path` | string | `null` | Optional custom socket path for the runtime |

---

## Example

```
container_event->on_die => log->write_error("Container died: {container_name} ({image})");
container_event->on_die => container_event->restart("{container_id}");
healthcheck->on_unhealthy => container_event->restart("my-web-app");
engine_event->on_startup => container_event->start("nginx:latest");
```
