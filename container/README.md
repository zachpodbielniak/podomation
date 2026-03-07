# Container Deployment

Image: `quay.io/zachpodbielniak/podomation`

## Quick Start

```sh
# Run with a config file
podman run -v ./config.yaml:/etc/podomation/config.yaml:ro \
    quay.io/zachpodbielniak/podomation

# Run with persistent state
podman run \
    -v ./config.yaml:/etc/podomation/config.yaml:ro \
    -v podomation-state:/var/lib/podomation \
    quay.io/zachpodbielniak/podomation
```

## Volume Mounts

| Container Path | Purpose | Mode |
|---------------|---------|------|
| `/etc/podomation/config.yaml` | Main configuration file | `ro` |
| `/etc/podomation/pods.d/` | Drop-in pod definition files (`.yaml`) | `ro` |
| `/var/lib/podomation/` | Persistent state (state.json, SQLite DBs, event store) | `rw` |
| `/var/log/podomation/` | Log files | `rw` |

### Config File

Mount your config.yaml over the default:

```sh
podman run -v /path/to/config.yaml:/etc/podomation/config.yaml:ro \
    quay.io/zachpodbielniak/podomation
```

### Persistent State

State persistence (circuit breaker state, pod state, SQLite databases) writes
to `/var/lib/podomation/`. Mount a volume to preserve state across restarts:

```sh
podman run \
    -v podomation-state:/var/lib/podomation \
    quay.io/zachpodbielniak/podomation
```

### Log Directory

If your config writes log files, mount the log directory:

```sh
podman run \
    -v ./logs:/var/log/podomation \
    quay.io/zachpodbielniak/podomation
```

### Full Production Example

```sh
podman run -d --name podomation \
    --restart=unless-stopped \
    -v ./config.yaml:/etc/podomation/config.yaml:ro \
    -v ./pods.d/:/etc/podomation/pods.d/:ro \
    -v podomation-state:/var/lib/podomation \
    -v ./logs:/var/log/podomation \
    -p 8080:8080 \
    quay.io/zachpodbielniak/podomation
```

## Building

### Local Build

```sh
# Default: linux/amd64, tagged :latest and :YYYYMMDD
make container

# Custom tag
make container TAG=v1.0.0

# Different platform
make container PLATFORM=linux/arm64

# Push to registry
make container-push
```

### Multi-arch Manifest

Build and push a multi-arch manifest (amd64 + arm64):

```sh
make container-manifest
```

### Build Variables

| Variable | Default | Description |
|----------|---------|-------------|
| `IMAGE` | `quay.io/zachpodbielniak/podomation` | Container image name |
| `TAG` | `YYYYMMDD` (today's date) | Image tag |
| `PLATFORM` | `linux/amd64` | Target platform |
| `BUILDER` | `buildah` | Container build tool |

## Image Details

- **Base:** `fedora-minimal:43` (microdnf, minimal footprint)
- **Multi-stage:** Build deps are not included in the final image
- **Runtime deps:** glib2, libsoup3, json-glib, libetpan, libyaml
- **Entrypoint:** `podomation --config /etc/podomation/config.yaml`
- **Exposed port:** 8080 (default HTTP port, configurable)

## Environment Variables

The container respects standard GLib environment variables:

| Variable | Description |
|----------|-------------|
| `G_MESSAGES_DEBUG` | Set to `all` for verbose debug logging |
| `G_DEBUG` | GLib debug flags (e.g. `fatal-warnings`) |

```sh
podman run -e G_MESSAGES_DEBUG=all \
    -v ./config.yaml:/etc/podomation/config.yaml:ro \
    quay.io/zachpodbielniak/podomation
```

## Compose Example

```yaml
# podman-compose.yaml / docker-compose.yaml
services:
  podomation:
    image: quay.io/zachpodbielniak/podomation:latest
    restart: unless-stopped
    ports:
      - "8080:8080"
    volumes:
      - ./config.yaml:/etc/podomation/config.yaml:ro
      - ./pods.d/:/etc/podomation/pods.d/:ro
      - podomation-state:/var/lib/podomation
      - ./logs:/var/log/podomation
    environment:
      - G_MESSAGES_DEBUG=Podomation

volumes:
  podomation-state:
```
