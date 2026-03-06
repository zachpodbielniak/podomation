# Configuration Guide

Podomation uses a dual configuration system: **YAML** for declarative settings and **compiled C** for programmatic overrides. YAML is loaded first; the C config runs on top and can override any setting.

## Overview

```
config.yaml (declarative)     config.c (programmatic)
         \                        /
          +-- PodConfig singleton --+
                     |
                 PodEngine
```

Both are optional. If neither is found, built-in defaults are used. If only YAML is found, it applies alone. If a C config exists, it is compiled to a shared object, loaded via `dlopen()`, and its `pod_config_init()` entry point is called to modify the PodConfig singleton in-place.

## YAML Configuration

### Full Annotated Example

```yaml
# ------------------------------------------------------------------
# Engine settings
# ------------------------------------------------------------------
engine:
  # Log verbosity: debug, info, warning, error
  log_level: info

  # Seconds to wait for modules to shut down before force-killing
  graceful_shutdown_timeout: 5

  # Strict interpolation: abort the binding chain on missing {result->prop}
  # Default: false (missing refs silently resolve to empty string)
  interpolation_strict: false

  # Per-handler timeout in seconds. 0 = disabled (no timeout).
  # If a handler blocks longer than this, it is cancelled with an error.
  # Default: 0 (disabled)
  handler_timeout_seconds: 0

  # Hot reload settings
  hot_reload:
    # Reload configuration on SIGHUP signal
    sighup: true
    # Watch config file for changes and auto-reload
    watch_config: false

  # Structured logging (JSON format)
  structured_logging:
    enabled: false
    format: "json"        # "json" or "text"

  # Prometheus metrics export
  metrics:
    enabled: false
    bind_address: "127.0.0.1"
    port: 9090

  # Admin API (JSON-RPC 2.0 over Unix socket)
  admin:
    enabled: false
    socket_path: "/tmp/podomation-admin.sock"

  # Secrets management
  secrets:
    enabled: false
    provider: "env"       # "env" or "pass"

# ------------------------------------------------------------------
# Module search paths
# ------------------------------------------------------------------
# Directories scanned for *.so module files.
# Listed in order; all paths are scanned.
module_paths:
  - /usr/lib64/podomation/modules
  - /usr/lib/podomation/modules

# ------------------------------------------------------------------
# Pod declarations (DSL)
# ------------------------------------------------------------------
# The DSL text is embedded as a YAML block scalar.
# See docs/dsl-reference.md for the full language specification.
pods: |
  pod heartbeat = timer_event->new(5000);
  heartbeat->on_tick => print->string_line("alive");

  pod watcher = inotify_event->new("/var/log/syslog");
  watcher->on_modify => log->write_info("syslog changed");

# ------------------------------------------------------------------
# Per-module configuration
# ------------------------------------------------------------------
modules:
  # --- Timer ---
  timer:
    enabled: true       # Load the timer_event module

  # --- Cron ---
  cron:
    enabled: true       # Load the cron_event module

  # --- HTTP server ---
  http:
    enabled: true
    default_port: 8080          # TCP port to listen on
    bind_address: "0.0.0.0"     # Interface to bind
    auth_user: ""               # HTTP basic-auth username; empty = auth disabled
    auth_pass: ""               # HTTP basic-auth password
    enable_body_parsing: false  # Parse JSON request bodies into event_data

  # --- Inotify (filesystem watcher) ---
  inotify:
    enabled: true
    recursive: false    # Watch directories recursively

  # --- Process (subprocess execution) ---
  process:
    enabled: true
    default_shell: "/bin/sh"    # Shell used for command execution
    timeout_seconds: 30         # Default child process timeout

  # --- Email (SMTP sender) ---
  email:
    enabled: true
    smtp_server: ""             # SMTP server hostname (required when enabled)
    smtp_port: 587              # SMTP server port
    smtp_protocol: "starttls"   # One of: plain, starttls, ssl
    smtp_user: ""               # SMTP authentication username
    smtp_pass: ""               # SMTP authentication password

  # --- Network (HTTP client) ---
  network:
    enabled: true
    timeout_seconds: 30         # Default request timeout

  # --- MQTT ---
  mq_mqtt:
    enabled: false                          # Disabled by default
    broker_uri: "mqtt://localhost:1883"      # MQTT broker URI (required when enabled)
    client_id: "podomation"                 # MQTT client identifier
    keepalive_seconds: 60                   # Keep-alive interval

  # --- GPIO ---
  gpio:
    enabled: false                          # Disabled by default
    chip_path: "/dev/gpiochip0"             # GPIO chip device path (required when enabled)

  # --- Public IP monitor ---
  public_ip:
    enabled: true
    check_url: "https://api.ipify.org"      # URL to query external IP
    interval_seconds: 300                   # Polling interval (seconds)

  # --- Webhook (outbound HTTP POST) ---
  webhook:
    enabled: true
    timeout_seconds: 30                     # Outgoing request timeout

  # --- Print (stdout output) ---
  print:
    enabled: true
    colorize: true              # Enable ANSI colour output

  # --- Log (structured logging) ---
  log:
    enabled: true
    log_file: ""                # Path to log file; empty = stdout

  # --- System (hostname, uptime, shell exec) ---
  system:
    enabled: true
```

