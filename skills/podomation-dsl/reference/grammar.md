# Podomation DSL — complete grammar

Derived from `src/dsl/pod-dsl-lexer.c` and `src/dsl/pod-dsl-parser.c`, and verified
against `podomation validate` (1.0.0). Where this file and any other documentation
disagree, this file and the validator win.

## Lexical rules

- **Comments:** `#` to end of line. **This is the only comment form.** `//` and `/* */`
  are lexer errors (`lexer_skip_whitespace_and_comments()` handles `#` only).
- **Strings:** double quotes only. Escapes: `\"`, `\\`, `\n`, `\t`. Any other escape is
  an error. A raw newline inside a string is an error. Braces are tracked, so `{...}`
  interpolation may itself contain quotes.
- **Numbers:** integers and decimals (`1000`, `1.5`).
- **Identifiers:** `[A-Za-z0-9_]+`, lowercase `snake_case` by convention.
- **Operators:** `->` `=>` `=` `:=` `|` `==` `!=` `<` `>` `<=` `>=` `=~` `!~` `&&` `||`
  `!` `+` `%` `??` `*` `?` `:` `,` `;` `(` `)` `{` `}` `/`

### Reserved keywords

`pod` `res` `if` `else` `elif` `var` `global` `include` `persist` `where` `retry`
`on_failure` `parallel` `sync` `circuit_breaker` `foreach` `in` `switch` `case`
`default` `wait` `try` `on_error` `break` `continue` `fn` `return` `crispy` `bash`
`bacon`

`source` and `as` are **contextual** — they are ordinary identifiers except directly
after `crispy` / `bash` / `bacon`.

Keywords are valid inside path arguments (`/var/log/x`) but **cannot** be used as event
names in a binding. See "Event names" below for the workaround.

## Top-level statements

```
program := { statement }

statement := pod_decl
           | var_decl
           | binding | res_binding
           | conditional
           | retry_block | parallel_block | sync_block | sequential_block
           | foreach_block | switch_block | try_block
           | wait_stmt | include_stmt
           | func_decl | func_call
           | config_stmt
           | lang_include | lang_source
```

### Pod declaration

```
pod_decl := "pod" IDENT "=" IDENT "->" IDENT "(" arg_list ")" ";"
```

```pod
pod ticker = timer->new(2000);
pod ticker2 = timer->new(interval_ms: 2000);   # kwargs form
pod watcher = inotify->new("/var/spool/jobs");
```

Arguments are positional **or** keyword (`name: value`), not mixed. Keyword values may be
string, number, `true`, `false`, or a bare identifier (treated as a string).

### Variable declaration

```
var_decl := [ "global" ] "var" IDENT "=" STRING ";"
```

```pod
var region = "us-east";
var kernel = "$(uname -r)";
global var env_name = "${DEPLOY_ENV}";
```

The value **must be a string literal**. `var x = $("cmd");` is a lexer error — the
`$(...)` must be inside the quotes. A top-level `var` is evaluated once, when it is
first needed, and kept: its `$(...)` runs once, not per event. It reads YAML vars,
earlier vars, `{context->...}` and `${ENV}`, never an event or a result (those resolve
empty). For a per-event value, interpolate in the binding's own string, or declare
the `var` inside a block (`if`, `foreach`, a function), which runs each time.

### Bindings

```
binding := IDENT "->" event_name [ "where" cond_expr ] "=>" handler_call
           [ circuit_breaker ] [ "persist" ] { "|" handler_ref } ";"

handler_call := IDENT "->" IDENT "(" arg_list ")"
              | parallel_block | sync_block
              | ("crispy"|"c"|"bash"|"bacon") "{" raw code "}"

circuit_breaker := "circuit_breaker" "(" "threshold" ":" NUMBER
                   [ "," "reset" ":" STRING ] ")"

res_binding := "res" IDENT ":=" [ "persist" ] binding
```

Modifier order is fixed and stacks:

```pod
pod t = timer->new(1000);
res r := persist t->on_tick
    where t->mode == "live"
    => network->http_get("https://example.com/")
       circuit_breaker(threshold: 3, reset: "1m")
       persist
     | log->write_info("{pipe->status_code}");
```

`circuit_breaker` stands after the first handler and is for the whole pipe: a step
behind `|` that fails counts like the handler itself.

`persist` appears in two distinct places and means two things: after `:=` it marks the
**captured result** persistent; after the handler args it marks the **binding**
persistent. Both are optional.

A `where` takes any condition an `if` does (`&&`, `||`, `!`, parentheses) and guards every
kind of handler, inline code and inline `parallel`/`sync` blocks included; a block is
decided once, as a whole.

### Event names

```
event_name := IDENT [ glob ] [ "(" arg_list ")" ]
            | glob
            | "/" regex "/"
```

```pod
pod t = timer->new(1000);
t->on_tick        => print->string_line("exact");
t->on_*           => print->string_line("glob");
t->on_t?ck        => print->string_line("single-char glob");
t->/on_(tick|x)/  => print->string_line("regex");
```

Parameterised events canonicalise to `name(arg,arg)`:

