![Podomation](data/logo.png)

# Podomation -- Modular Event-Based Automation Framework

Podomation is a modular, event-driven automation engine written in C on top of GLib/GObject. It connects **event sources** (timers, cron, filesystem watchers, HTTP servers, GPIO pins, D-Bus, systemd journal, DNS monitors, certificate monitors, health checks) to **event handlers** (print, log, email, webhooks, HTTP client, subprocess execution, state storage, rate limiting, metrics) through a declarative DSL. Combined modules act as both source and handler (HTTP server, databases, AI/LLM, MQTT, containers, sockets, processes). Configuration lives in YAML with optional compiled C overrides for type-safe, programmatic control.

## Key Features

- **Declarative DSL** -- wire event sources to handlers in a simple `pod name = module->constructor(args);` syntax
- **117 built-in modules** -- timers, cron, HTTP, inotify, GPIO, power (battery/AC/UPS + GNOME power profiles), WiFi and Ethernet (NetworkManager: connection, scan/cable, signal/IP, connectivity), idle/lock/suspend, Bluetooth (BlueZ), MPRIS media, display/monitors, desktop notifications, audio, clipboard, camera/mic privacy, geolocation, weather, market prices, systemd units, system metrics, container registries, disk usage/hotplug, SSH/sudo auth, nftables firewall, ACME certs, OctoPrint, Telegram, context, D-Bus, journal, DNS, certs, health checks, email, network, databases (PostgreSQL, SQLite), AI/LLM (Claude Code, OpenCode, Grok Build, Codex CLI, Cursor, Antigravity, chat), MQTT, containers, distrobox, sockets, metrics, dead letter queue, event store, and more
- **Pipe operator** -- chain handler outputs: `fetch->get("url") | transform->json("{pipe->body}") | log->write("{pipe->result}")`
- **Conditionals** -- branch on captured results: `if result->status == "200" { ... } else { ... }`
- **Retry and parallel blocks** -- resilient execution with configurable backoff and fan-out
- **Circuit breakers** -- automatic failure detection with threshold and reset
- **Where clauses** -- filter events: `pod->event where result->prop == "value" => ...`
- **Result capture** -- capture handler output for use in later bindings: `res r := pod->event => handler(...);`
- **Interpolation** -- reference results, variables, and pipe stages: `{result->prop}`, `{varname}`, `{pipe->field}`, `{pipe[N]->field}`
- **Dual configuration** -- YAML for declarative settings, compiled C for programmatic overrides with SHA-256 content-hash caching
- **GObject type system** -- clean interfaces (`PodEventSource`, `PodEventHandler`, `PodLifecycleHook`), GObject properties, signals
- **Loadable modules** -- modules are `.so` shared objects loaded at runtime; drop in custom modules without recompiling the engine
- **Admin interface** -- Unix socket for runtime status, stats, and control
- **Graceful shutdown** -- SIGINT/SIGTERM handling with configurable timeout
- **Embeddable library** -- `libpodomation-1.0` can be linked into other applications; the CLI binary is a thin wrapper

## Quick Start

```bash
# Build from source
make

# Generate a default config file
./build/release/podomation --generate-config > config.yaml

# Run
./build/release/podomation run --config config.yaml
```

### Minimal YAML Config

```yaml
engine:
  log_level: info
  graceful_shutdown_timeout: 5

module_paths:
  - ./build/release/modules

pods: |
  pod heartbeat = timer->new(5000);
  heartbeat->on_tick => print->string_line("alive");

modules:
  timer:
    enabled: true
  print:
    enabled: true
```

This creates a timer that fires every 5 seconds and prints "alive" to stdout.

### Pipe Operator Example

```yaml
pods: |
  pod ipmon = timer->new(60000);
  ipmon->on_tick => network->http_get("https://icanhazip.com")
      | print->string_line("Public IP: {pipe->message_body}");
```

Chain handler outputs through pipes. Each stage receives the previous stage's result via `{pipe->field}`. Use `{pipe[0]->field}` for indexed access or `{pipe[-1]->field}` for relative lookups.

### Conditional Example