### Config Search Paths (YAML)

When no `--config` argument is provided, the engine searches these paths in order and uses the first file found:

1. `$XDG_CONFIG_HOME/podomation/config.yaml` (typically `~/.config/podomation/config.yaml`)
2. `/etc/podomation/config.yaml`
3. `/usr/share/podomation/config.yaml`

To skip auto-discovery and specify a file directly:

```bash
podomation run --config /path/to/config.yaml
```

### Generating a Default Config

```bash
podomation --generate-config > config.yaml
```

This prints the built-in default configuration to stdout. Edit it to taste.

## C Configuration

C configs give you programmatic control over settings with full type safety and access to the GLib API. The file is compiled on-the-fly by the [crispy](https://github.com/yourrepo/crispy) config compiler.

### How It Works

1. Engine finds `config.c` (auto-discovered or via `--c-config`)
2. Crispy computes a SHA-256 hash of the source file contents
3. If a cached `.so` with the same hash exists, it is reused (no recompilation)
4. Otherwise, `gcc -shared -fPIC` compiles it to a shared object
5. The `.so` is loaded via `g_module_open()` and its `pod_config_init()` symbol is resolved
6. `pod_config_init()` runs, modifying the PodConfig singleton
7. Engine continues startup with the modified configuration

### Config Search Paths (C)

Unless `--no-c-config` is passed, the engine searches:

1. `--c-config PATH` argument (if provided)
2. `$XDG_CONFIG_HOME/podomation/config.c`
3. `/etc/podomation/config.c`
4. `/usr/share/podomation/config.c`

### Full C Config Example

```c
/*
 * config.c - Programmatic configuration overrides
 *
 * Place at: ~/.config/podomation/config.c
 *
 * Entry point must be:
 *   G_MODULE_EXPORT gboolean pod_config_init(void);
 *
 * Return TRUE on success, FALSE to abort startup.
 */

#include <podomation.h>

G_MODULE_EXPORT gboolean
pod_config_init(void)
{
    PodConfig *config = pod_config_get_default();

    /* Engine-level settings */
    pod_config_set_log_level(config, "debug");
    pod_config_set_graceful_shutdown_timeout(config, 10);

    /* Strict interpolation: unknown {result->prop} aborts the binding chain */
    config->interpolation_strict => TRUE;

    /* Kill any handler that blocks longer than 30 seconds */
    config->handler_timeout_seconds => 30;

    /* HTTP module: enable basic auth and JSON body parsing */
    config->modules.http.default_port => 9090;
    POD_CONFIG_SET_STRING(config->modules.http.bind_address, "127.0.0.1");
    POD_CONFIG_SET_STRING(config->modules.http.auth_user, "admin");
    POD_CONFIG_SET_STRING(config->modules.http.auth_pass, "s3cr3t");
    config->modules.http.enable_body_parsing => TRUE;

    /* Email: configure SMTP */
    config->modules.email.smtp_port => 465;
    POD_CONFIG_SET_STRING(config->modules.email.smtp_server, "smtp.gmail.com");
    POD_CONFIG_SET_STRING(config->modules.email.smtp_protocol, "ssl");
    POD_CONFIG_SET_STRING(config->modules.email.smtp_user, "alerts@example.com");
    POD_CONFIG_SET_STRING(config->modules.email.smtp_pass, "app-password");

    /* MQTT: enable and point at local broker */
    config->modules.mq_mqtt.enabled => TRUE;
    POD_CONFIG_SET_STRING(config->modules.mq_mqtt.broker_uri, "mqtt://192.168.1.100:1883");

    /* Append additional DSL programmatically */
    pod_config_append_pods_dsl(config,
        "pod healthcheck = timer_event->new(30000);\n"
        "healthcheck->on_tick => network->http_get(\"http://localhost/health\");\n");

    return TRUE;
}
```

### API Available in config.c

**Setters:**

| Function | Description |
|----------|-------------|
| `pod_config_get_default()` | Get the process-wide PodConfig singleton |
| `pod_config_set_log_level(cfg, level)` | Set log level string |
| `pod_config_set_graceful_shutdown_timeout(cfg, secs)` | Set shutdown timeout |
| `pod_config_set_module_paths(cfg, paths)` | Set module search paths |
| `pod_config_set_pods_dsl(cfg, text)` | Replace DSL text |
| `pod_config_append_pods_dsl(cfg, text)` | Append DSL text |

**Direct struct access:**

The `PodConfig.modules` field is a `PodModuleConfigs` struct with per-module sub-structs. All fields are directly writable:

```c
config->modules.timer.enabled => FALSE;
config->modules.http.default_port => 9090;
config->modules.http.enable_body_parsing => TRUE;
config->modules.process.timeout_seconds => 60;
config->interpolation_strict => TRUE;
config->handler_timeout_seconds => 30;
```

**String field assignment:**

Use the `POD_CONFIG_SET_STRING` macro for `gchar *` fields. It frees the old value and duplicates the new one:

```c
POD_CONFIG_SET_STRING(config->modules.http.bind_address, "127.0.0.1");
POD_CONFIG_SET_STRING(config->modules.http.auth_user, "admin");
POD_CONFIG_SET_STRING(config->modules.http.auth_pass, "s3cr3t");
POD_CONFIG_SET_STRING(config->modules.email.smtp_server, "mail.example.com");
```

Never assign string fields directly with `=` -- the old value will leak.

### Compiling a C Config

**Automatic (default):** Just place the file at one of the search paths. The engine finds and compiles it automatically.

**Manual:** Point the engine to a specific file:

```bash
podomation run --c-config /path/to/config.c
```

**Skip C config entirely:**

```bash
podomation run --no-c-config
```

### Crispy Caching

The C config compiler (crispy) caches compiled `.so` files by SHA-256 content hash. If you edit `config.c`, the next run detects the changed hash and recompiles. If the file is unchanged, the cached `.so` is loaded directly with no GCC invocation. Cache files live in the XDG cache directory.

## How Configs Merge

The loading sequence is:

1. **Built-in defaults** -- hardcoded in libpodomation
2. **YAML config** -- loaded from file, overrides defaults
3. **C config** -- compiled and executed, overrides everything

Within a layer, values replace (not merge). For example, setting `module_paths` in YAML replaces the default paths entirely. Use the C config's `pod_config_append_pods_dsl()` if you want to add DSL text without replacing what YAML defined.

## Config Validation

The engine validates module configurations at startup, before any modules are loaded. If a required field is missing, startup is aborted with a clear error message. The following checks are enforced:

| Module | Condition | Error |
|--------|-----------|-------|
| `email` | `enabled: true` but `smtp_server` is empty | `CONFIG_INVALID: smtp_server is required` |
| `http` | `enabled: true` but `default_port` is 0 | `CONFIG_INVALID: default_port must be > 0` |
| `mq_mqtt` | `enabled: true` but `broker_uri` is empty | `CONFIG_INVALID: broker_uri is required` |
| `gpio` | `enabled: true` but `chip_path` is empty | `CONFIG_INVALID: chip_path is required` |

This catches misconfiguration at startup rather than at 3 AM when a cron job first tries to send email.

## Environment Variables

| Variable | Effect |
|----------|--------|
| `XDG_CONFIG_HOME` | Base directory for per-user config files. Defaults to `~/.config`. Config is searched at `$XDG_CONFIG_HOME/podomation/config.yaml` and `config.c`. |
| `POD_MODULE_PATH` | Not used directly by the engine. Use YAML `module_paths` or `--module-path` CLI flag instead. |

## Default Values

| Setting | Default |
|---------|---------|
| `engine.log_level` | `info` |
| `engine.graceful_shutdown_timeout` | `5` |
| `engine.interpolation_strict` | `false` |
| `engine.handler_timeout_seconds` | `0` (disabled) |
| `engine.hot_reload.sighup` | `true` |
| `engine.hot_reload.watch_config` | `false` |
| `engine.structured_logging.enabled` | `false` |
| `engine.structured_logging.format` | `json` |
| `engine.metrics.enabled` | `false` |
| `engine.metrics.bind_address` | `127.0.0.1` |
| `engine.metrics.port` | `9090` |
| `engine.admin.enabled` | `false` |
| `engine.admin.socket_path` | `/tmp/podomation-admin.sock` |
| `engine.secrets.enabled` | `false` |
| `engine.secrets.provider` | `env` |
| `modules.timer.enabled` | `true` |
| `modules.cron.enabled` | `true` |
| `modules.http.enabled` | `true` |
| `modules.http.default_port` | `8080` |
| `modules.http.bind_address` | `0.0.0.0` |
| `modules.http.auth_user` | (empty — auth disabled) |
| `modules.http.auth_pass` | (empty) |
| `modules.http.enable_body_parsing` | `false` |
| `modules.inotify.enabled` | `true` |
| `modules.inotify.recursive` | `false` |
| `modules.process.enabled` | `true` |
| `modules.process.default_shell` | `/bin/sh` |
| `modules.process.timeout_seconds` | `30` |
| `modules.email.enabled` | `true` |
| `modules.email.smtp_port` | `587` |
| `modules.email.smtp_protocol` | `starttls` |
| `modules.network.enabled` | `true` |
| `modules.network.timeout_seconds` | `30` |
| `modules.mq_mqtt.enabled` | `false` |
| `modules.mq_mqtt.broker_uri` | `mqtt://localhost:1883` |
| `modules.mq_mqtt.client_id` | `podomation` |
| `modules.mq_mqtt.keepalive_seconds` | `60` |
| `modules.gpio.enabled` | `false` |
| `modules.gpio.chip_path` | `/dev/gpiochip0` |
| `modules.public_ip.enabled` | `true` |
| `modules.public_ip.check_url` | `https://api.ipify.org` |
| `modules.public_ip.interval_seconds` | `300` |
| `modules.webhook.enabled` | `true` |
| `modules.webhook.timeout_seconds` | `30` |
| `modules.print.enabled` | `true` |
| `modules.print.colorize` | `true` |
| `modules.log.enabled` | `true` |
| `modules.log.log_file` | (empty = stdout) |
| `modules.system.enabled` | `true` |
