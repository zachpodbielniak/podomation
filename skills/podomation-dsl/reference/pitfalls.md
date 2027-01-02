# Podomation DSL — pitfalls and error decoder

Every entry below was reproduced against `podomation validate` 1.0.0. The error text is
verbatim, so you can match a real failure to its cause.

Several of these forms appear in older podomation documentation and in some files under
`data/examples/`. **They do not parse.** When documentation and the validator disagree,
the validator is right.

---

## Comments: only `#`

```pod-bad
pod t = timer->new(1000); /* set up the ticker */
```

```
Error: expected 'pod', 'var', 'global', 'res', 'if', 'retry', 'parallel',
'foreach', 'switch', 'wait', 'include', 'try', 'fn', or binding, got '/'
```

`//` fails the same way. `/` is the regex/path token, so the parser sees a stray
delimiter. Use `#`.

---

## `persist` goes after `:=`, not after `res`

```pod-bad
pod t = timer->new(1000);
res persist session := t->on_tick => print->string_line("x");
```

```
Error: line 2, column 5: expected identifier, got 'persist'
```

Correct:

```pod
pod t = timer->new(1000);
res session := persist t->on_tick => print->string_line("x");
```

---

## A regular expression is checked when the program is parsed

```pod-bad
pod t = timer->new(1000);
t->on_tick where event->name =~ "(x" => print->string_line("x");
```

```
Error: line 2, column 33: invalid regular expression: Error while compiling
regular expression '(x' at char 2: missing closing parenthesis
```

A valid one is given up after 50 ms on a text it cannot be decided on, and the
rule has then failed. Nested quantifiers (`([a-z]+ ?)+!`) and several `.*` in
one pattern are what gets there.

All conditions, event patterns and `regex()` filters of one event have 250 ms
together. When they are used up the rules that are left fail as well.

`regex->*`, `log->parse`, `transform->regex_extract` and `transform->filter` with
`matches` have 50 ms for each match too: the handler fails, it does not say "no
match". In none of these cases does the failure count for the pod's health or a
circuit breaker, and `retry` does not try again. `try` goes on after it, but a message
that an application holds back for the rules has still failed.

`text->csv_to_json`, `json_to_csv`, `json_to_yaml`, `yaml_to_json`, `indent` and
`repeat`, and `transform->template`, fail in the same way rather than make more than
16 MiB of a text. So do those that read JSON or YAML (`json->*`, and `parse_json`,
`write_csv` and `to_json` of `fileio`, but not `text->is_json`) on an object in which
thousands of names repeat or collide.

`journal` sets `event->undecided` to `"true"`, and `message` to nothing, for an entry
whose message is too long for `journalctl` or not text. It also passes an entry on that its `match_pattern` is not decided on, with
`event->undecided` set to `"true"`.

---

## `retry` is a statement, not a handler

```pod-bad
pod t = timer->new(1000);
t->on_tick => retry(3, backoff: "exponential") {
    t->on_tick => print->string_line("x");
} on_failure => log->write_error("failed");
```

```
Error: line 2, column 15: expected identifier, got 'retry'
```

Nothing but a handler call, `parallel`, `sync`, or an inline `crispy`/`bash`/`bacon`
block may follow `=>`. Hoist the retry:

```pod
pod t = timer->new(1000);
retry(3, backoff: "exponential") {
    t->on_tick => print->string_line("x");
} on_failure => log->write_error("failed");
```

The same applies to `on_failure` on its own — it only ever attaches to a `retry` block.

---

## Old `retry` syntax

```pod-bad
pod t = timer->new(1000);
retry 3 backoff exponential {
    t->on_tick => print->string_line("x");
};
```

```
Error: line 2, column 7: expected '(', got number
```

Parameters are parenthesised and named: `retry(3, backoff: "exponential", delay: 500)`.
Only `backoff` and `delay` are accepted.

---

## Reserved keywords as event names

```pod-bad
pod chat = ai_chat->new();
chat->on_error => log->write_error("{error}");
```

```
Error: line 2, column 7: expected identifier, got 'on_error'
```