```yaml
pods: |
  pod checker = timer->new(30000);
  res health := checker->on_tick => network->http_get("https://example.com/health");
  if health->status_code == "200" {
    checker->on_tick => log->write_debug("OK: {health->message_body}");
  } else {
    checker->on_tick => email->send("ops@example.com", "alerts@example.com", "DOWN", "Got {health->status_code}");
  }
```

### Matrix Chat Bot Example

```yaml
pods: |
  # Monitor a Matrix room for messages, mentions, reactions, and edits
  pod room = chat->new("!ops-room:matrix.example.com");

  # Log all incoming messages
  room->on_message => log->write_info("[{room_id}] {sender}: {body}");

  # Acknowledge mentions with a reaction and respond with formatted HTML
  room->on_mention => chat->send_reaction("{event_id}", "👀");
  room->on_mention => chat->send_formatted(
    "{room_id}",
    "I heard you, <b>{sender}</b>! How can I help?",
    "@fai:matrix.example.com"
  );

  # Log reactions and edits for audit trail
  room->on_reaction => log->write_info("Reaction from {sender}: {reaction_key} on {relates_to}");
  room->on_edit => log->write_info("Edit from {sender}: {body}");
  room->on_redaction => log->write_info("Redaction by {sender}: {redacts}");

  # Upload an image when a command is received
  res cmd := room->on_message => transform->filter("body", "starts_with", "!screenshot");
  if cmd->passed == "true" {
    room->on_message => chat->send_image("{room_id}", "/tmp/screenshot.png");
  }

  # Read recent history on startup and list members
  pod startup = timer->new_oneshot(1000);
  startup->on_tick => chat->read_history("{room_id}", "10");
  startup->on_tick => chat->get_members("{room_id}");

  # Forward alerts from health checks to the chat room
  pod api = healthcheck->new("https://api.example.com/health", 60);
  api->on_unhealthy => chat->send_message("Alert: API is DOWN ({consecutive_failures} failures)");
  api->on_recovered => chat->send_message("Resolved: API has recovered");

modules:
  chat:
    enabled: true
    homeserver: "https://matrix.example.com"
    access_token: "syt_bot_token_here"
    user_id: "@bot:matrix.example.com"
```

### Dead Letter Queue Example

Failed events can be captured and replayed later using the `dlq` module:

```yaml
pods: |
  pod monitor = timer->new(60000);

  # Normal handler with retry and DLQ fallback
  retry 3 backoff exponential {
    monitor->on_tick => network->http_get("https://api.example.com/data");
  } on_failure {
    # Store the failed event in the dead letter queue
    monitor->on_tick => dlq->store("{event_name}", "http_get", "{error}", "{params}");
  }

  # Replay all dead-lettered events on demand via admin command
  pod admin_trigger = http->new(9090);
  admin_trigger->on_request where result->path == "/dlq/replay" =>
    dlq->replay();

  # List DLQ contents
  admin_trigger->on_request where result->path == "/dlq/list" =>
    dlq->list();

  # Clear the DLQ
  admin_trigger->on_request where result->path == "/dlq/clear" =>
    dlq->clear();

modules:
  dlq:
    enabled: true
    store_path: "/var/lib/podomation/dlq.jsonl"
```

### Event Recording and Replay

The engine can automatically record all events to a JSONL file for debugging and replay:

```yaml
engine:
  log_level: info

modules:
  event_store:
    enabled: true
    recording: true
    store_path: "/var/lib/podomation/events.jsonl"
```

Replay recorded events from the CLI with optional time range filtering:

```bash
# Replay all recorded events
podomation replay --store /var/lib/podomation/events.jsonl

# Replay events from a specific time range
podomation replay --from 2026-01-01T00:00:00Z --to 2026-01-02T00:00:00Z

# Pipe to jq for analysis
podomation replay --from 2026-03-06 | jq '.event_name' | sort | uniq -c | sort -rn
```

The event store module can also be used in DSL for programmatic control:

