# Module Reference

Podomation modules are loadable `.so` plugins that connect the outside world to the automation engine.
Each module implements one or more roles:

- **Source** — emits events (e.g. a timer firing, an HTTP request arriving)
- **Handler** — executes actions in response to events (e.g. send an email, call a webhook)
- **Combined** — acts as both source and handler

---

## Event Sources

| Module | DSL name | Emits |
|--------|----------|-------|
| [Cron](modules/cron.md) | `cron` | `on_schedule` |
| [Timer](modules/timer.md) | `timer` | `on_tick` |
| [Inotify](modules/inotify.md) | `inotify` | `on_modify`, `on_create`, `on_delete`, `on_move` |
| [Public IP](modules/public-ip.md) | `public_ip` | `on_same`, `on_different` |
| [Engine](modules/engine.md) | `engine` | `on_startup`, `on_shutdown`, `on_sigusr1`, `on_sigusr2`, `on_sighup` |
| [D-Bus](modules/dbus.md) | `dbus` | `on_signal` |
| [Journal](modules/journal.md) | `journal` | `on_entry` |
| [Exec Pipe](modules/exec-pipe.md) | `exec_pipe` | `on_line`, `on_exit` |
| [Cert Monitor](modules/cert-monitor.md) | `cert_monitor` | `on_expiring`, `on_valid`, `on_error` |
| [DNS Monitor](modules/dns-monitor.md) | `dns_monitor` | `on_changed`, `on_same` |
| [Healthcheck](modules/healthcheck.md) | `healthcheck` | `on_healthy`, `on_degraded`, `on_unhealthy`, `on_recovered` |

## Event Handlers

| Module | DSL name | Actions |
|--------|----------|---------|
| [Email](modules/email.md) | `email` | `send` |
| [Log](modules/log.md) | `log` | `write_info`, `write_warning`, `write_error`, `write_debug` |
| [Network](modules/network.md) | `network` | `http_get`, `http_post` |
| [Print](modules/print.md) | `print` | `string_line`, `string` |
| [System](modules/system.md) | `system` | `hostname`, `uptime`, `execute` |
| [Webhook](modules/webhook.md) | `webhook` | `post` |
| [State Store](modules/state-store.md) | `state_store` | `set`, `get`, `delete`, `increment`, `has` |
| [Rate Limiter](modules/rate-limiter.md) | `rate_limiter` | `check`, `reset` |
| [Transform](modules/transform.md) | `transform` | `json_extract`, `regex_extract`, `to_upper`, `to_lower`, `template`, `filter` |
| [Metrics](modules/metrics.md) | `metrics` | `counter`, `gauge`, `histogram`, `push` |

## Combined (Source + Handler)

| Module | DSL name | Source events | Handler actions |
|--------|----------|---------------|-----------------|
| [GPIO](modules/gpio.md) | `gpio` | `on_high`, `on_low`, `on_change` | `set_high`, `set_low`, `toggle` |
| [HTTP Server](modules/http.md) | `http` | `on_get`, `on_post`, `on_put`, … | `serve_text`, `serve_file`, `serve_directory` |
| [Process](modules/process.md) | `process` | `on_success`, `on_error` | `execute`, `execute_and_capture` |
| [MQTT](modules/mq_mqtt.md) | `mq_mqtt` | `on_message` | `publish` |
| [FIFO](modules/mq_fifo.md) | `mq_fifo` | `on_message` | `publish` |
| [POSIX Mqueue](modules/mq_mqueue.md) | `mq_mqueue` | `on_message` | `publish` |
| [Socket](modules/socket.md) | `socket` | `on_connect`, `on_message`, `on_disconnect` | `send` |
| [Aggregate](modules/aggregate.md) | `aggregate` | `on_flush` | `buffer`, `flush`, `debounce` |
| [Container](modules/container.md) | `container` | `on_start`, `on_stop`, `on_die`, `on_health` | `start`, `stop`, `restart` |
| [Chat](modules/chat.md) | `chat` | `on_message`, `on_mention`, `on_image`, `on_reaction`, `on_redaction`, `on_edit` | `send_message`, `send_formatted`, `send_image`, `send_reaction`, `redact`, `read_history`, `get_members` |
| [DLQ](modules/dlq.md) | `dlq` | `on_failed_event` | `store`, `replay`, `list`, `clear` |
| [Event Store](modules/event_store.md) | `event_store` | `on_replay` | `record`, `start_recording`, `stop_recording`, `replay`, `count`, `clear` |
| [AI Chat](modules/ai_chat.md) | `ai_chat` | `on_response`, `on_chunk`, `on_error` | `complete`, `chat`, `reset` |
| [AI Claude Code](modules/ai_claude_code.md) | `ai_claude_code` | `on_response`, `on_chunk`, `on_error` | `complete`, `chat`, `reset` |
| [AI OpenCode](modules/ai_opencode.md) | `ai_opencode` | `on_response`, `on_chunk`, `on_error` | `complete`, `chat`, `reset` |

---

See [module-development.md](../module-development.md) for how to write your own module.