`on_error`, `on_failure`, `default`, `case`, `in`, `where`, `wait`, `try`, `sync`,
`parallel` and the rest of the keyword list cannot be bare event names. Match them with
a pattern instead — both of these validate:

```pod
pod chat = ai_chat->new();
chat->/on_error/ => log->write_error("ai failed");
chat->on_err*    => log->write_error("ai failed");
```

---

## `$(...)` outside a string

```pod-bad
var region = $("aws configure get region");
```

```
Error: line 1, column 14: lexer error: unexpected character '$' (0x24)
```

`$` is not a token. Shell substitution lives **inside** the string literal:

```pod
var region = "$(echo us-east)";
pod t = timer->new(1000);
t->on_tick => print->string_line("{region}");
```

---

## `=` instead of `=>`

```pod-bad
pod t = timer->new(1000);
t->on_tick = print->string_line("x");
```

```
Error: line 2, column 12: expected '=>', got '='
```

`=` is only for `pod` and `var` declarations. Binding is always `=>`.

---

## Missing constructor

```pod-bad
pod agg = aggregate;
```

```
Error: line 1, column 18: expected '->', got ';'
```

Every pod needs a constructor call, even a zero-argument one: `aggregate->new()`.

---

## Dot notation

```pod-bad
pod t = timer.new(1000);
```

```
Error: line 1, column 14: expected '->', got '.'
```

Member access is `->` everywhere. `Timer.new()`, `Log.WriteInfo()` and any PascalCase
identifier are wrong on both counts.

---

## Object literals as arguments

```pod-bad
pod boot = engine->new();
boot->on_startup => db_postgres->subscribe({"channel": "new_order"});
```

```
Error: expected argument (string, number, identifier, or path), got '{'
```

Arguments are strings, numbers, identifiers, or paths. Use keyword arguments
(`handler->f(channel: "new_order")`) or pass a JSON string — check
`podomation help-module <module>` for what the handler actually takes.

---

## Mixing positional and keyword arguments

```pod-bad
pod p = receipt->new("printer.local");
pod t = timer->new(1000);
t->on_tick => p->print_text("body", title: "Report");
```

```
Error: expected ')', got ':'
```

An argument list is **either all positional or all keyword** — never both. The
parser picks a mode from the first argument and the other form is a syntax
error from there on. This applies to constructors and handler calls alike, so
`receipt->new("host", port: 9100)` fails for the same reason.

Once you want to name *any* argument, name them all — including the first:

```pod
pod p = receipt->new("printer.local");
pod t = timer->new(1000);
t->on_tick => p->print_text(text: "body", title: "Report");
```

Both pure forms are fine on their own:

```pod
pod a = receipt->new("printer.local", 9100);
pod b = receipt->new(host: "other.local", port: 9100);
```

---

## Single quotes

```pod-bad
pod t = timer->new(1000);
t->on_tick => print->string_line('x');
```

```
Error: lexer error: unexpected character ''' (0x27)
```

Only `"` opens a string.

---

## Unbalanced braces or quotes in an inline block

```pod-bad
pod t = timer->new(1000);
t->on_tick => bash {
    echo "never closed
};
```

```
Error: line 2, column 20: unterminated bash inline block (no closing '}' for this '{')
```

The position is the block's opening `{`. The body is read with the block language's own
quoting and comment rules (see grammar.md, "Embedded languages"), so the cause is an
unclosed quote or an extra `{` inside it. Before 1.1.4 a `bash` block used C's rules, so an
apostrophe in a `# don't` comment caused this too, and the position was `line 0, column 0`.

---

## Nesting deeper than 128 levels

```
Error: line 130, column 4: blocks and conditions nest more than 128 deep
```

Block bodies and `!`/`(` in conditions count together. Real files nest a handful of levels;
this is a generated or corrupted file. Before 1.1.4 the parser had no limit and a deep
enough file crashed `podomation validate` with a segmentation fault.

---

## Missing semicolon

```pod-bad
pod t = timer->new(1000)
t->on_tick => print->string_line("x");
```

```
Error: line 2, column 1: expected ';', got identifier
```

Everything ends in `;` except `if/elif/else`. Note the error points at the line *after*
the omission.