```pod
pod srv = http->new(8080);
srv->on_get(/status) => print->string_line("status hit");
```

Because keywords cannot be identifiers, an event literally named `on_error` must be
matched by pattern:

```pod
pod chat = ai_chat->new();
chat->/on_error/ => log->write_error("ai failed");
```

### Conditions

```
cond_expr := cond_and { "||" cond_and }
cond_and  := cond_unary { "&&" cond_unary }
cond_unary:= "!" cond_unary | cond_primary
cond_primary := "(" cond_expr ")" | condition

condition := IDENT [ "->" IDENT ] cmp_op ( STRING | NUMBER )
cmp_op    := "==" | "!=" | "<" | ">" | "<=" | ">=" | "=~" | "!~"
```

The right-hand side **must** be a string or number literal — it cannot be another
result reference. `IDENT` alone (no `->prop`) resolves a bare variable from scope.

`=~` / `!~` use GLib `GRegex` (PCRE); inline flags like `(?i)` and `(?m)` work. After a
successful `=~`, capture groups populate the `rematch->` scope, cleared before every
evaluation.

## Blocks

`if/elif/else` is the **only** block with no trailing semicolon.

Blocks and conditions nest at most 128 deep, counted together: each block body, and each
`!` or `(` in a `where` or `if` condition, is one level. Deeper is a parse error,
`blocks and conditions nest more than 128 deep`, at the token where the limit was
reached.

```pod
pod t = timer->new(1000);
res r := t->on_tick => network->http_get("https://example.com/");

if r->status_code == "200" {
    t->on_tick => print->string_line("ok");
} elif r->status_code == "404" {
    t->on_tick => print->string_line("missing");
} else {
    t->on_tick => print->string_line("other");
}
```

Everything below ends with `;`.

### retry

```
retry_block := "retry" "(" NUMBER { "," ("backoff" ":" STRING | "delay" ":" NUMBER) } ")"
               "{" { statement } "}" [ "on_failure" "=>" handler_call ] ";"
```

Only `backoff` and `delay` are accepted; any other name is an error. Defaults:
`backoff: "none"`, `delay: 1000`. `retry` is a **statement**, never a handler — it can
never appear on the right of `=>`.

`on_failure` runs whenever the block gives up, resolved like any other handler call;
`{error->message}` and `{error->type}` say why. The chain then carries on with the
next statement.

A failure is retried only if the handler *returned* it. An attempt whose handler hit
`handler_timeout_seconds` is not retried: the timed-out handler is abandoned, not
stopped, and may still be acting, so a retry would repeat its side effects. The block
stops there, warns, and sets `{error}` with `type` `retry_skipped_abandoned` and a
message saying the first call may still be acting. Nor is an attempt retried that failed
because a regular expression could not be decided on the text; `type` is then
`retry_skipped_undecided`.

```pod
pod t = timer->new(1000);
retry(3, backoff: "exponential", delay: 500) {
    t->on_tick => network->http_get("https://flaky.example.com/");
} on_failure => log->write_error("gave up");
```

### parallel / sync / sequential

```pod
pod t = timer->new(1000);

parallel {
    t->on_tick => print->string_line("a");
    t->on_tick => print->string_line("b");
};

sync {
    t->on_tick => print->string_line("serialised");
};

{
    res a := t->on_tick => network->http_get("https://a.example.com/");
    t->on_tick => log->write_info("then this, in order: {a->status_code}");
};
```

A bare `{ }` block is sequential. These nest freely in any combination.

`parallel` and `sync` may also follow `=>` directly, in which case the inner statements
inherit the outer pod and event:

```pod
pod t = timer->new(1000);
t->on_tick => parallel {
    res a := network->http_get("https://a.example.com/");
    res b := network->http_get("https://b.example.com/");
};
```

### foreach

```
foreach_block := "foreach" IDENT "in" IDENT "->" IDENT
                 [ "," "separator" ":" STRING ] "{" { statement } "}" ";"
```

```pod
pod t = timer->new(1000);
res api := t->on_tick => network->http_get("https://example.com/items");

foreach item in api->items, separator: ";" {
    t->on_tick => print->string_line("item: {item}");
};
```

The collection is split from a string; `separator` defaults to `","`.

### switch

```
switch_block := "switch" IDENT "->" IDENT "{"
                { "case" STRING "{" { statement } "}" }
                [ "default" "{" { statement } "}" ] "}" ";"
```

```pod
pod t = timer->new(1000);
res r := t->on_tick => network->http_get("https://example.com/");

switch r->status_code {
    case "200" { t->on_tick => print->string_line("ok"); }
    case "404" { t->on_tick => print->string_line("missing"); }
    default    { t->on_tick => log->write_warning("unhandled"); }
};
```

Case values are string literals only. The scrutinee must be `result->property` — a bare
identifier is not accepted here.

### try / on_error

```pod
pod t = timer->new(1000);
try {
    t->on_tick => network->http_get("https://flaky.example.com/");
} on_error {
    t->on_tick => log->write_error("failed: {error}");
};
```

`on_error` is mandatory — there is no bare `try`.

