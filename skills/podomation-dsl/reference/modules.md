# Podomation modules — discovery and inventory

## Always discover, never recall

Module names, events, and handler functions change between versions, and some prose
documentation is out of date. Two commands are authoritative:

```bash
podomation list-modules              # NAME / ROLE / DESCRIPTION
podomation help-module <name>        # config, constructor, events, handlers, examples
```

`help-module` output sections:

- **CONFIG** — YAML block and the `->config(...)` DSL form, with real property names
- **CONSTRUCTOR** — `new(...)` signature, argument names, types, defaults
- **EVENTS (source)** — event names and the data fields each carries
- **HANDLERS** — callable functions and their arguments
- **EXAMPLES** — sample DSL
- **NOTES** — caveats

**Verified caveat:** some EXAMPLES blocks are stale. `podomation help-module timer`
shows `pod heartbeat = timer_event->new(10000);`, but `timer_event` does not exist and
fails validation. Trust the `NAME` column of `list-modules` and the validator; treat
EXAMPLES as a hint about shape, not a source of names.

## Roles

| Role | Usable in `pod NAME = X->new()` | Usable after `=>` |
|---|---|---|
| `event-source` | yes | no |
| `event-handler` | no | yes |
| `dual` | yes | yes |

Getting this wrong is caught at validate time:

```
Error: Pod 't' references unknown source module 'log'
Error: Binding in pod 't' references unknown handler module 'timer'
```

## Inventory as of podomation 1.0.0

111 modules: 17 `event-source`, 21 `event-handler`, 73 `dual`. Re-run `list-modules` rather
than trusting this list.

### event-source (17)

`astronomical` `auth` `cert_monitor` `cron` `dbus` `dns_monitor` `exec_pipe`
`forgejo_poll` `gitea_poll` `github_poll` `gitlab_poll` `healthcheck` `inotify`
`journal` `notifications` `public_ip` `timer`

### event-handler (21)

`acme` `ai_classify` `ai_digest` `ai_vision` `fileio` `firewall` `json` `log` `metrics`
`network` `otel` `print` `rate_limiter` `regex` `shell` `state_store` `system` `text`
`transform` `varfile` `webhook`

### dual — source and handler (73)

`aggregate` `ai_chat` `ai_claude_code` `ai_opencode` `alertmanager` `audio` `bacon`
`bash` `bluetooth` `caldav` `camera` `clipboard` `cmacs` `container` `context` `crispy`
`db_postgres` `db_sqlite` `discord` `disk` `display` `dlq` `email` `engine` `ethernet`
`event_store` `forgejo` `fs_btrfs` `fs_mount` `fs_zfs` `geo` `git` `gitea` `github`
`gitlab` `gotify` `gpio` `homeassistant` `http` `idle` `kubernetes` `market` `mastodon`
`matrix` `mpris` `mq_fifo` `mq_mqtt` `mq_mqueue` `nats` `ntfy` `octoprint` `power`
`process` `qbittorrent` `receipt` `redis` `registry` `rss` `sentry` `serial` `slack`
`socket` `ssh` `sysmon` `systemd` `telegram` `udev` `unifi` `vault` `vm_proxmox` `vm_virtmanager`
`weather` `wifi`

## The handful you will use constantly

| Module | Role | Typical use |
|---|---|---|
| `timer` | source | `timer->new(interval_ms)`, emits `on_tick` |
| `cron` | source | schedule-driven events |
| `engine` | dual | lifecycle events such as `on_startup` |
| `inotify` | source | filesystem watching |
| `http` | dual | serve endpoints and make requests |
| `print` | handler | stdout — `print->string_line(...)` |
| `log` | handler | `write_info` / `write_warning` / `write_error` / `write_debug` |
| `network` | handler | `http_get` / `http_post` |
| `shell` | handler | run commands and capture output |
| `state_store` | handler | persist values across events |

Confirm the exact function names with `help-module` before using them — the validator
does not check them.

## Where modules load from

Modules are `.so` plugins. The engine searches `module_paths` from the config, plus any
`-M DIR` on the command line:

```bash
podomation validate file.pod                            # installed modules
./build/release/podomation validate file.pod -M ./build/release/modules   # build tree
```

An installed `podomation` needs no `-M`. If `list-modules` prints only a couple of
entries, the module path is wrong.

## Startup state convention

Stateful source modules emit their current state once at startup with `initial="true"`
in the event data, so bindings do not need separate priming logic. Guard on it when you
want to ignore the synthetic first event:

```pod
pod net = wifi->new();
net->on_connected where net->initial != "true" => log->write_info("wifi changed");
```