---

## Semicolon after `if`

`if/elif/else` takes no trailing semicolon. Blocks that **do** need one:
`parallel`, `sync`, bare `{ }`, `retry`, `foreach`, `switch`, `try/on_error`.

```pod
pod t = timer->new(1000);
res r := t->on_tick => network->http_get("https://example.com/");

if r->status_code == "200" {
    t->on_tick => print->string_line("ok");
}

parallel {
    t->on_tick => print->string_line("a");
};
```

---

## Unknown modules — caught at validate time

```pod-bad
pod t = notamodule->new(1000);
```

```
Error: Pod 't' references unknown source module 'notamodule'
```

```pod-bad
pod t = timer->new(1000);
t->on_tick => notahandler->do("x");
```

```
Error: Binding in pod 't' references unknown handler module 'notahandler'
```

A module used in a `pod` declaration must have role `event-source` or `dual`; on the
right of `=>` it must be `event-handler` or `dual`. `podomation list-modules` shows the
role.

---

## Unknown config property — caught at validate time

```pod-bad
network->config(timeout_seconds: 10);
```

```
Error: Module 'network' has no property 'timeout-seconds'
```

Note the underscore-to-hyphen mapping in the message: DSL `timeout_seconds` becomes
GObject property `timeout-seconds`. Get real property names from
`podomation help-module network`.

---

## What the validator will happily accept and then fail on at runtime

These all pass `validate`. Nothing will warn you:

```pod
pod t = timer->new(1000);
t->on_tick => print->no_such_function("x");
t->on_bogus_event => print->string_line("never fires");
```

- **Handler function names are not checked.** `print->no_such_function()` validates.
- **Event names are not checked.** A typo'd event silently never fires.
- **Argument count and types are not checked.** `timer->new(1000, 2000, 3000)` validates.
- **Result properties are not checked.** `{r->typo}` interpolates to an empty string and
  logs a warning at runtime.

Cross-check every function name, event name, and argument against
`podomation help-module <module>`, and confirm wiring with:

```bash
podomation simulate file.pod
podomation run file.pod --trace --trace-level scope-dump
```

---

## What passing examples do and do not prove

Every file in `data/examples/` validates, enforced by `make check-examples`. That makes
their **syntax** trustworthy to copy.

It does not make their **handler calls** trustworthy. `validate` never checks handler
function names, event names, or argument counts, so a syntactically perfect example can
call a function that does not exist or pass the wrong number of arguments. Both of those
have shipped in this repo — examples called `ntfy->publish("message")` without the
required topic, and `homeassistant->turn_on()` with an argument it does not take. They
validated clean and failed at runtime.

So: copy the shape from an example, confirm the call against the module.

```bash
podomation help-module ntfy
```

Some `.pod` examples use relative include paths (`crispy include "crispy-handler.c"`) and
must be run from `data/examples/`; each file's header comment says so.

---

## Unbound direct handler calls

A handler call with no `pod->event =>` prefix is a "direct call". It is only meaningful
inside an inline `=> parallel { }` or `=> sync { }` block, where the enclosing binding
supplies the pod and event. Anywhere else there is nothing to trigger it:

```pod-bad
log->write_info("boot");
```

```
Error: Direct handler call 'log->write_info()' at top level is not bound to an event;
direct calls are only valid inside an inline '=> parallel { }' or '=> sync { }' block
```

The same applies inside a conditional or a **standalone** `parallel { }` / `sync { }`
block — a standalone block is not attached to any event, so its inner calls are unbound
too:

```pod-bad
pod t = timer->new(1000);
parallel {
    log->write_info("a");
};
```

```pod-bad
pod t = timer->new(1000);
sync {
    log->write_info("a");
};
```

```
Error: Direct handler call 'log->write_info()' in a conditional or nested block is not
bound to an event; ...
```

The inline form is the one that works, because the outer binding supplies the event:

```pod
pod t = timer->new(1000);
t->on_tick => parallel {
    log->write_info("a");
};
```

Always bind handlers to an event unless you are inside an inline `=> parallel` /
`=> sync` block.