```yaml
pods: |
  pod recorder = event_store->new();

  # Start/stop recording via HTTP API
  pod api = http->new(9090);
  api->on_request where result->path == "/recording/start" =>
    event_store->start_recording();
  api->on_request where result->path == "/recording/stop" =>
    event_store->stop_recording();

  # Replay events and handle them via on_replay source event
  api->on_request where result->path == "/replay" =>
    event_store->replay();
  recorder->on_replay => log->write_info("Replayed: {original_event_name} from {original_source}");
```

## Building from Source

Podomation uses plain GNU Make. No autotools, no CMake, no meson.

```bash
# Release build (optimized, -O2)
make

# Debug build (symbols, -O0 -g3)
make DEBUG=1

# Run tests -- hermetic: no network, and nothing that can wait on a person
make test

# Verbose test output
make test-verbose

# Also run the cases needing real infrastructure (currently a live sshd)
make test-integration

# Install to /usr/local (or set PREFIX)
sudo make install

# Install to custom prefix
sudo make install PREFIX=/opt/podomation

# See all targets
make help
```

### Build Options

| Variable | Default | Description |
|----------|---------|-------------|
| `DEBUG` | `0` | Set to `1` for debug build |
| `ASAN` | `0` | Set to `1` to enable AddressSanitizer |
| `UBSAN` | `0` | Set to `1` to enable UBSanitizer |
| `PREFIX` | `/usr/local` | Installation prefix |

Output lands in `build/release/` (or `build/debug/` with `DEBUG=1`).

The bundled dependencies always build to their own `build/release/` and are never sanitized: `ASAN` and `UBSAN` instrument podomation itself, and LeakSanitizer still sees every allocation in the process.

## AI Agent Skill

`skills/podomation-dsl/` is an [agent skill](skills/podomation-dsl/SKILL.md) that teaches
AI coding assistants to write correct Podomation DSL. It is grounded in the actual lexer
and parser rather than prose docs, and every DSL snippet in it is checked against
`podomation validate`.

```bash
# Install for every AI coding tool detected on this machine (user level)
make install-skill

# Preview, inspect, remove
./skills/install-skill.sh --dry-run
make list-skill
make uninstall-skill

# Re-check every snippet in the skill against the real parser
make verify-skill
```

Detected harnesses and their user-level skill directories:

| Tool | Directory |
|------|-----------|
| Claude Code / Claude Desktop | `${CLAUDE_CONFIG_DIR:-~/.claude}/skills/` |
| OpenCode | `${XDG_CONFIG_HOME:-~/.config}/opencode/skills/` |
| Generic (`AGENTS.md` ecosystem) | `~/.agents/skills/` |

A tool counts as present when its config directory exists or its binary is on `PATH`;
nothing is created for tools you do not use. Installs are symlinks into this repository,
so `git pull` updates every harness at once.

## Dependencies

### Build Requirements

- GCC (C compiler supporting `-std=gnu89`)
- GNU Make
- pkg-config

### Core Libraries (required for all builds)

| Library | pkg-config name | Purpose |
|---------|-----------------|---------|
| GLib 2.0 | `glib-2.0` | Core data structures, main loop, memory management |
| GObject 2.0 | `gobject-2.0` | Type system, signals, properties |
| GIO 2.0 | `gio-2.0`, `gio-unix-2.0` | File monitoring, async I/O, Unix signals |
| GModule 2.0 | `gmodule-2.0` | Dynamic module loading |
| libsoup 3.0 | `libsoup-3.0` | HTTP server and client |
| json-glib 1.0 | `json-glib-1.0` | JSON serialization |
| libetpan | `libetpan` | SMTP email sending (`email` module) |
| libyaml | `yaml-0.1` | YAML parsing (bundled yaml-glib dep) |
| libgudev | `gudev-1.0` | udev device monitoring (`disk` module; linked into the core library) |
| readline | — | Interactive REPL (`podomation-repl` binary) |

### Optional Module Dependencies

Only needed when building the corresponding module. The build skips or warns
on modules whose dependencies are unavailable.

| Library | pkg-config name | Required by |
|---------|-----------------|-------------|
| libpq (PostgreSQL) | `libpq` | `db_postgres` |
| SQLite 3 | `sqlite3` | `db_sqlite` |
| libssh2 | `libssh2` | `ssh` |
| GnuTLS | `gnutls` | `discord` |
| libudev | `libudev` | `udev` |
| libvirt | `libvirt` | `vm_virtmanager` |

