# Podomation DSL — interpolation reference

Derived from `src/core/pod-interpolation.c` and verified against the validator.
Interpolation happens **inside double-quoted strings**.

## The three substitution sigils

| Syntax | Meaning | When evaluated |
|---|---|---|
| `{expr}` | scope lookup — results, variables, pipe stages, regex captures | per event dispatch |
| `${VAR}` | environment variable, via `g_getenv()` | per event dispatch (once at load in `var`) |
| `$(command)` | shell stdout, trailing newlines stripped | per event dispatch (once at load in `var`) |

```pod
pod t = timer->new(1000);
var kernel = "$(uname -r)";

t->on_tick => log->write_info("host=$(hostname -s) user=${USER} kernel={kernel}");
```

**`$(...)` and `${...}` only work inside a string literal.** A bare
`var x = $("cmd");` is a lexer error — `$` is not a token outside strings.

Inner `{var}`, `${ENV}` and nested `$(...)` are expanded before the shell sees the
command, so this composes:

```pod
pod t = timer->new(1000);
var service = "sshd";
t->on_tick => log->write_info("state=$(systemctl is-active {service})");
```

**Each inner value is exactly one literal word, whatever it holds.** A `;`, `$( )`,
backquote, quote or newline in a value is text, never code. The value goes to the shell in
an environment variable and a reference to it stands where the `{x}` was, so every context
works, bare or quoted:

| Written | The command gets |
|---|---|
| `$(cmd {x})` | one argument, spaces and all |
| `$(cmd "{x}")`, `$(cmd '{x}')`, `$(cmd $'{x}')` | the value inside that string |
| `$(cat <<EOF` ... `{x}` ... `EOF` `)` | the value in the text |

So a value with spaces is one argument, not several: to pass several, write several
`{}`. A backslash outside single quotes keeps the next character for the shell, so
`\{` and `\$` are not expanded.

Refused, with an error in strict mode and a warning and an empty string otherwise:

- `{x}` in a here-document whose word is quoted (`<<'EOF'`): the shell expands nothing
  there. Use `<<EOF`.
- `{x}` in `$(( ))`: write `{x + 1}`; for a subshell put a space after `$(`.
- a value holding something like `a[$(cmd)]` in a command that does shell arithmetic
  (`(( ))`, `[[ {n} -gt 5 ]]`, `let`, `declare -i`, a subscript) or takes a variable's name
  (`read`, `printf -v`): the shell would execute it. Numbers and ordinary text are fine.

A value given to a *second* interpreter is code there: not `$(sh -c 'echo {msg}')` but
`$(sh -c 'echo "$1"' sh {msg})`. The same goes for `eval` and `ssh host "..."`.

Shell substitution is governed by config:

```yaml
modules:
  shell:
    enabled: true
    executable: /bin/bash   # default
    flag: "-c"              # default
    timeout_ms: 5000        # 0 waits for ever
    on_error: warn          # empty | warn | fatal
```

`timeout_ms` is enforced: at the deadline the command's whole process group is killed
and the substitution fails, which `on_error` then handles. `on_error: fatal` fails a
strict interpolation (and with it the handler call); in lenient interpolation it logs a
critical and substitutes nothing. It never stops the engine — before 1.1.4 it aborted
the process.

## Scope expressions

```
{name}                  bare variable from scope
{name->prop}            property of a captured result
{name->prop[key]}       key lookup inside a dict-valued property
{pipe->field}           current pipe stage
{pipe[0]->field}        Nth pipe stage, 0-based
{pipe[-1]->field}       last pipe stage (negative indexing)
{rematch->1}            capture group from the last =~ match
{rematch->name}         named group from (?P<name>...)
{self->entity}          engine introspection, e.g. {self->event_trace_id}
{self->chain[key]}      the event-chain key/value store
{self->pod[key]}        the pod-lifespan key/value store
{self->last[field]}     the previous handler's result
{self_chain->key}       flat alias for the chain store — usable in a guard
{self_pod->key}         flat alias for the pod store — usable in a guard
```

```pod
pod t = timer->new(1000);
res r := t->on_tick => network->http_get("https://example.com/");

t->on_tick => log->write_info("type={r->headers[content-type]}");
t->on_tick => network->http_get("https://example.com/") | log->write_info("{pipe[-1]->status_code}");
```

### rematch

After a successful `=~` guard, capture groups are available. The scope is cleared before
every condition evaluation, so there are no stale values.

```pod
pod t = timer->new(1000);
res entry := t->on_tick => network->http_get("https://example.com/auth.log");

t->on_tick
    where entry->body =~ "(?P<action>Accepted|Failed) .* for (?P<user>\\w+)"
    => log->write_info("{rematch->action} for {rematch->user}");
```

