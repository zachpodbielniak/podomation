# Podomation -- Modular Event-Based Automation Framework

Podomation is a modular, event-driven automation engine written in C on top of GLib/GObject. It connects **event sources** (timers, cron, filesystem watchers, HTTP servers, GPIO pins, D-Bus, systemd journal, DNS monitors, certificate monitors, health checks) to **event handlers** (print, log, email, webhooks, HTTP client, subprocess execution, state storage, rate limiting, metrics) through a declarative DSL. Combined modules act as both source and handler (HTTP server, databases, AI/LLM, MQTT, containers, sockets, processes). Configuration lives in YAML with optional compiled C overrides for type-safe, programmatic control.

## Key Features

- **Declarative DSL** -- wire event sources to handlers in a simple `pod name = module->constructor(args);` syntax
- **36 built-in modules** -- timers, cron, HTTP, inotify, GPIO, D-Bus, journal, DNS, certs, health checks, email, network, databases (PostgreSQL, SQLite), AI/LLM (Claude Code, OpenCode, chat), MQTT, containers, sockets, metrics, and more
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
  pod heartbeat = timer_event->new(5000);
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
  pod ipmon = timer_event->new(60000);
  ipmon->on_tick => network->http_get("https://icanhazip.com")
      | print->string_line("Public IP: {pipe->message_body}");
```

Chain handler outputs through pipes. Each stage receives the previous stage's result via `{pipe->field}`. Use `{pipe[0]->field}` for indexed access or `{pipe[-1]->field}` for relative lookups.

### Conditional Example

```yaml
pods: |
  pod checker = timer_event->new(30000);
  res health := checker->on_tick => network->http_get("https://example.com/health");
  if health->status_code == "200" {
    checker->on_tick => log->write_debug("OK: {health->message_body}");
  } else {
    checker->on_tick => email->send("ops@example.com", "alerts@example.com", "DOWN", "Got {health->status_code}");
  }
```

## Building from Source

Podomation uses plain GNU Make. No autotools, no CMake, no meson.

```bash
# Release build (optimized, -O2)
make

# Debug build (symbols, -O0 -g3)
make DEBUG=1

# Run tests
make test

# Verbose test output
make test-verbose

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

## Dependencies

### System Libraries (via pkg-config)

| Library | pkg-config name | Purpose |
|---------|-----------------|---------|
| GLib 2.0 | `glib-2.0` | Core data structures, main loop, memory management |
| GObject 2.0 | `gobject-2.0` | Type system, signals, properties |
| GIO 2.0 | `gio-2.0`, `gio-unix-2.0` | File monitoring, async I/O, Unix signals |
| GModule 2.0 | `gmodule-2.0` | Dynamic module loading |
| libsoup 3.0 | `libsoup-3.0` | HTTP server and client |
| json-glib 1.0 | `json-glib-1.0` | JSON serialization |
| libetpan | `libetpan` | SMTP email sending |
| libyaml | `yaml-0.1` | YAML parsing (used by bundled yaml-glib) |

### Bundled Dependencies (under `deps/`)

| Library | Purpose |
|---------|---------|
| yaml-glib | GLib-friendly YAML parser/generator built on libyaml |
| crispy | C config file compilation with GCC + SHA-256 content caching |
| mcp-glib | Model Context Protocol client/server (GLib-based) |
| ai-glib | AI/LLM integration library (GLib-based) |

### Build Requirements

- GCC (or a C compiler supporting `-std=gnu89`)
- GNU Make
- pkg-config

On Fedora:

```bash
sudo dnf install gcc make pkg-config \
  glib2-devel libsoup3-devel json-glib-devel \
  libetpan-devel libyaml-devel
```

On Debian/Ubuntu:

```bash
sudo apt install gcc make pkg-config \
  libglib2.0-dev libsoup-3.0-dev libjson-glib-dev \
  libetpan-dev libyaml-dev
```

## CLI Usage

```
podomation [COMMAND] [OPTIONS]

Commands:
  run             Start the automation engine (default)
  validate        Validate config and DSL without starting
  list-modules    List available modules
  admin           Send commands to a running engine

Options:
  --config PATH         Path to YAML configuration file
  --c-config PATH       Path to C configuration file
  --no-c-config         Skip C config compilation
  -M, --module-path DIR Extra module search directory (repeatable)
  -l, --log-level LEVEL Override log level (debug, info, warning, error)
  --generate-config     Print default YAML config to stdout and exit
  --admin-socket PATH   Admin Unix socket path (default: /tmp/podomation-admin.sock)
  -v, --version         Show version information
  --license             Show license (AGPLv3)
```

### Configuration Search Order

1. `--config PATH` argument
2. `$XDG_CONFIG_HOME/podomation/config.yaml`
3. `/etc/podomation/config.yaml`
4. `/usr/share/podomation/config.yaml`

## Modules

### Event Sources (11)

timer, cron, inotify, D-Bus, journal, DNS monitor, certificate monitor, health check, public IP monitor, exec pipe, engine event

### Event Handlers (10)

print, log, email, network (HTTP client), webhook, system, transform, metrics, state store, rate limiter

### Combined (Source + Handler) (15)

HTTP server, GPIO, process, MQTT, container, socket, PostgreSQL, SQLite, FIFO event bus, POSIX message queue, aggregate, AI chat, AI Claude Code, AI OpenCode, chat

See [docs/modules/](docs/modules/) for per-module documentation.

## Documentation

See the [docs/](docs/) directory for detailed documentation:

- [Configuration Guide](docs/configuration.md) -- YAML and C configuration reference
- [DSL Reference](docs/dsl-reference.md) -- POD DSL language specification
- [Module Development](docs/module-development.md) -- how to write custom modules
- [Architecture Overview](docs/architecture.md) -- system design and component descriptions
- [Result Schemas](docs/result-schemas.md) -- handler result property reference

## License

Podomation is licensed under the [GNU Affero General Public License v3.0](LICENSE) (AGPL-3.0-or-later).

```
Copyright (C) 2019  Zach Podbielniak

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU Affero General Public License as published
by the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.
```
