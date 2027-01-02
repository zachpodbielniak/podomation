# Podomation -- Claude Code Instructions

## Project Overview

Podomation is a modular, event-driven automation engine. C codebase on GLib/GObject.

## Build & Test

```bash
make DEBUG=1          # Debug build -> build/debug/
make                  # Release build -> build/release/
make test             # Run all tests (`make tests` is an alias)
make test-verbose     # Verbose test output
make DEBUG=1 test     # Debug tests
make test-integration # ...plus the cases needing real infrastructure
```

Output: `build/release/` or `build/debug/` (with `DEBUG=1`).

### Tests stay hermetic

`make test` must pass with no network, no podman, no libvirt and nothing
listening anywhere. A test needing real infrastructure skips unless
`POD_TEST_INTEGRATION` is set, and runs under `make test-integration`.

All test targets and their build prerequisites disable inherited SSH/Git askpass helpers, terminal Git prompts, and SSH agent access. This is target-specific and leaves ordinary builds and the installed engine unchanged. `make check-test-environment` injects hostile credential settings and verifies both build and runner environments for `test`, `tests`, `test-verbose`, and `test-integration`. Integration fixtures must authenticate without interactive credentials.

**A test that can hang is worse than one that fails.** The container
module's `ssh://` test used to spawn a real `ssh` at `127.0.0.1`; on a
machine that has not accepted that host key, OpenSSH runs `SSH_ASKPASS`
and waits for a person for ever, taking every test after it with it. A
failure names itself; a hang looks exactly like a slow build.

Anything shelling out to `ssh` passes `-o BatchMode=yes` **in the module**,
not just in the test — nobody is watching a connection the engine opens.
An empty `DISPLAY` or `SSH_ASKPASS` does not reliably suppress the helper.
See `docs/module-development.org#hermetic-tests`.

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

## DSL Syntax — Quick Reference

**RULE #1: The parser is the only authority. Verify every DSL you write:**

```bash
./build/release/podomation validate FILE.pod -M ./build/release/modules
```

**RULE #2: `skills/podomation-dsl/` is the full reference.** It is grounded in the lexer and
parser, and `make verify-skill` machine-checks every snippet in it against the real parser.
Read it before writing anything non-trivial:

| File | Covers |
|------|--------|
| `skills/podomation-dsl/SKILL.md` | workflow, core grammar, top traps |
| `reference/grammar.md` | complete grammar, every block form, modifier order |
| `reference/interpolation.md` | `{}`, `${}`, `$()`, filters, `??`, ternary, math |
| `reference/pitfalls.md` | failure modes with verbatim validator errors |
| `reference/modules.md` | module inventory and discovery |
| `reference/recipes.md` | verified working patterns |

