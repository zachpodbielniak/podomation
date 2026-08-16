---
name: podomation-dsl
description: >
  Write, review, and debug Podomation DSL — `.pod` scripts and the `pods:` block of
  podomation YAML configs. Trigger when authoring or editing pod declarations, event
  bindings (`=>`), `res` result captures, `where` guards, pipe chains, or
  retry/parallel/sync/foreach/switch/try blocks; when a `.pod` or podomation YAML file
  fails to validate; or when the user mentions podomation, `.pod` files, or asks how to
  automate something with podomation.
license: AGPL-3.0-or-later
---

# Podomation DSL

Podomation is an event-driven automation engine. Its DSL wires **event sources** to
**handlers**: a pod emits events, a binding routes each event to a handler call.

## Rule zero: validate, never guess

The DSL has a hand-written recursive-descent parser with several forms that look
plausible but do not parse. **Every DSL you write must pass the real validator before
you present it.**

```bash
podomation validate path/to/file.pod
```

Works on `.pod` files and on YAML configs (it parses the `pods:` block). Exit code 0 and
`Configuration is valid.` means it parsed. If `podomation` is not on `PATH`, use the
build output and point it at the modules directory:

```bash
./build/release/podomation validate file.pod -M ./build/release/modules
```

Iterate: write → validate → fix → re-validate. Do not hand over DSL you have not run
through it.

### What `validate` does and does not catch

Verified against podomation 1.0.0 — this boundary matters:

| Checked by `validate` | **Not** checked — fails only at runtime |
|---|---|
| All syntax / grammar | Handler **function** names (`print->no_such_function()` validates fine) |
| Unknown source module in `pod` decl | Event names (`t->on_bogus_event` validates fine) |
| Unknown handler module in a binding | Argument count and types |
| Unknown module property in `->config()` | Whether a result property actually exists |
| `include` / `crispy include` files resolve | |

So validation is necessary but not sufficient. Confirm every **function name, event name,
and argument** against `podomation help-module <name>` (see
[reference/modules.md](reference/modules.md)).

Use `podomation simulate file.pod` to print the resolved binding topology
(pod → event → handler module → function) without starting the engine — the fastest way
to confirm your bindings landed where you intended.

## Shape of a program

```pod
# Comments are '#' only.

pod ticker = timer->new(2000);                          # declare a source
ticker->on_tick => print->string_line("hello");         # bind event to handler

pod boot = engine->new();
boot->on_startup => log->write_info("engine up");
```

- `pod NAME = MODULE->new(args);` — declare an event source instance.
- `NAME->EVENT => MODULE->HANDLER(args);` — bind.
- `->` is member access. `=>` is binding. `=` is pod/var declaration only. They are
  never interchangeable.
- Every statement ends in `;`. The one exception is `if/elif/else`, which takes **no**
  trailing semicolon.
- All identifiers are lowercase `snake_case`.

Inside a YAML config the same text goes in a literal block:

```yaml
pods: |
  pod ticker = timer->new(2000);
  ticker->on_tick => print->string_line("hello");
```

## Capturing results

`res NAME := <binding>` captures the handler's result into `NAME`, then interpolate it
with `{NAME->field}`:

```pod
pod checker = timer->new(30000);
res health := checker->on_tick => network->http_get("https://example.com/health");
checker->on_tick => log->write_info("status={health->status_code}");
```

Add `persist` to keep the result across events. **`persist` goes after `:=`, before the
pod name** — not after `res`:

```pod
pod t = timer->new(1000);
res session := persist t->on_tick => print->string_line("start");
```

## Guards, pipes, control flow

```pod
pod t = timer->new(1000);
res r := t->on_tick => network->http_get("https://example.com/");

# where-guard: only fire when the condition holds
t->on_tick where r->status_code == "200" => log->write_info("ok");

# compound guards: && || ! and parentheses
t->on_tick where r->status_code == "200" && (r->cached == "no" || r->fresh == "yes")
    => log->write_info("fresh 200");

# regex guard, capture groups land in rematch->
t->on_tick where r->body =~ "(?P<user>\\w+) logged in"
    => log->write_info("user={rematch->user}");

# pipe chain: each stage sees {pipe->field}
t->on_tick => network->http_get("https://example.com/") | log->write_info("{pipe->status_code}");
```

Blocks — note which ones need a trailing `;`:

```pod
pod t = timer->new(1000);
res r := t->on_tick => network->http_get("https://example.com/");

if r->status_code == "200" {
    t->on_tick => print->string_line("ok");
} elif r->status_code == "503" {
    t->on_tick => print->string_line("busy");
} else {
    t->on_tick => print->string_line("other");
}

parallel {
    t->on_tick => print->string_line("a");
    t->on_tick => print->string_line("b");
};

retry(3, backoff: "exponential") {
    t->on_tick => network->http_get("https://flaky.example.com/");
} on_failure => log->write_error("gave up");
```

