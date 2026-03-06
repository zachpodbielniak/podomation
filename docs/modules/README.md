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
| [Cron](sources/cron.md) | `cron_event` | `on_schedule` |
| [Timer](sources/timer.md) | `timer_event` | `on_tick` |
| [Inotify](sources/inotify.md) | `inotify_event` | `on_modify`, `on_create`, `on_delete`, `on_move` |
| [Public IP](sources/public-ip.md) | `public_ip_event` | `on_same`, `on_different` |
| [Engine Event](sources/engine-event.md) | `engine_event` | `on_startup`, `on_shutdown`, `on_sigusr1`, `on_sigusr2`, `on_sighup` |
| [D-Bus](sources/dbus.md) | `dbus_event` | `on_signal` |
| [Journal](sources/journal.md) | `journal_event` | `on_entry` |
| [Exec Pipe](sources/exec-pipe.md) | `exec_pipe` | `on_line`, `on_exit` |
| [Cert Monitor](sources/cert-monitor.md) | `cert_monitor` | `on_expiring`, `on_valid`, `on_error` |
| [DNS Monitor](sources/dns-monitor.md) | `dns_monitor` | `on_changed`, `on_same` |
| [Healthcheck](sources/healthcheck.md) | `healthcheck` | `on_healthy`, `on_degraded`, `on_unhealthy`, `on_recovered` |

## Event Handlers

| Module | DSL name | Actions |
|--------|----------|---------|
| [Email](handlers/email.md) | `email` | `send` |
| [Log](handlers/log.md) | `log` | `write_info`, `write_warning`, `write_error`, `write_debug` |
| [Network](handlers/network.md) | `network` | `http_get`, `http_post` |
| [Print](handlers/print.md) | `print` | `string_line`, `string` |
| [System](handlers/system.md) | `system` | `hostname`, `uptime`, `execute` |
| [Webhook](handlers/webhook.md) | `webhook` | `post` |
| [State Store](handlers/state-store.md) | `state_store` | `set`, `get`, `delete`, `increment`, `has` |
| [Rate Limiter](handlers/rate-limiter.md) | `rate_limiter` | `check`, `reset` |
| [Transform](handlers/transform.md) | `transform` | `json_extract`, `regex_extract`, `to_upper`, `to_lower`, `template`, `filter` |
| [Metrics](handlers/metrics.md) | `metrics` | `counter`, `gauge`, `histogram`, `push` |

## Combined (Source + Handler)

| Module | DSL name | Source events | Handler actions |
|--------|----------|---------------|-----------------|
| [GPIO](combined/gpio.md) | `gpio` | `on_high`, `on_low`, `on_change` | `set_high`, `set_low`, `toggle` |
| [HTTP Server](combined/http.md) | `http_event` | `on_get`, `on_post`, `on_put`, … | `serve_text`, `serve_file`, `serve_directory` |
| [Process](combined/process.md) | `process_event` | `on_success`, `on_error` | `execute`, `execute_and_capture` |
| [MQTT](combined/mq_mqtt.md) | `mq_mqtt` | `on_message` | `publish` |
| [FIFO](combined/mq_fifo.md) | `mq_fifo` | `on_message` | `publish` |
| [POSIX Mqueue](combined/mq_mqueue.md) | `mq_mqueue` | `on_message` | `publish` |
| [Socket](combined/socket.md) | `socket_event` | `on_connect`, `on_message`, `on_disconnect` | `send` |
| [Aggregate](combined/aggregate.md) | `aggregate` | `on_flush` | `buffer`, `flush`, `debounce` |
| [Container](combined/container.md) | `container_event` | `on_start`, `on_stop`, `on_die`, `on_health` | `start`, `stop`, `restart` |
| [Chat](combined/chat.md) | `chat_event` | `on_message`, `on_mention`, `on_image`, `on_reaction`, `on_redaction`, `on_edit` | `send_message`, `send_formatted`, `send_image`, `send_reaction`, `redact`, `read_history`, `get_members` |
| [DLQ](combined/dlq.md) | `dlq` | `on_failed_event` | `store`, `replay`, `list`, `clear` |
| [Event Store](combined/event_store.md) | `event_store` | `on_replay` | `record`, `start_recording`, `stop_recording`, `replay`, `count`, `clear` |
| [AI Chat](combined/ai_chat.md) | `ai_chat` | `on_response`, `on_chunk`, `on_error` | `complete`, `chat`, `reset` |
| [AI Claude Code](combined/ai_claude_code.md) | `ai_claude_code` | `on_response`, `on_chunk`, `on_error` | `complete`, `chat`, `reset` |
| [AI OpenCode](combined/ai_opencode.md) | `ai_opencode` | `on_response`, `on_chunk`, `on_error` | `complete`, `chat`, `reset` |

---

See [module-development.md](../module-development.md) for how to write your own module.