**RULE #3: Any change to the DSL must be mirrored into that skill, in the same commit.**
See [Agent Skill — Keep In Sync](#agent-skill--keep-in-sync).

**RULE #4: `data/examples/` validates, but only syntactically.** All 101 files there pass
`podomation validate` and `make check-examples` keeps it that way — so the *syntax* is a
safe model. The handler names, event names and argument counts in them are **not** checked
by the validator (see below), so confirm those against `help-module` before copying.

### What `validate` does and does not catch

It checks **syntax**, **module existence**, and **`->config()` property names**. It does **not**
check handler function names, event names, argument counts, or result properties — those fail
only at runtime. `print->no_such_function()` and `t->on_typo` both validate clean. Confirm names
with `podomation help-module <name>`, and check wiring with `podomation simulate FILE.pod`.

### Core Constructs

Comments are `#` only. `/* */` and `//` are lexer errors.

```
# Pod declaration
pod name = module_name->new(arg1, arg2);
pod name = module_name->new(kwarg: value);      # kwargs form

# Binding
name->event_name => handler->function(args);

# Result capture
res result := name->event => handler->function(args);

# Persistent result (survives across events) — 'persist' follows ':='
res result := persist name->event => handler->function(args);

# Pipe chain
name->event => handler1->func(args) | handler2->func("{pipe->field}");

# Where clause guard (&& || ! and parentheses are supported)
name->event where result->field == "value" => handler->func(args);

# Conditional — if/elif/else takes NO trailing semicolon
if result->field == "value" {
    name->event => handler->func(args);
} elif result->field == "other" {
    name->event => handler->func(args);
} else {
    name->event => handler->func(args);
}

# Retry — a STANDALONE statement; it can never follow '=>'
retry(3, backoff: "exponential") {
    res r := name->event => handler->func(args)
             circuit_breaker(threshold: 5, reset: "1m");
} on_failure => log->write_error("failed: {error}");

# Parallel block — inline form inherits the outer pod and event
name->event => parallel {
    res a := handler1->func(args);
    res b := handler2->func(args);
};
```

Inline `bash { }`, `crispy { }` and `bacon { }` bodies are read verbatim to the matching
brace, using that language's own quotes and comments to decide which braces count: a
`# don't` comment is fine in `bash` and `bacon`. See `reference/grammar.md`.

Every statement ends in `;` except `if/elif/else`. Other blocks — `parallel`, `sync`, bare
sequential `{ }`, `retry`, `foreach`, `switch`, `try/on_error` — end with `};` or `;`.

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

All interpolation happens **inside double-quoted strings**.

```
"{result->field}"                     # property access on a result
"{result->field[key]}"                # nested dict key lookup
"{pipe->field}"                       # current pipe stage value
"{pipe[N]->field}"                    # Nth pipe stage (0-based)
"{pipe[-1]->field}"                   # last pipe stage
"${ENV_VAR}"                          # environment variable
"$(command)"                          # shell substitution — stdout, newlines stripped
"{field|regex(\"pat\",\"rep\")}"      # inline regex substitution
"{field|regex(\"pat\")}"              # inline regex extraction (first match)
"{a ?? \"fallback\"}"                 # null coalescing (spaces around ?? required)
"{a ? \"yes\" : \"no\"}"              # ternary
```

Filters are exactly these eight: `upper` `lower` `trim` `length` `default` `replace`
`substring` `regex`. See `skills/podomation-dsl/reference/interpolation.md`.

### Shell Substitution `$(command)`

Runs a shell command and inlines its stdout (trailing newlines stripped, matching bash).

**`$(...)` only works inside a string literal.** `$` is not a token on its own, so a bare
`var x = $("cmd");` is a lexer error: `unexpected character '$' (0x24)`.

Inner `{var}` and `${ENV}` are expanded before the shell sees the command, each inserted
quoted for where it sits (bare, `'...'` or `"..."`), so a value is always one literal word
and never code:

```
var region  = "$(aws configure get region)";
var db_host = "$(consul kv get db/primary)";

timer->on_tick => log->write_info("kernel=$(uname -r) host=$(hostname -s)");
timer->on_tick => log->write_info("svc=$(systemctl is-active {service_name})");
```

Config (`config.yaml`):

```yaml
shell:
  enabled: true
  executable: /bin/bash   # default
  flag: "-c"              # default
  timeout_ms: 5000        # enforced; 0 waits for ever
  on_error: warn          # empty | warn | fatal (fatal never exits the engine)
```

`var` declarations at top level are evaluated **config-time**: once, when first needed, and kept (a `var` inside a block runs each time the block does).
Strings inside bindings are evaluated **bind-time** (per event dispatch).

### Regex Operators (=~ and !~)

Uses GLib GRegex (PCRE). Supports inline flags: `(?i)` case-insensitive, `(?m)` multiline, etc.

After a `=~` match, capture groups populate `rematch->` scope:

```
{rematch->0}          # full match
{rematch->1}          # first capture group
{rematch->name}       # named group via (?P<name>...)
{rematch->count}      # number of groups
{rematch->matched}    # "true" or "false"
{rematch[-1]->value}  # last group (negative indexing)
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
name->on_*               # glob: matches on_tick, on_message, ...
name->on_t?ck            # glob: single wildcard char
name->/on_(get|post)/    # regex: enclosed in /.../ delimiters
```

Keywords cannot be used as bare event names — `on_error`, `on_failure`, `default`, `case`,
`in`, `where`, `wait`, `try`, `sync`, `parallel` and the rest of the keyword list all fail with
`expected identifier, got '<keyword>'`. Reach them with a pattern: `name->/on_error/` or
`name->on_err*`.

### Module Names (must match get_name() exactly)

The LSP resolves both forms on either side of `=>`: `receipt->` (module name) and `kitchen->`
(pod name) complete the same handler set, mirroring the engine's own pod-name → module-type
order. After a bare `=>` it offers handler-capable pods as well as module names; source-only
pods are excluded.

All modules live under `modules/` — no `sources/`, `handlers/`, or `combined/` subdirectories.
All modules are treated equally regardless of role.

**Do not write a module name from memory — the set changes.** Discover it:

```bash
podomation list-modules            # NAME / ROLE / DESCRIPTION for every module
podomation help-module <name>      # constructor, events, handlers, config properties
```

The `NAME` column is authoritative. Note that some `help-module` EXAMPLES blocks are stale —
`help-module timer` shows `timer_event->new(...)`, which does not exist. Trust `NAME` and the
validator over example text.

A `pod` declaration needs an `event-source` or `dual` module; the right side of `=>` needs an
`event-handler` or `dual` module. Both are checked at validate time.

As of 1.0.0 there are **117** modules — 17 `event-source`, 23 `event-handler`, 77 `dual`. The
current inventory is listed in `skills/podomation-dsl/reference/modules.md`; regenerate it from
`list-modules` rather than editing either list by hand.

`ai_chat` selects all ai-glib HTTP and CLI providers through `modules.ai_chat.provider`, including `openai-compatible`, `codex-cli`, `cursor`, and `antigravity`; discover their options with `help-module ai_chat`. `ai_classify` and `ai_digest` accept HTTP providers only. See `docs/modules/ai_chat.org` for CLI session semantics.

Dedicated CLI modules `ai_codex_cli`, `ai_cursor`, and `ai_antigravity` each have their own YAML block and `new([session_id], [working_directory])` constructor, matching the other CLI modules; responses include `session_id` when available.

One of them, `self`, is **not** a `.so`: it is compiled into libpodomation and registered by
`pod_module_manager_new()`, so it is present with or without `-M`. It behaves like any other
handler module everywhere else — `list-modules`, `help-module`, LSP completion, validation.

`state_store` accepts DSL tuples and named C dictionaries, preserving empty string keys and values. Its optional flat-file persistence reads complete `key=value` lines without a fixed record-size limit; the format has no escaping, so persistent keys cannot contain `=` or newlines and persistent values cannot contain newlines. See `docs/modules/state-store.org`.

### The `self` Namespace

`self` is always available — no `pod` declaration, no module path. It exposes read-only facts
about the event being dispatched, plus two key/value stores that differ only in lifespan.

```
# named entities, read by interpolation
"{self->event_trace_id}"   # UUID unique to this event chain
"{self->event_name}"       # "{self->event_source}"  "{self->event_seq}"
"{self->pod_name}"         # "{self->pod_id}"
"{self->elapsed_ms}"       # "{self->step_count}"    "{self->started_at}"
"{self->last_handler}"     # "{self->last_ok}"       "{self->last[field]}"
"{self->pid}"              # "{self->hostname}"

# the two stores
"{self->chain[key]}"       # lifespan: one event chain
"{self->pod[key]}"         # lifespan: the pod, across events; per pod

# handler actions — scope is "chain" (default) or "pod"
name->event => self->set(key: "k", value: "v");
name->event => self->set(key: "k", value: "v", scope: "pod");
res g := name->event => self->get(key: "k");            # -> value, found
name->event => self->incr(key: "n", scope: "pod");      # -> value, previous
name->event => self->unset(key: "k");
res h := name->event => self->history();                # -> json, count
res s := name->event => self->step(index: "-1");        # negative = from newest
res i := name->event => self->info();                   # every named entity
```

A `where` guard compares one `name->property` pair and has no index operator, so
`where self->chain[k] == "v"` does not parse. Each store is also injected flat for that:

```
name->event where self_chain->stage == "done" => log->write_info("ok");
name->event where self_pod->mode != "paused"  => shell->exec("./work.sh");
```

The chain store is shared by every binding, pipe stage and block the event triggers, and is
destroyed when the chain ends. The pod store survives to the next event and is per pod.
Full reference: `docs/modules/self.org`.

### Regex Handler Module

```
res m := source->event => regex->match("pattern");
# returns: matched, match, groups[], count

res r := source->event => regex->replace("pattern", "replacement");
# returns: value, count

res s := source->event => regex->split("delimiter_pattern");
# returns: parts[], count

res f := source->event => regex->find_all("pattern");
# returns: matches[], count

res n := source->event => regex->extract_named("(?P<key>...)...");
# returns: matched, plus one field per named group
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
- **`=` is pod/var declaration only** — not used for comparison or binding.
- **`#` is the only comment syntax.** `/* */` and `//` are lexer errors.
- **Strings use double quotes only.** `'single'` is a lexer error.
- **Run `podomation validate`** on everything before calling it done.

### Common Mistakes to Avoid

Each of these was verified against `podomation validate` 1.0.0. Full list with the exact error
text: `skills/podomation-dsl/reference/pitfalls.md`.

| Wrong | Correct | Why |
|-------|---------|-----|
| `/* comment */` or `// comment` | `# comment` | `#` is the only comment form |
| `res persist r := ...` | `res r := persist ...` | `persist` follows `:=` |
| `evt => retry(3) { ... }` | `retry(3) { ... }` as its own statement | `retry` is not a handler |
| `t->on_error => ...` | `t->/on_error/ => ...` | `on_error` is a reserved keyword |
| `var x = $("cmd");` | `var x = "$(cmd)";` | `$(...)` only works inside a string |
| `t->on_tick = handler->f()` | `t->on_tick => handler->f()` | `=` never binds |
| `pod a = aggregate;` | `pod a = aggregate->new();` | constructor is required |
| `Timer.new(1000)` | `timer->new(1000)` | no dot notation, no PascalCase |
| `Log.WriteInfo(...)` | `log->write_info(...)` | same |
| `name->event -> handler->f()` | `name->event => handler->f()` | `->` is not `=>` |
| `result.field` | `result->field` | member access is `->` |
| `handler->f({"k": "v"})` | kwargs, or pass a JSON string | no object literals as arguments |
| `f("body", title: "T")` | `f(text: "body", title: "T")` | args are all-positional or all-kwargs |
| `'single quotes'` | `"double quotes"` | only `"` opens a string |
| `if ... { };` | `if ... { }` | `if/elif/else` takes no `;` |
| a bare `log->write_info("x");` | bind it to an event | unbound direct calls are rejected |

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
- `data/examples/` is syntactically sound (all 101 validate, enforced by `make check-examples`),
  but the validator never checks handler names or arity — do not copy those on faith.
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
| `src/core/pod-self.c` | The built-in `self` module: chain/pod stores, step history, scope sync |
| `src/core/pod-binding.c` | Runtime binding object |
| `src/core/pod-pod.c` | Pod instance object |
| `src/core/pod-scope.c` | Variable/result scope |
| `src/config/pod-config.c` | YAML config loading |
| `skills/podomation-dsl/` | Agent skill teaching the DSL -- update with any DSL change |

## Conventions

- **The main thread does no I/O and no heavy compute.** A source whose poll blocks uses `PodSourceWork` (`src/core/pod-source-work.h`, since 1.11.1): one run at a time, one remembered follow-up, copies only on a worker, results applied on the context `start()` was given. Programs go through `pod_subprocess_run_async()` on that pushed context, and cancel kills the process group. A blocking call that is not a program uses `pod_source_work_call()`, which posts the result with `pod_idle_source_attach()` and returns. Do not use `g_task_run_in_thread()` or `g_main_context_invoke()` from that worker: a waiting invoke can run on the worker and deadlock a `stop()` that is not iterating. See `docs/module-development.org`.
- **Never pass a non-literal string to `g_variant_new_string()`.** Use
  `pod_variant_new_string_lossy()` (`core/pod-util.h`): invalid UTF-8 is a
  GLib-CRITICAL and a dropped key, and command output, file data, headers and
  query strings can hold any bytes. A key from outside text uses `"{@sv}"`
  with the helper. See `docs/module-development.org#strings-you-did-not-write`.
- **Never reach for the default `GMainContext`.** `g_timeout_add()`,
  `g_idle_add()`, `g_io_add_watch()`, `g_unix_fd_add()`,
  `g_unix_signal_add()` and `g_source_remove()` all operate on the
  *default* context regardless of the thread-default, so every one of
  them is a bug in an embedded engine. Use `core/pod-source.h`:
  `pod_timeout_source_attach()` / `_attach_seconds()` /
  `pod_idle_source_attach()` / `pod_io_watch_source_attach()` to start
  one and `pod_source_clear(&self->source)` to stop it, and hold the
  `GSource *` rather than the id. The engine's context is
  `self->context` (`pod_engine_get_main_context()`); a source module is
  handed one as `start()`'s `context` argument. This cost a hard
  deadlock: `dispatch_binding_with_timeout()` ran a nested `GMainLoop`
  on the default context, so an application driving its own context
  never returned from the emit -- and no test caught it, because they
  all run on the default context where the two are the same object.
  A test that means to catch it runs on a `g_main_context_new()`, which
  is what `tests/test-source-helpers.c` does; on the default context the
  wrong spelling and the right one behave identically.
  `tools/check-source-helpers.sh` fails `make test` on any of those
  spellings in `src/` or `modules/`, comments stripped first, because no
  unit test can see a call site that drifted back. Every site is
  converted; the list that used to sit here is empty.
- **`NULL` is the *global default* context, not the thread-default.**
  `g_source_attach(src, NULL)` goes exactly where `g_timeout_add()` does,
  so passing NULL to the helpers above fixes the removal half and nothing
  else. This was asserted the other way round in `pod-source.h`'s own doc
  comment, in `pod-mqtt-broker.c`, and in a test named
  `null-context-uses-thread-default` that asserted something true of both
  readings -- three copies of a claim nobody had run. Checked against GLib
  2.88.3 with a context pushed. A caller genuinely handed no context -- a
  *handler*, or `PodModuleClass.activate`, which takes none -- asks for
  `g_main_context_get_thread_default()` by name; `otel`, `aggregate`,
  `mq_fifo`, `mq_mqueue` and the MQTT broker all do.
- **An fd watch on the wrong context is worse than a timer on it.** A
  timer that does not fire is a feature that does not happen; a
  `g_io_add_watch()` on a loop nobody runs is a device, a FIFO, a
  mountinfo poll or a libvirt socket that is *never read at all*, with a
  module reporting itself as running throughout. The check script found
  seven modules nobody had written down -- `udev`, `fs_mount`, `mq_fifo`,
  `mq_mqueue`, `aggregate`, `dlq` and `ntfy` -- and four of them were of
  that kind. The hand-written list was of the calls somebody had noticed,
  which is what a hand-written list always is.
- **A `g_source_remove()` against a field nothing ever assigns is a
  feature that does not exist.** `ntfy` had `auto_reconnect` and
  `reconnect_interval_s` in its config, its help text and its properties,
  a `reconnect_timer` field, and two removals of it -- in `stop()` and in
  `dispose()` -- against a value that could only ever be 0. Nothing
  attached one, so a dropped ntfy stream has never been re-subscribed.
  `dlq` had the same shape with `poll_source_id` and a "periodic DLQ file
  scan" that does not exist. Both dead fields are gone and both gaps are
  named in a comment where the field was, because deleting the removals
  is what makes the gap visible: the code read as though the feature was
  there. ntfy's auto-reconnect is still unimplemented.
- **Build outbound HTTP requests with `<core/pod-http.h>` (included by
  name; it is not in `<podomation.h>`), never `soup_message_new()`.** libsoup follows redirects by default and copies
  the request headers onto the redirected message, so a module's
  PRIVATE-TOKEN, X-Vault-Token or X-Gotify-Key went wherever a Location
  header pointed. `pod_http_message_new(method, url,
  POD_HTTP_CARRIES_CREDENTIALS)` sets `SOUP_MESSAGE_NO_REDIRECT` before a
  header can be added; read the answer with `pod_http_send_and_read()` /
  `_finish()`, or `pod_http_check_redirect()` after a streaming send or a
  WebSocket handshake, and a refused redirect is
  `POD_ERROR_HTTP_REDIRECT_REFUSED`. `POD_HTTP_NO_CREDENTIALS` only when
  nothing in the header, body or URL is secret. Keep credentials out of
  URLs where the API takes a header. `tools/check-http-redirects.sh`
  fails `make test` on a bare constructor. See
  `docs/module-development.org#outbound-http`.
- **Read a handler's arguments with `core/pod-params.h`, never
  `g_variant_lookup()` alone.** They arrive as a positional tuple from
  the DSL -- *both* call forms build one, because
  `build_params_from_kwargs()` maps the keyword names onto the declared
  order first -- and as an `a{sv}` from a C caller. `g_variant_lookup()`
  asserts its argument is a dictionary, so a module reading only that
  shape takes a GLib CRITICAL and then refuses for an argument that was
  supplied. Prefer `pod_params_lookup_string(handler, event_name,
  params, "name")`, which takes the position from the module's own
  `get_handler_params()` rather than from a number written out at the
  call site. An empty string reads as absent in both shapes: the engine
  pads a keyword call out to the handler's declared width with `""`, so
  a deliberate empty string and an omitted optional are the same bytes.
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

When adding a new virtual method, consume one padding slot, update this table,
**and bump `POD_MODULE_ABI_VERSION` in `src/module/pod-module.h`**. Taking a
padding slot changes the shape of `PodModuleClass`: a module built after the
change sets a pointer an older engine reads as padding, and an older module
leaves one the newer engine calls through. The loader refuses a module whose
`pod_module_abi_version` stamp disagrees -- *before* calling
`pod_module_register()`, because registering is what hands over the mismatched
class and a GType registration cannot be undone. A module exporting no stamp is
loaded with a warning: absent is "it did not say", not "it said no", and
refusing on it would break every module built before the check existed.
`POD_MODULE_DECLARE_ABI()` emits the symbol and every shipped module has it;
the same bump is due when any struct in `PodModuleConfigs` or `PodEngineStats`
changes, since `configure` is handed all of them (1.6.0 added an email field without
it, and an installed homeassistant module read a number as a pointer);
`tests/test-module-abi.c` holds the sizes and fails if one changed under the same number,
and fails if a module loses its stamp, and it checks the built `.so`
files rather than grepping the sources -- a macro in a file the module's
Makefile does not compile would pass a grep.

## CLI Subcommands

| Command | Purpose |
|---------|---------|
| `run` | Start the engine (default) |
| `validate` | Check config + DSL without starting |
| `simulate` | Dry-run: print the resolved binding topology, verbose trace |
| `list-modules` | Show all loaded modules with role and description |
| `help-module <name>` | Print detailed help for a specific module |
| `admin <cmd>` | Send JSON-RPC to running engine |
| `replay` | Replay events from event store |

A `.pod` file can be passed directly (`podomation file.pod`) to run standalone with all
modules enabled and no YAML config.

## Writing DSL Examples

**CRITICAL: run the parser. Do not write DSL from memory, and do not trust prose — including
this file.**

```bash
./build/release/podomation validate FILE.pod -M ./build/release/modules
```

Order of authority when sources disagree:

1. `podomation validate` — the parser itself
2. `skills/podomation-dsl/` — machine-checked against the parser by `make verify-skill`
3. This file — a quick reference, hand-maintained, can drift
4. `data/examples/` — authoritative for *syntax* (all 101 validate, gated by `make check-examples`),
   not for handler names or argument counts

Remember that `validate` does not check handler function names, event names, or argument
counts. Confirm those with `podomation help-module <name>` and `podomation simulate`.

## Git Commits

Use Conventional Commits: `feat:`, `fix:`, `docs:`, `test:`, `chore:`, `refactor:`

Do not push unless asked, except that a version bump is always pushed with its tag (see
Versioning).

## Versioning

The version lives in `config.mk` (`VERSION_MAJOR`, `VERSION_MINOR`, `VERSION_MICRO`) and every
release on master carries an annotated tag `v<MAJOR>.<MINOR>.<MICRO>` (e.g. `v1.0.1`) on the
commit that sets it. The older lightweight tags `v0.1.0` and `v0.2.0` predate this policy and do
not match their commits' `config.mk`; leave them alone.

- **Micro** (+1): every change landing on master that changes what is built: bug fixes, patches,
  small features, new handler/config options, polish (`fix`, `perf`, small `feat`, `refactor`,
  a `chore(deps)` submodule bump that changes a bundled library). Changes that touch only docs,
  tests, the skill or tooling (`docs`, `test`, `ci`, plain `chore`) do not bump; they ride with
  the next release.
- **Minor** (+1, micro back to 0): a major feature: a new module, a new DSL construct, a new
  subsystem or CLI subcommand, or anything that breaks compatibility with earlier versions (DSL
  syntax, YAML config keys, handler names or result properties, the C/GIR API).
- **Major**: never bumped without asking the user first. It also changes the shared library's
  SONAME (`libpodomation-1.0.so.$(VERSION_MAJOR)`).
- `LIB_NAME`'s `-1.0` (the API/GIR version) and `POD_MODULE_ABI_VERSION` are separate and not
  changed by these bumps; the ABI version follows its own rule (see PodModuleClass above).

One bump per landing, the highest kind it contains: a merge that brings in several changes
bumps once (minor if any of them is a major feature, else micro).

- **Every landing is released at once.** Each landing on master that changes the build bumps,
  is tagged and pushed immediately; nothing that changes the build waits on master untagged for
  a later release.
- **Merging a branch** (the usual case, from a worktree under `trees/`): bump in the merge
  commit itself, so the tag marks the merge and the branch never carries a version:

  ```bash
  git merge --no-ff --no-commit feat/x     # resolve conflicts if any
  $EDITOR config.mk                        # bump VERSION_MINOR or VERSION_MICRO
  make clean all && make test              # the targets the change needs
  git commit                               # merge message names the new version
  git tag -a v1.1.0 -m 'v1.1.0'
  git push origin master v1.1.0
  ```

  Fast-forward merges have no commit to hold the bump; use `--no-ff`. A merge that lands only
  docs/tests may fast-forward and is not tagged.
- **Working directly on master**: bump `config.mk` in the change's own commit (or, for a run of
  commits, in the last one), then tag that commit and push it with the tag.
- Tag only a commit whose `config.mk` matches the tag, after its build and tests pass; never move
  or delete a pushed tag; a broken release is fixed by the next micro.

### Registry monitor

The existing `registry` dual module watches one Registry v2 repository per pod, with exact-tag or glob filtering, automatic anonymous/private bearer negotiation, Basic authentication, digest-change/removal events and polling health edges. Its original four constructor arguments remain valid; optional `tag_pattern`, `username`, `password` follow them. Use `on_tag_updated("latest")` for repushes, and invoke `get_tags`, `get_digest` and `refresh` on the configured pod. See `docs/modules/registry.org`; polling is not a provider audit-event feed. Default tests avoid sockets; protocol tests use a local SoupServer with POD_TEST_INTEGRATION=1.