### Bundled Dependencies (under `deps/`)

These are built automatically — no separate install needed.

| Library | Purpose |
|---------|---------|
| yaml-glib | GLib-friendly YAML parser/generator built on libyaml |
| crispy | C config file compilation with GCC + SHA-256 content caching |
| mcp-glib | Model Context Protocol client/server (GLib-based) |
| ai-glib | AI/LLM integration library (GLib-based) |

### Installing Dependencies

#### Fedora / RHEL / CentOS Stream

Core build:

```bash
sudo dnf install gcc make pkg-config \
  glib2-devel libsoup3-devel json-glib-devel \
  libetpan-devel libyaml-devel libgudev-devel readline-devel
```

Optional (all modules):

```bash
sudo dnf install \
  libpq-devel sqlite-devel libssh2-devel \
  gnutls-devel systemd-devel libvirt-devel
```

#### Debian / Ubuntu

Core build:

```bash
sudo apt install gcc make pkg-config \
  libglib2.0-dev libsoup-3.0-dev libjson-glib-dev \
  libetpan-dev libyaml-dev libgudev-1.0-dev libreadline-dev
```

Optional (all modules):

```bash
sudo apt install \
  libpq-dev libsqlite3-dev libssh2-1-dev \
  libgnutls28-dev libudev-dev libvirt-dev
```

#### Arch Linux

Core build:

```bash
sudo pacman -S gcc make pkgconf \
  glib2 libsoup3 json-glib libyaml libgudev readline
```

`libetpan` is available in the AUR:

```bash
yay -S libetpan
```

Optional (all modules):

```bash
sudo pacman -S postgresql-libs sqlite libssh2 gnutls systemd libvirt
```

## CLI Usage

```
podomation [COMMAND] [OPTIONS]

Commands:
  run             Start the automation engine (default)
  validate        Validate config and DSL without starting
  list-modules    List available modules
  admin           Send commands to a running engine
  replay          Replay recorded events from the event store

Options:
  --config PATH         Path to YAML configuration file
  --c-config PATH       Path to C configuration file
  --no-c-config         Skip C config compilation
  -M, --module-path DIR Extra module search directory (repeatable)
  -l, --log-level LEVEL Override log level (debug, info, warning, error)
  --generate-config     Print default YAML config to stdout and exit
  --admin-socket PATH   Admin Unix socket path (default: $XDG_RUNTIME_DIR/podomation/admin.sock)
  --from TIMESTAMP      Replay events starting from ISO 8601 timestamp
  --to TIMESTAMP        Replay events up to ISO 8601 timestamp
  --store PATH          Path to JSONL event store file (overrides config)
  -v, --version         Show version information
  --license             Show license (AGPLv3)
```

### Configuration Search Order

1. `--config PATH` argument
2. `$XDG_CONFIG_HOME/podomation/config.yaml`
3. `/etc/podomation/config.yaml`
4. `/usr/share/podomation/config.yaml`

## Modules

### Event Sources (13)

timer, cron, inotify, D-Bus, journal, DNS monitor, certificate monitor, health check, public IP monitor, exec pipe, engine event, desktop notifications, SSH/sudo auth

### Event Handlers (16)

print, log, email, network (HTTP client), webhook, system, transform, metrics, state store, rate limiter, nftables firewall, ACME certificates, AI classify, AI digest, AI vision, self (built in — engine introspection and scoped key/value stores)

### Combined (Source + Handler) (40)

HTTP server, GPIO, power, WiFi, Ethernet, idle/lock/suspend, Bluetooth, MPRIS, display, audio, clipboard, camera, geo, weather, market, systemd, sysmon, registry (tag additions/updates/removals and polling health), disk, OctoPrint, Telegram, context, cmacs (Emacs/cmacs editor bridge), receipt (ESC/POS thermal printers), process, MQTT, container, socket, PostgreSQL, SQLite, FIFO event bus, POSIX message queue, aggregate, AI chat, AI Claude Code, AI OpenCode, AI Grok Build (xAI `grok` CLI agent), chat, dead letter queue, event store

