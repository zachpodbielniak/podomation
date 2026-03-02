# Podomation -- Modular Event-Based Automation Framework

Podomation is a modular, event-driven automation engine written in C on top of GLib/GObject. It connects **event sources** (timers, cron schedules, filesystem watchers, HTTP servers, GPIO pins, MQTT brokers, public IP monitors) to **event handlers** (print, log, email, webhooks, HTTP client, subprocess execution, system commands) through a declarative DSL. Configuration lives in YAML with optional compiled C overrides for type-safe, programmatic control.

## Key Features

- **Declarative DSL** -- wire event sources to handlers in a simple `POD name = Module:Constructor(args);` syntax
- **14 built-in modules** -- timer, cron, HTTP server, inotify, process, email, network (HTTP client), MQTT, GPIO, public IP monitor, webhook, print, log, system
- **Dual configuration** -- YAML for declarative settings, compiled C for programmatic overrides with SHA-256 content-hash caching
- **GObject type system** -- clean interfaces (`PodEventSource`, `PodEventHandler`, `PodLifecycleHook`), GObject properties, signals
- **Loadable modules** -- modules are `.so` shared objects loaded at runtime; drop in custom modules without recompiling the engine
- **Graceful shutdown** -- SIGINT/SIGTERM handling with configurable timeout
- **Embeddable library** -- `libpodomation-1.0` can be linked into other applications; the CLI binary is a thin wrapper

## Quick Start

```bash
# Build from source
make

# Generate a default config file
./build/release/podomation --generate-config > config.yaml

# Edit config.yaml -- add a pod in the `pods:` section:
#   pods: |
#     POD heartbeat = TimerEvent:New(5000);
#     heartbeat->OnTick => Print:StringLine("alive");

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
  POD heartbeat = TimerEvent:New(5000);
  heartbeat->OnTick => Print:StringLine("alive");

modules:
  timer:
    enabled: true
  print:
    enabled: true
```

This creates a timer that fires every 5 seconds and prints "alive" to stdout.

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

Options:
  --config PATH       Path to YAML configuration file
  --c-config PATH     Path to C configuration file
  --no-c-config       Skip C config compilation
  -M, --module-path DIR   Extra module search directory (repeatable)
  -l, --log-level LEVEL   Override log level (debug, info, warning, error)
  --generate-config   Print default YAML config to stdout and exit
  -v, --version       Show version information
  --license           Show license (AGPLv3)
```

## Documentation

See the [docs/](docs/) directory for detailed documentation:

- [Configuration Guide](docs/configuration.md) -- YAML and C configuration reference
- [DSL Reference](docs/dsl-reference.md) -- POD DSL language specification
- [Module Development](docs/module-development.md) -- how to write custom modules
- [Architecture Overview](docs/architecture.md) -- system design and component descriptions

## License

Podomation is licensed under the [GNU Affero General Public License v3.0](LICENSE) (AGPL-3.0-or-later).

```
Copyright (C) 2019  Zach Podbielniak

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU Affero General Public License as published
by the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.
```