`if/elif/else` takes no `;`. `parallel`, `sync`, bare sequential `{ }`, `retry`,
`foreach`, `switch`, `try/on_error` all end with `};` or `;`.

Full grammar, every block form, and modifier stacking rules:
[reference/grammar.md](reference/grammar.md).
Interpolation, filters, `??`, ternary, math, env and shell substitution:
[reference/interpolation.md](reference/interpolation.md).

## Traps that look correct but do not parse

These are the highest-frequency failures. Each is verified against the parser; the full
list with exact error text is in [reference/pitfalls.md](reference/pitfalls.md).

| Wrong | Right | Why |
|---|---|---|
| `/* comment */` or `// comment` | `# comment` | `#` is the **only** comment syntax |
| `res persist s := t->on_tick => ...` | `res s := persist t->on_tick => ...` | `persist` follows `:=` |
| `t->on_tick => retry(3) { ... }` | `retry(3) { ... }` as its own statement | `retry` is not a handler |
| `t->on_error => ...` | `t->/on_error/ => ...` | `on_error` is a reserved keyword |
| `var r = $("hostname");` | `var r = "$(hostname)";` | `$(...)` only works **inside** a string |
| `t->on_tick = log->write_info("x");` | `t->on_tick => log->write_info("x");` | `=` never binds |
| `pod a = aggregate;` | `pod a = aggregate->new();` | constructor is required |
| `pod t = timer.new(1000);` | `pod t = timer->new(1000);` | no dot notation |
| `handler->f({"k": "v"})` | pass kwargs or a string | no object literals as arguments |
| `'single quotes'` | `"double quotes"` | only `"` starts a string |

Reserved words that cannot be used as event names: `on_error`, `on_failure`, `default`,
`case`, `in`, `where`, `retry`, `parallel`, `sync`, `wait`, `try`, `pod`, `res`, `var`,
`if`, `else`, `elif`, `switch`, `foreach`, `fn`, `return`, `break`, `continue`,
`include`, `persist`, `global`, `circuit_breaker`, `crispy`, `bash`, `bacon`. Reach one
via a regex event pattern (`t->/on_error/`) or a glob (`t->on_err*`).

## Finding the right module

Never write a module name from memory — the set changes and some documentation is stale.

```bash
podomation list-modules            # NAME / ROLE / DESCRIPTION for every module
podomation help-module timer       # constructor, events, handlers, examples
```

The `NAME` column is authoritative. **Caveat, verified:** some `help-module` EXAMPLES
blocks contain stale module names (`help-module timer` shows `timer_event->new(...)`,
which does not exist). Trust the `NAME` column and the validator over any example text.

Roles: `event-source` (emits events only), `event-handler` (callable only), `dual`
(both). A `pod` declaration requires an `event-source` or `dual` module; the right-hand
side of `=>` requires an `event-handler` or `dual` module.

Module inventory and discovery workflow: [reference/modules.md](reference/modules.md).

### `self` — always there

One module is built into the engine rather than loaded from a `.so`, so it is available with
no module path and cannot be declared as a pod. It carries state between steps, which is the
thing the DSL otherwise has no answer for.

```pod
pod t = timer->new(1000);

# facts about the event being dispatched
t->on_tick => log->write_info("[{self->event_trace_id}] tick on {self->pod_name}");

# chain store: one event chain — later bindings, pipe stages and blocks all see it
t->on_tick => self->set(key: "stage", value: "fetched");
t->on_tick where self_chain->stage == "fetched" => log->write_info("{self->chain[stage]}");

# pod store: survives to the next event, and each pod has its own
t->on_tick => self->incr(key: "ticks", scope: "pod");
t->on_tick => log->write_info("tick {self->pod[ticks]}");

# the previous handler's output, without naming its result
t->on_tick => log->write_debug("prev {self->last_handler} -> {self->last[value]}");
```

Guards need the flat `self_chain` / `self_pod` aliases: a `where` clause compares one
`name->property` pair and has no index operator. Full reference:
[reference/modules.md](reference/modules.md#the-self-namespace).

## Working examples

`data/examples/` in the podomation repo holds ~90 configs. All of them validate, and
`make check-examples` keeps it that way, so their **syntax** is a safe model to copy.

Their **handler names and argument counts are not** — `validate` never checks those (see
below), so an example can pass while calling a function that does not exist. Check any
call you copy against `help-module`:

```bash
podomation help-module ntfy
```

Good starting points: `hello.pod`, `sequential-elif.pod`, `new-constructs.pod`,
`heartbeat.yaml`, `http-api.yaml`. Patterns verified end-to-end — syntax *and* handler
signatures — are in [reference/recipes.md](reference/recipes.md); prefer those.

## Checklist before you hand DSL over

1. `podomation validate` passes.
2. Every module name came from `list-modules`.
3. Every handler function and event name was checked against `help-module` — the
   validator does not catch these.
4. Comments are `#`.
5. `if/elif/else` has no trailing `;`; every other block and statement does.
6. `podomation simulate` shows the topology you expected.