`try` does not make an undecided text a decided one. Where an application holds a
message back until the rules have run (`pod_engine_dispatch_filter()`), a regular
expression or handler that could not be decided on the text fails the message even
when `on_error`, or the `on_failure` of a `retry`, has dealt with it. Any other failure
that is caught is over.

### wait

```pod
pod t = timer->new(10000);
wait "2s";
t->on_tick => print->string_line("after the pause");
```

Only the rule waits, as it does for a handler that answers later (`network`, `ai_classify`,
`ai_digest`, `nats->request()`) and for the `delay:` of a `retry`. Timers go on and their
events queue behind the rule, so a rule must be shorter than its timer's interval. At the
top level every event that gets to the `wait` waits there. Stopping or reloading the
engine ends the wait and drops the rest of the rule.

### break / continue / return

`break;` and `continue;` are valid inside `foreach`. `return;` and `return "value";` are
valid inside `fn`.

## Functions

```
func_decl := "fn" IDENT "(" [ IDENT { "," IDENT } ] ")" "{" { statement } "}" [ ";" ]
func_call := IDENT "(" [ arg { "," arg } ] ")" ";"
```

```pod
pod t = timer->new(1000);

fn notify(subject, body) {
    t->on_tick => log->write_info("{subject}: {body}");
}

notify("deploy", "finished");
```

Declare functions outside of all blocks. One declared inside a block (`if`, `switch`, the
body of another function) is there only until the event in which the block has run is over;
a later event that calls it gets the warning `function 'NAME' not declared for this event`.

## include

```
include "includes/common.pod";
```

Paths resolve relative to the current working directory of the engine process. A file is
included once per program: a second `include` of it, direct or through another file, adds
nothing, and one that includes itself is an error.

## Module configuration

```
config_stmt := IDENT "->" ("config" | "config_from_file") "(" arg_list ")" ";"
```

```
network->config_from_file("/etc/podomation/network.yaml");
```

`->config(key: value)` is validated against the module's real GObject properties, so an
unknown key is a hard error at validate time. Check names with
`podomation help-module <module>` first. What it sets reaches every pod made from the
module afterwards; a pod's own constructor arguments win. An unknown key in the YAML
`modules:` block is only a warning (`modules.NAME.KEY is ignored`), so read the log. A constructor
refuses a keyword that is not one of its own arguments: settings such as a listener's
`auth_user` go in `->config()`, not in `->new()`.

## Embedded languages

Inline handler blocks — the body is read verbatim to the matching brace:

```pod
pod t = timer->new(1000);

t->on_tick => bash {
    echo "tick at $(date +%T)"
};

t->on_tick => crispy {
    printf("tick from C\n");
};
```

`c { ... }` is an accepted alias for `crispy { ... }`. `bacon { ... }` is also supported.

A `bash { }` or `bacon { }` block runs in a process of its own: another exit code than 0 fails
the handler, so `retry`, `on_failure` and a circuit breaker see it, and it is killed after the
handler timeout (or `modules.process.timeout_seconds` when that is 0).

The closing brace is found with the block's own language's rules, so a brace inside a
quote or a comment does not count:

| Block | Hides a brace |
|---|---|
| `bash { }` | `'...'` (no escapes), `"..."` and `$'...'` (backslash escapes), `\}` outside quotes, and a `#` comment that starts a word (`$#` and `${#x}` are not comments) |
| `crispy { }`, `c { }` | `"..."`, `'c'`, `/* */`, `//` |
| `bacon { }` | the C rules, plus a `#` comment that starts a word |

So an apostrophe in a bash comment is fine:

```pod
pod t = timer->new(1000);

t->on_tick => bash {
    # don't stop on a quiet tick
    echo "tick"
};
```

A heredoc body is not special: its braces and quotes count like any others, so keep
them balanced or move the text to a file. An unterminated block is reported at the
line and column of its opening `{`.

File-level forms (top-level statements):

```
lang_include := ("crispy"|"bash"|"bacon") "include" STRING ";"
lang_source  := ("crispy"|"bash"|"bacon") "source" STRING [ "as" IDENT ]
                [ "{" { IDENT "=" STRING ";" } "}" ] ";"
```

```
crispy include "handlers.c";
bash source "scripts/monitor.sh" as sh_monitor {
    interval = "10";
};
```

Note the source config block uses `=` and `;`, not `:` and `,`. These paths are resolved
and compiled **at validate time**, so a missing file fails validation.

The documented sugar `crispy fn "name" from "file.c";` is **not implemented** — the
parser rejects it and tells you to use `crispy->run_fn(...)` instead.

## Direct handler calls

`module->handler(args);` with no event is parsed as a "direct call". It is meaningful
**only inside** an inline `=> parallel { }` or `=> sync { }` block, where it inherits the
outer pod and event. Anywhere else — top level, inside a conditional, or inside a
*standalone* `parallel { }` or `sync { }` block — it is unbound and rejected at validate
time:

```
Error: Direct handler call 'log->write_info()' at top level is not bound to an event;
direct calls are only valid inside an inline '=> parallel { }' or '=> sync { }' block
```

Always bind to an event unless you are inside an inline `=> parallel` / `=> sync` block.
