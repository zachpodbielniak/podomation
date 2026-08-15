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

Inner `{var}` and `${ENV}` are expanded before the shell sees the command, so this
composes:

```pod
pod t = timer->new(1000);
var service = "sshd";
t->on_tick => log->write_info("state=$(systemctl is-active {service})");
```

Shell substitution is governed by config:

```yaml
shell:
  enabled: true
  executable: /bin/bash   # default
  flag: "-c"              # default
  timeout_ms: 5000        # reserved — not yet enforced
  on_error: warn          # empty | warn | fatal
```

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
| `substring("start","len")` | substring extraction |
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

### Ternary

```pod
pod t = timer->new(1000);
res r := t->on_tick => network->http_get("https://example.com/");
t->on_tick => log->write_info("{r->cached ? \"HIT\" : \"MISS\"}");
```

Truthiness: empty string, `"0"`, `"false"`, and missing values are false.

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