Also available: `{rematch->0}` (full match), `{rematch->count}`,
`{rematch->matched}` (`"true"`/`"false"`), `{rematch[-1]->value}`.

### self

`self` is always in scope — it needs no pod, no result capture, and no module path. It is
refreshed before every binding, pipe stage and statement, so a value stored earlier in the
chain is visible to everything that follows.

```pod
pod t = timer->new(1000);

t->on_tick => log->write_info("[{self->event_trace_id}] {self->event_name} on pod {self->pod_name}");
t->on_tick => self->set(key: "stage", value: "fetched");
t->on_tick => log->write_info("stage={self->chain[stage]} after {self->elapsed_ms}ms");
```

Named entities: `event_trace_id` `event_name` `event_source` `event_seq` `pod_name` `pod_id`
`started_at` `started_unix` `elapsed_ms` `step_count` `last_handler` `last_pod` `last_event`
`last_ok` `last_duration_us` `pid` `hostname`. Nested dictionaries: `chain`, `pod`, `last`.

A `where` guard compares one `name->property` pair and has no index operator, so the nested
form cannot appear in one. Use the flat aliases there:

```pod
pod t = timer->new(1000);
t->on_tick => self->set(key: "stage", value: "fetched");
t->on_tick where self_chain->stage == "fetched" => log->write_info("ready");
```

Full detail in [modules.md](modules.md#the-self-namespace).

## Filters

Append `|filter(args)` inside the braces. Filter arguments are double-quoted, which
means escaping them inside the surrounding string:

```pod
pod t = timer->new(1000);
res r := t->on_tick => network->http_get("https://example.com/");

t->on_tick => log->write_info("{r->status_code|default(\"unknown\")}");
t->on_tick => log->write_info("{r->body|regex(\"^([a-z]+)\",\"[\\1]\")}");
```

Complete filter set — these eight are all that exist:

| Filter | Effect |
|---|---|
| `upper()` | ASCII uppercase |
| `lower()` | ASCII lowercase |
| `trim()` | strip leading/trailing whitespace |
| `length()` | character count |
| `default("x")` | `"x"` when the value is empty or missing |
| `replace("from","to")` | literal (non-regex) replacement |
| `substring("start","len")` | substring extraction, counted in characters |
| `regex("pat")` | first match (extraction) |
| `regex("pat","rep")` | regex substitution |

An unknown filter name logs a warning and returns the value unchanged — it does not
fail validation. Spell them correctly.

## Operators inside `{ }`

### Null coalescing

```pod
pod t = timer->new(1000);
res r := t->on_tick => network->http_get("https://example.com/");
t->on_tick => log->write_info("{r->etag ?? \"none\"}");
```

The spaces around `??` are **required** — the parser looks for the literal `" ?? "`.
The left side may be a variable or a property; the fallback a quoted literal, a
reference, or another `??`: `{r->nickname ?? r->username ?? \"anonymous\"}`.

### Ternary

```pod
pod t = timer->new(1000);
res r := t->on_tick => network->http_get("https://example.com/");
t->on_tick => log->write_info("{r->cached ? \"HIT\" : \"MISS\"}");
```

Truthiness: empty string, `"0"`, `"false"`, and missing values are false. The condition
may also be one comparison with spaces round the operator — `==`, `!=`, `>=`, `<=`, `>`,
`<` — numeric when both sides are numbers: `{r->count > 0 ? \"some\" : \"none\"}`. A `:` or
`?` inside a quoted branch belongs to the branch. (Before 1.2.2 a property in a condition
or left of `??` was never resolved.)

### Inline math

`+ - * / %` on numeric values:

```pod
pod t = timer->new(1000);
res r := t->on_tick => network->http_get("https://example.com/");
t->on_tick => log->write_info("kb={r->bytes / 1024}");
```

## Value coercion

Results are `GVariant`. Interpolation stringifies: integers and doubles print plainly,
booleans become `"true"` / `"false"`, and anything else falls back to
`g_variant_print()`.

Comparisons in `where` and `if` are **string comparisons** against a literal, which is
why numeric-looking guards are quoted:

```pod
pod t = timer->new(1000);
res r := t->on_tick => network->http_get("https://example.com/");
t->on_tick where r->status_code == "200" => log->write_info("ok");
```

## Failure behaviour

A `{name}` that is not in scope logs a warning and interpolates to an empty string — it
does **not** abort the binding and is **not** caught by `validate`. If output comes out
blank, the name is wrong or the result was never captured; confirm the property names
with `podomation help-module <module>` and re-check with `--trace`:

```bash
podomation run file.pod --trace --trace-level scope-dump
```
