# Podomation -- Claude Code Instructions

## Project Overview

Podomation is a modular, event-driven automation engine. C codebase on GLib/GObject.

## Build & Test

```bash
make DEBUG=1          # Debug build -> build/debug/
make                  # Release build -> build/release/
make test             # Run all tests
make test-verbose     # Verbose test output
make DEBUG=1 test     # Debug tests
```

Output: `build/release/` or `build/debug/` (with `DEBUG=1`).

## Code Style

- **C standard:** `-std=gnu89` (K&R-style declarations, no C99 features like `//` comments or mixed declarations)
- **Indentation:** 4 spaces, no tabs
- **Braces:** Allman style (opening brace on its own line)
- **Naming:** `pod_module_function_name` (snake_case), `PodModuleName` (PascalCase for types)
- **GObject conventions:** standard GLib/GObject patterns (G_DEFINE_TYPE, properties, signals, dispose/finalize)
- **Comments:** `/* C89 block comments only */` -- no `//` line comments
- **License header:** Every source file needs SPDX and copyright

## Architecture

```
src/
  core/       - Engine, binding, pod, scope (the runtime)
  dsl/        - Lexer, parser, AST, interpolation
  config/     - YAML config loading, C config compilation
  module/     - Module manager, base PodModule class
  interfaces/ - PodEventSource, PodEventHandler, PodLifecycleHook
  secrets/    - Secret store integration
modules/      - Built-in module implementations (.so plugins)
tests/        - Unit tests (GLib test framework)
deps/         - Bundled libraries (yaml-glib, crispy, mcp-glib, ai-glib)
```

## DSL Syntax — Complete Reference

**RULE #1: Always verify examples against `data/examples/*.yaml`. Never write DSL from memory alone.**

