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

117 modules: 17 `event-source`, 23 `event-handler`, 77 `dual`. Re-run `list-modules` rather
than trusting this list.

### event-source (17)

`astronomical` `auth` `cert_monitor` `cron` `dbus` `dns_monitor` `exec_pipe` `forgejo_poll`
`gitea_poll` `github_poll` `gitlab_poll` `healthcheck` `inotify` `journal` `notifications` `public_ip`
`timer`

### event-handler (23)

`acme` `ai_classify` `ai_digest` `ai_vision` `distrobox` `fileio` `firewall` `json`
`log` `metrics` `network` `otel` `print` `rate_limiter` `regex` `self`
`shell` `state_store` `system` `text` `transform` `varfile` `webhook`

`self` is the one module that is **not** a `.so`. It is built into libpodomation and is
therefore present even with no module path at all. Everything else about it is normal: it has
a role, a `help-module` page, and LSP completion. See [The `self` namespace](#the-self-namespace)
below.

### dual — source and handler (77)

`aggregate` `ai_antigravity` `ai_chat` `ai_claude_code` `ai_codex_cli` `ai_cursor` `ai_grok_build` `ai_opencode`
`alertmanager` `audio` `bacon` `bash` `bluetooth` `caldav` `camera` `clipboard`
`cmacs` `container` `context` `crispy` `db_postgres` `db_sqlite` `discord` `disk`
`display` `dlq` `email` `engine` `ethernet` `event_store` `forgejo` `fs_btrfs`
`fs_mount` `fs_zfs` `geo` `git` `gitea` `github` `gitlab` `gotify`
`gpio` `homeassistant` `http` `idle` `kubernetes` `market` `mastodon` `matrix`
`mpris` `mq_fifo` `mq_mqtt` `mq_mqueue` `nats` `ntfy` `octoprint` `power`
`process` `qbittorrent` `receipt` `redis` `registry` `rss` `sentry` `serial`
`slack` `socket` `ssh` `sysmon` `systemd` `telegram` `udev` `unifi`
`vault` `vm_proxmox` `vm_virtmanager` `weather` `wifi`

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
| `network` | handler | `http_get` / `http_post` / `http_request` / `download` ...; JSON cannot be written in a rule, see `docs/modules/network.org` |
| `shell` | handler | run commands and capture output |
| `state_store` | handler | persist values across events |

Confirm the exact function names with `help-module` before using them — the validator
does not check them.

`state_store` preserves empty string keys and values and accepts both DSL tuples and named C dictionaries. With `db_path` configured, it loads complete `key=value` records, including records longer than 4096 bytes. There is no escaping: persistent keys cannot contain `=` or newlines, and persistent values cannot contain newlines. See `docs/modules/state-store.org`.

## The `self` namespace

`self` is always available — no `pod` declaration, no `-M`. It answers two recurring
questions: *what event am I in*, and *how do I carry a value from one step to the next*.

### Named entities

Read by interpolation; no handler call needed.

```pod
pod t = timer->new(1000);
t->on_tick => log->write_info("[{self->event_trace_id}] {self->event_name} on {self->pod_name}");
t->on_tick => log->write_debug("seq={self->event_seq} elapsed={self->elapsed_ms}ms steps={self->step_count}");
t->on_tick => log->write_debug("prev={self->last_handler} ok={self->last_ok} host={self->hostname} pid={self->pid}");
```

The full list is `event_trace_id` `event_name` `event_source` `event_seq` `pod_name` `pod_id`
`started_at` `started_unix` `elapsed_ms` `step_count` `last_handler` `last_pod` `last_event`
`last_ok` `last_duration_us` `pid` `hostname`, plus three nested dictionaries: `chain`, `pod`
and `last`. Confirm it with `podomation help-module self`.

### The two stores

| Store | Lifespan | Read as |
|---|---|---|
| `chain` | one event chain — every binding, pipe stage and block that event triggers | `{self->chain[key]}` |
| `pod` | the life of the pod; carries across events, one per pod | `{self->pod[key]}` |

```pod
pod t = timer->new(1000);

# chain: hand a value to a later binding on the same event
t->on_tick => self->set(key: "stage", value: "fetched");
t->on_tick => log->write_info("stage is {self->chain[stage]}");

# pod: survives to the next event, and each pod has its own
t->on_tick => self->incr(key: "ticks", scope: "pod");
t->on_tick => log->write_info("tick {self->pod[ticks]}");
```

### Guards need the flat alias

A `where` guard compares one `name->property` pair. The grammar has no index operator, so the
nested form cannot appear in a guard. Each store is injected flat as well:

```pod
pod t = timer->new(1000);
t->on_tick => self->set(key: "stage", value: "fetched");
t->on_tick where self_chain->stage == "fetched" => log->write_info("ready");
t->on_tick where self_pod->mode != "paused" => log->write_info("working");
```

```pod-bad
pod t = timer->new(1000);
t->on_tick where self->chain[stage] == "fetched" => log->write_info("ready");
```

### Handler actions

`scope` is `"chain"` (the default) or `"pod"`; anything else fails the call.

```pod
pod t = timer->new(1000);

t->on_tick => self->set(key: "k", value: "v");
t->on_tick => self->set(key: "k", value: "v", scope: "pod");
t->on_tick => self->unset(key: "k");
t->on_tick => self->incr(key: "n", by: 2, scope: "pod");

res g := t->on_tick => self->get(key: "k", fallback: "none");
res k := t->on_tick => self->keys(scope: "pod");
res d := t->on_tick => self->dump();
res i := t->on_tick => self->info();
res h := t->on_tick => self->history();
res s := t->on_tick => self->step(index: "-1");

t->on_tick => log->write_info("{g->value} found={g->found} keys={k->keys} steps={h->count}");
t->on_tick => log->write_info("step {s->module}->{s->handler} returned {s->result[value]}");
```

### Previous outputs

`{self->last[field]}` reads the previous handler's result without naming its result variable —
the n8n "output of the previous node" pattern. `self->step(index)` reaches further back; a
negative index counts from the newest.

```pod
pod t = timer->new(1000);
res page := t->on_tick => network->http_get("https://example.com/");
t->on_tick => log->write_info("status {self->last[status_code]}");
```

## AI modules: `options:` reaches everything else

`ai_chat`, `ai_claude_code`, `ai_opencode` and `ai_grok_build` wrap ai-glib
providers that expose roughly seventy settings between them. The ones in daily use
have named YAML keys; every other one is reachable by name under `options:`:

```yaml
modules:
  ai_claude_code:
    enabled: true
    model: "sonnet"
    options:
      fork_session: true
      max_budget_usd: 5.0
      allowed_tools: "Read,Grep"
```

Values are converted to each setting's declared type. Keys accept underscores or
hyphens. An unknown name warns and lists what was available. Options are applied
after the named keys, so an option wins where both name the same setting.

The list is read from the provider's own properties at runtime, so it matches the
installed ai-glib rather than any written-down list:

```bash
podomation help-module ai_claude_code   # see the OPTIONS section
```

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

### Registry events

`registry` watches an explicitly configured repository on a Registry v2 endpoint (Docker Hub uses `https://registry-1.docker.io` and `library/name` for official images). Optional constructor arguments after the original `base_url, repo, token, poll_min` are `tag_pattern`, `username`, and `password`. Public bearer negotiation is automatic. Events include `on_new_tag`, `on_tag_updated`, `on_tag_removed`, `on_poll_failed`, and `on_recovered`; tag events also have parameterized forms. Repushing `latest` with changed content fires `on_tag_updated("latest")`. `get_tags()`, `get_digest(tag)`, and asynchronous `refresh()` should be called on the configured pod. Full semantics and polling limitations: `docs/modules/registry.org`.

### Selecting AI providers

`modules.ai_chat.provider` accepts ai-glib's HTTP and CLI provider names: `claude`, `openai`, `openai-compatible` (`http`), `gemini`, `grok`, `ollama`, `claude-code`, `claude-tmux`, `opencode`, `grok-build`, `codex-cli` (`codex`), `cursor`, and `antigravity`. Discover their properties with `podomation help-module ai_chat`; CLI settings such as `working_directory`, `session_id`, and `session_persistence` go under `options:`. `ai_classify` and `ai_digest` accept HTTP providers only; `ai_vision` is still a placeholder. See `docs/modules/ai_chat.org` and `data/examples/ai-providers.yaml`.

### Dedicated CLI agents

`ai_codex_cli`, `ai_cursor`, and `ai_antigravity` have independent YAML blocks under `modules`, matching the other dedicated CLI modules. Each accepts `new([session_id], [working_directory])`; empty arguments inherit YAML. Named settings are `enabled`, `model`, `system_prompt`, `session_id`, `session_persist`, `skip_permissions`, and `working_directory`, with provider-specific settings under `options:`. The response event includes `session_id` when available. `reset` clears message history only; disable `session_persist` for independent CLI calls.

```pod
pod boot = engine->new();
pod codex = ai_codex_cli->new();
pod cursor = ai_cursor->new("", "/srv/project");
pod agy = ai_antigravity->new();
boot->on_startup => codex->complete("Report status.");
boot->on_startup => cursor->complete("Report status.");
boot->on_startup => agy->complete("Report status.");
codex->on_response => log->write_info("{event->text}");
cursor->on_response => log->write_info("{event->text}");
agy->/on_error/ => log->write_error("{event->error}");
```