See [docs/modules/](docs/modules/) for per-module documentation.

### Optional module dependencies

Every module **degrades gracefully** when its backend is missing (it logs, emits
nothing, and handlers warn and return false). Most desktop modules only need a
running service reached over D-Bus — no extra package. The notable runtime
requirements:

| Module(s) | Needs (Fedora package / service) |
|-----------|----------------------------------|
| `bluetooth` | BlueZ (`bluez`, `bluetooth.service`) |
| `mpris`, `notifications` | a session bus + MPRIS players / a notification daemon |
| `idle`, `display` | GNOME (Mutter IdleMonitor / DisplayConfig, ScreenSaver, gnome-settings-daemon) + `systemd-logind` + UPower |
| `audio` | PipeWire/PulseAudio CLIs — `wpctl`, `pactl`, `paplay` (`wireplumber`, `pulseaudio-utils`) |
| `clipboard` | `wl-clipboard` (`wl-paste`, `wl-copy`) on Wayland |
| `power`, `wifi`, `ethernet` | UPower / power-profiles-daemon; NetworkManager |
| `geo` | GeoClue2 (`geoclue2`) for precise location; otherwise IP geolocation (HTTPS) |
| `weather`, `market`, `registry`, `octoprint`, `telegram`, `astronomical` (ISS/aurora) | outbound HTTPS — no key for Met.no/CoinGecko/NOAA; an API key/token for OctoPrint and Telegram |
| `systemd` | systemd on the system bus |
| `disk`, `camera` | `libgudev` (linked) + udev; `/proc` access; `pactl` (mic) |
| `auth` | journal read access (`systemd-journal` group or root) |
| `firewall` | `nftables` + root |
| `acme` | `acme.sh` or `certbot` + `openssl` |
| `ai_claude_code` (tmux mode), `ai_classify`, `ai_digest`, `ai_vision` | the bundled **ai-glib** (built statically) + an API key (`ANTHROPIC_API_KEY` / `OPENAI_API_KEY`); tmux mode also needs `tmux` + the `claude` CLI |
| `ai_grok_build` | the `grok` CLI, installed and authenticated (`grok login` or `XAI_API_KEY`); `GROK_PATH` overrides its location |
| `ai_codex_cli` | Codex CLI installed and authenticated; see [module reference](docs/modules/ai_codex_cli.org) |
| `ai_cursor` | Cursor CLI installed and authenticated; see [module reference](docs/modules/ai_cursor.org) |
| `ai_antigravity` | Antigravity CLI installed and authenticated; see [module reference](docs/modules/ai_antigravity.org) |

### Potential future modules

These were scoped out of the current build because they require heavy
dependencies or are Wayland-limited; they are good candidates for follow-up:

- **`kafka` / `amqp` / `nats`** — message brokers (need `librdkafka` / `rabbitmq-c` / vendored `nats.c`).
- **`ai_voice`** — local voice loop: text-to-speech works via `piper`, but speech-to-text needs `whisper.cpp` (no Fedora package), so the STT side is deferred.
- **`hotkey`** — global shortcuts via the `org.freedesktop.portal.GlobalShortcuts` portal (Wayland; prompts the user to confirm bindings).
- **`activewindow`** — focused-app/usage tracking; on Wayland/GNOME this needs a GNOME Shell extension (the compositor does not expose the active window for privacy reasons).
- **`disk` SMART health** — an `on_smart_warning` event via `smartctl` (`smartmontools` + root).

## Documentation

See the [docs/](docs/) directory for detailed documentation:

- [Configuration Guide](docs/configuration.org) -- YAML and C configuration reference
- [DSL Reference](docs/dsl-reference.org) -- POD DSL language specification
- [Module Development](docs/module-development.org) -- how to write custom modules
- [Architecture Overview](docs/architecture.org) -- system design and component descriptions
- [Result Schemas](docs/result-schemas.org) -- handler result property reference

## License

Podomation is licensed under the [GNU Affero General Public License v3.0](LICENSE) (AGPL-3.0-or-later).

```
Copyright (C) 2019  Zach Podbielniak

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU Affero General Public License as published
by the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.
```