**RULE #2: Any change to the DSL must be mirrored into `skills/podomation-dsl/`.** That skill is
the grounded reference shipped to AI coding tools; if it drifts from the parser it teaches people
and agents to write broken DSL. See [Agent Skill — Keep In Sync](#agent-skill--keep-in-sync).

### Core Constructs

```
/* Pod declaration */
pod name = module_name->new(arg1, arg2);

/* Binding */
name->event_name => handler->function(args);

/* Result capture */
res result := name->event => handler->function(args);

/* Persistent result (survives across events) */
res persist result := name->event => handler->function(args);

/* Pipe chain */
name->event => handler1->func(args) | handler2->func("{pipe->field}");

/* Where clause guard */
name->event where result->field == "value" => handler->func(args);

/* Conditional */
if result->field == "value" {
    name->event => handler->func(args);
} else {
    name->event => handler->func(args);
}

/* Retry with circuit breaker */
name->event => retry(3, backoff: "exponential") {
    res r := handler->func(args) circuit_breaker(threshold: 5, reset: "1m");
} on_failure => log->write_error("failed: {error}");

/* Parallel block */
name->event => parallel {
    res a := handler1->func(args);
    res b := handler2->func(args);
};
```

### Operators

| Operator | Use | Example |
|----------|-----|---------|
| `->` | Member access / method call | `timer->new(1000)` |
| `=>` | Event binding | `tick->on_tick => log->write_info("hi")` |
| `=` | Pod declaration only | `pod t = timer->new(1000);` |
| `:=` | Result capture | `res r := source->event => handler->func();` |
| `\|` | Pipe to next handler | `handler1->func() \| handler2->func("{pipe->field}")` |
| `==`, `!=` | String equality guard | `where r->status_code == "200"` |
| `<`, `>`, `<=`, `>=` | Numeric/string comparison | `where r->count > "5"` |
| `=~` | Regex match (PCRE) guard | `where event->path =~ "^/api/v[0-9]+"` |
| `!~` | Negated regex match guard | `where event->user_agent !~ "(?i)bot"` |

### Interpolation

```
"{result->field}"                     /* property access on a result */
"{result->field[key]}"                /* nested dict key lookup */
"{pipe->field}"                       /* current pipe stage value */
"{pipe[N]->field}"                    /* Nth pipe stage (0-based) */
"{pipe[-1]->field}"                   /* last pipe stage */
"${ENV_VAR}"                          /* environment variable */
"$(command)"                          /* shell substitution — stdout, newlines stripped */
"{field|regex(\"pat\",\"rep\")}"      /* inline regex substitution */
"{field|regex(\"pat\")}"              /* inline regex extraction (first match) */
```

### Shell Substitution `$(command)`

Runs a shell command and inlines its stdout (trailing newlines stripped, matching bash).

Inner `{var}` and `${ENV}` are expanded before the shell sees the command:

```
var region  = $("aws configure get region");
var db_host = $("consul kv get db/primary");

timer->on_tick => log->write_info("kernel=$(uname -r) host=$(hostname -s)");
timer->on_tick => log->write_info("svc=$(systemctl is-active {service_name})");
```

Config (`config.yaml`):

```yaml
shell:
  enabled: true
  executable: /bin/bash   # default
  flag: "-c"              # default
  timeout_ms: 5000        # reserved — not yet enforced
  on_error: warn          # empty | warn | fatal
```

`var` declarations are evaluated **config-time** (once at startup).
Strings inside bindings are evaluated **bind-time** (per event dispatch).

### Regex Operators (=~ and !~)

Uses GLib GRegex (PCRE). Supports inline flags: `(?i)` case-insensitive, `(?m)` multiline, etc.

After a `=~` match, capture groups populate `rematch->` scope:

```
{rematch->0}          /* full match */
{rematch->1}          /* first capture group */
{rematch->name}       /* named group via (?P<name>...) */
{rematch->count}      /* number of groups */
{rematch->matched}    /* "true" or "false" */
{rematch[-1]->value}  /* last group (negative indexing) */
```

The scope is cleared before every new condition evaluation — no stale leaks.

Example:
```
syslog->on_entry
    where event->message =~ "(?P<action>Accepted|Failed) .* for (?P<user>\\w+)"
    => log->write_info("{rematch->action} for {rematch->user}");
```

### Event Name Patterns

```
name->on_*               /* glob: matches on_tick, on_message, ... */
name->on_t?ck            /* glob: single wildcard char */
name->/on_(get|post)/    /* regex: enclosed in /.../ delimiters */
```

### Module Names (must match get_name() exactly)

All modules live under `modules/` — no more `sources/`, `handlers/`, or `combined/`
subdirectories. All modules are treated equally regardless of their role.

**Sources (event-only):** `timer`, `cron`, `inotify`, `dbus`, `journal`,
`public_ip`, `exec_pipe`, `cert_monitor`, `dns_monitor`, `healthcheck`, `engine`,
`astronomical`, `rss`, `notifications`, `auth`

**Handlers (action-only):** `log`, `print`, `network`, `webhook`, `metrics`, `state_store`,
`rate_limiter`, `system`, `transform`, `regex`, `shell`, `firewall`, `acme`, `ai_classify`, `ai_digest`, `ai_vision`

**Combined (source+handler):** `http`, `chat`, `socket`, `container`,
`process`, `aggregate`, `dlq`, `event_store`, `gotify`, `homeassistant`, `gpio`,
`db_postgres`, `db_sqlite`, `mq_fifo`, `mq_mqtt`, `mq_mqueue`, `ai_chat`, `ai_claude_code`,
`ai_opencode`, `email`, `slack`, `discord`, `github`, `gitlab`, `gitea`, `alertmanager`,
`caldav`, `kubernetes`, `mastodon`, `ntfy`, `redis`, `sentry`, `serial`, `ssh`, `vault`, `git`, `power`, `wifi`, `ethernet`, `idle`, `bluetooth`, `mpris`, `display`, `audio`, `clipboard`, `camera`, `geo`, `weather`, `market`, `systemd`, `sysmon`, `registry`, `disk`, `octoprint`, `telegram`, `context`, `cmacs`

### Regex Handler Module

```
res m := source->event => regex->match("pattern");
/* returns: matched, match, groups[], count */

res r := source->event => regex->replace("pattern", "replacement");
/* returns: value, count */

res s := source->event => regex->split("delimiter_pattern");
/* returns: parts[], count */

res f := source->event => regex->find_all("pattern");
/* returns: matches[], count */

res n := source->event => regex->extract_named("(?P<key>...)...");
/* returns: matched, plus one field per named group */
```

### Log Module parse Handler

```
res parsed := source->event => log->parse("(?P<field>...)...");
if parsed->matched == "true" {
    source->event => log->write_info("field={parsed->field}");
}
```

### Key Rules — Never Break These

- **All identifiers are lowercase snake_case.** Never PascalCase, never dot notation.
- **`->` for member access, `=>` for binding.** They are not interchangeable.
- **`=` is pod declaration only** — not used for comparison.
- **Always read `data/examples/*.yaml`** before writing DSL. The files are tested and correct.

### Common Mistakes to Avoid

| Wrong | Correct |
|-------|---------|
| `Timer.new(1000)` | `timer->new(1000)` |
| `pod "name":` | `pod name = module->new(...);` |
| `Log.WriteInfo(...)` | `log->write_info(...)` |
| `name->event -> handler->func()` | `name->event => handler->func()` |
| `result.field` | `result->field` |

## Agent Skill — Keep In Sync

`skills/podomation-dsl/` is an agent skill that teaches AI coding tools (Claude Code,
Claude Desktop, OpenCode, ...) to write correct Podomation DSL. It is installed at the
user level with `make install-skill` and is grounded in the lexer and parser, not in prose.

**It is part of the DSL's public surface. Treat it like documentation that can fail a build.**

### When you MUST update the skill

Update `skills/podomation-dsl/` in the *same commit* as any of these:

| Change | Update |
|--------|--------|
| New/changed/removed keyword or token in `pod-dsl-lexer.c` | `reference/grammar.md` (keyword list, lexical rules) |
| New/changed statement, block, or operator in `pod-dsl-parser.c` | `reference/grammar.md`, and `SKILL.md` if it is common enough to belong in the main body |
| Changed precedence, modifier order, or semicolon rules | `reference/grammar.md` + the "traps" table in `SKILL.md` |
| New/changed interpolation syntax, filter, or operator in `pod-interpolation.c` | `reference/interpolation.md` (the filter table is exhaustive — keep it that way) |
| New/renamed/removed module | `reference/modules.md` inventory and counts |
| New or changed validation error message | `reference/pitfalls.md` (error text is quoted verbatim) |
| Anything that makes a previously-valid form invalid | `reference/pitfalls.md`, with the real error |
| New CLI subcommand or flag relevant to authoring DSL | `SKILL.md` workflow section |
| Deepening what `validate` checks | The "what validate does and does not catch" table in `SKILL.md` |

Reflect the same change in the DSL Syntax section above, so this file and the skill agree.

### How to verify

Every DSL snippet in the skill is machine-checked against the real parser. Fenced blocks
tagged ` ```pod ` must validate; blocks tagged ` ```pod-bad ` must fail.

```bash
make verify-skill      # required to pass before committing a DSL change
```

Add a ` ```pod ` snippet for each new construct and a ` ```pod-bad ` snippet for each new
error case — that is what stops the skill from rotting.

### Ground rules for skill content

- Verify against the parser, never from memory or from this file. `podomation validate` decides.
- `data/examples/` is **not** a trustworthy reference — a number of those files do not validate.
- Prefer teaching discovery (`podomation list-modules`, `help-module <name>`) over hardcoded lists
  that go stale.
- Keep `SKILL.md` to the load-bearing rules; depth belongs in `reference/`.

## Testing

Tests use GLib's test framework (`g_test_*`). Test files are in `tests/` and named `test-*.c`.

```bash
make test                           # Run all
./build/debug/tests/test-dsl-pipe   # Run specific test binary
```

## Key Files

| File | Purpose |
|------|---------|
| `src/core/pod-engine.c` | Main engine -- binding dispatch, pipe execution, lifecycle |
| `src/dsl/pod-dsl-parser.c` | Recursive descent parser |
| `src/dsl/pod-dsl-lexer.c` | Tokenizer |
| `src/core/pod-interpolation.c` | `{result->prop}` and `{pipe->field}` resolution |
| `src/core/pod-binding.c` | Runtime binding object |
| `src/core/pod-pod.c` | Pod instance object |
| `src/core/pod-scope.c` | Variable/result scope |
| `src/config/pod-config.c` | YAML config loading |
| `skills/podomation-dsl/` | Agent skill teaching the DSL -- update with any DSL change |

## Conventions

- Modules are `.so` shared objects loaded at runtime from `module_paths`
- Each module exports a `pod_module_register` symbol returning a GType
- Module DSL names (e.g., `timer`) match the string returned by `get_name()`
- Use `g_autoptr`, `g_clear_pointer`, `g_clear_object` for cleanup
- Error handling via `GError` out-parameters
- No `exit()` or `abort()` in library code -- propagate errors up
- DSL changes (lexer, parser, interpolation, modules) require a matching update to
  `skills/podomation-dsl/` and a passing `make verify-skill` in the same commit

## PodModuleClass Virtual Methods

| Method | Purpose | ABI slot |
|--------|---------|----------|
| `activate` | Activate the module | core |
| `deactivate` | Deactivate the module | core |
| `get_name` | Return module name (e.g., "timer") | core |
| `get_description` | One-line description | core |
| `configure` | Apply runtime config | core |
| `create_instance` | DSL constructor (`module->new(args)`) | core |
| `get_dependencies` | NULL-terminated array of dependency names | added |
| `get_config_example` | YAML config snippet for `--generate-config --modules` | added |
| `get_help` | Full help text for `help-module` subcommand | added |
| padding[4] | Reserved for future ABI-compatible additions | remaining |

When adding a new virtual method, consume one padding slot and update this table.

## CLI Subcommands

| Command | Purpose |
|---------|---------|
| `run` | Start the engine (default) |
| `validate` | Check config + DSL without starting |
| `list-modules` | Show all loaded modules with role and description |
| `help-module <name>` | Print detailed help for a specific module |
| `admin <cmd>` | Send JSON-RPC to running engine |
| `replay` | Replay events from event store |

## Writing DSL Examples

**CRITICAL: Always verify DSL syntax against `data/examples/*.yaml` files before writing or describing any DSL.** The example files are tested and correct. The DSL Syntax section above is the authoritative reference — do not invent syntax not listed there.

## Git Commits

Use Conventional Commits: `feat:`, `fix:`, `docs:`, `test:`, `chore:`, `refactor:`
