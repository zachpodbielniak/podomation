# DSL Language Reference

The POD DSL is a lightweight declarative language for wiring event sources to event handlers. It lives in the `pods:` section of a YAML config file (as a block scalar) or can be appended programmatically from C.

## Overview

A POD DSL program consists of **pod declarations**, **event bindings**, **variable declarations**, **conditionals** (with if/elif/else chains and logical operators), **sequential blocks**, **parallel blocks**, **functions**, and **loop control** statements. A pod declaration creates a named instance of an event source module. Event bindings attach handler modules to specific events emitted by that source. Conditionals branch the dispatch logic based on captured handler results, with support for compound conditions using `&&`, `||`, and `!`. Sequential and parallel blocks control execution ordering. Functions (`fn`) enable reusable logic, and string interpolation supports inline math, pipe filters, ternary expressions, and null-coalescing.

```
# Declare a timer that fires every 2 seconds
pod ticker = timer->new(2000);

# When it ticks, print a message
ticker->on_tick => print->string_line("tick!");
```

The engine parses this DSL at startup, resolves module references against loaded modules, creates `PodPod` and `PodBinding` objects, and connects signals so that when the source fires an event, the bound handler is invoked.

## Grammar

### Formal Specification

```
program       = { statement } EOF
statement     = pod_decl | res_binding | binding | conditional | var_decl
                | include_stmt | retry_stmt | parallel_stmt | sequential_stmt
                | foreach_stmt | switch_stmt | wait_stmt | try_stmt
                | fn_decl | return_stmt | break_stmt | continue_stmt | fn_call
include_stmt  = "include" STRING ";"
pod_decl      = "pod" IDENTIFIER "=" MODULE_NAME "->" FUNC_NAME "(" arg_list ")" ";"
var_decl      = [ "global" ] "var" IDENTIFIER "=" STRING ";"
res_binding   = "res" [ "persist" ] IDENTIFIER ":=" IDENTIFIER "->" EVENT_NAME
                [ where_clause ] "=>" handler_ref [ circuit_breaker ] { "|" handler_ref } ";"
binding       = IDENTIFIER "->" EVENT_NAME [ where_clause ] "=>" handler_ref [ circuit_breaker ] { "|" handler_ref } ";"
retry_stmt    = IDENTIFIER "->" EVENT_NAME "=>" "retry" "(" NUMBER [ "," "backoff" ":" STRING ] ")"
                "{" { statement } "}" [ "on_failure" "=>" handler_ref ";" ]
parallel_stmt = IDENTIFIER "->" EVENT_NAME "=>" "parallel" "{" { statement } "}" ";"
sequential_stmt = "{" { statement } "}" ";"
foreach_stmt  = "foreach" IDENTIFIER "in" IDENTIFIER "->" IDENTIFIER
                [ "," "separator" ":" STRING ] "{" { statement } "}" ";"
switch_stmt   = "switch" IDENTIFIER "->" IDENTIFIER "{" { case_clause } [ default_clause ] "}" ";"
case_clause   = "case" STRING "{" { statement } "}"
default_clause = "default" "{" { statement } "}"
wait_stmt     = "wait" STRING ";"
try_stmt      = "try" "{" { statement } "}" "on_error" "{" { statement } "}" ";"
fn_decl       = "fn" IDENTIFIER "(" [ param_list ] ")" "{" { statement } "}" ";"
param_list    = IDENTIFIER { "," IDENTIFIER }
return_stmt   = "return" [ STRING ] ";"
break_stmt    = "break" ";"
continue_stmt = "continue" ";"
fn_call       = IDENTIFIER "(" arg_list ")" ";"
handler_ref   = MODULE_NAME "->" FUNC_NAME "(" arg_list ")"
where_clause  = "where" condition
circuit_breaker = "circuit_breaker" "(" "threshold" ":" NUMBER "," "reset" ":" STRING ")"
conditional   = "if" condition "{" { statement } "}"
                { "elif" condition "{" { statement } "}" }
                [ "else" "{" { statement } "}" ]
condition     = or_expr
or_expr       = and_expr { "||" and_expr }
and_expr      = not_expr { "&&" not_expr }
not_expr      = [ "!" ] comparison
comparison    = IDENTIFIER "->" IDENTIFIER compare_op value
              | "(" condition ")"
compare_op    = "==" | "!=" | "<" | ">" | "<=" | ">=" | "=~" | "!~"
value         = STRING | NUMBER
EVENT_NAME    = IDENTIFIER [ "(" arg_list ")" ]
arg_list      = [ arg { "," arg } ]
arg           = STRING | NUMBER | IDENTIFIER | PATH
PATH          = "/" { IDENTIFIER | NUMBER | "." | "-" | "/" }
MODULE_NAME   = IDENTIFIER
FUNC_NAME     = IDENTIFIER
```

### Human-Readable Summary

| Construct | Syntax | Example |
|-----------|--------|---------|
| Pod declaration | `pod name = module->constructor(args);` | `pod t = timer->new(1000);` |
| Variable | `var name = "value";` | `var host = "example.com";` |
| Global variable | `global var name = "value";` | `global var api_key = "secret";` |
| Event binding | `name->event => module->handler(args);` | `t->on_tick => print->string_line("hi");` |
| Result capture | `res name := pod->event => module->handler(args);` | `res r := t->on_tick => network->http_get("url");` |
| Persistent result | `res persist name := ...` | `res persist sess := startup->on_startup => ...;` |
| Where clause | `pod->event where result->prop op value => ...` | `t->on_tick where r->code != "200" => ...;` |
| Pipe chain | `=> handler1() \| handler2("{pipe->x}");` | `=> fetch->get("url") \| log->write("{pipe->body}");` |
| Circuit breaker | `=> handler() circuit_breaker(...);` | `=> net->fetch("url") circuit_breaker(threshold: 5, reset: "30s");` |
| Retry block | `=> retry(N, backoff: "strategy") { ... }` | see Retry Block section |
| Parallel block | `=> parallel { ... };` | see Parallel Block section |
| Include | `include "path";` | `include "common.pod";` |
| Conditional | `if result->prop op value { ... }` | `if r->status_code == "200" { ... }` |
| Conditional with elif | `if ... { } elif ... { } else { }` | see Conditionals section |
| Sequential block | `{ stmt; stmt; };` | see Sequential Block section |
| Foreach loop | `foreach item in source->prop { ... };` | see Foreach section |
| Switch/case | `switch source->prop { case "val" { ... } };` | see Switch section |
| Wait | `wait "duration";` | `wait "5s";` |
| Try/on_error | `try { ... } on_error { ... };` | see Try/On_Error section |
| Logical AND | `cond1 && cond2` | `if r->ok == "true" && r->code == "200" { ... }` |
| Logical OR | `cond1 \|\| cond2` | `if r->code == "500" \|\| r->code == "503" { ... }` |
| Logical NOT | `!cond` | `if !r->active == "true" { ... }` |
| Inline math | `{expr + expr}` | `var total = "{count + 1}";` |
| Interpolation filter | `{expr \| filter()}` | `"{name \| upper()}"`, `"{val \| default("N/A")}"` |
| Ternary | `{cond ? true_val : false_val}` | `var label = "{status ? status : "unknown"}";` |
| Null coalescing | `{expr ?? fallback}` | `var name = "{user ?? "anonymous"}";` |
| Loop break | `break;` | see Loop Control section |
| Loop continue | `continue;` | see Loop Control section |
| Function declaration | `fn name(params) { ... };` | see Functions section |
| Function call | `name(args);` | `notify("alerts", "msg");` |
| Return | `return "value";` | see Functions section |
| Comment | `# text` | `# This is a comment` |
| Arguments | comma-separated, inside `()` | `(1000, "hello", /path/to/file)` |

## Pod Declarations

A pod declaration creates a named automation unit backed by an event source module.

```
pod <name> = <module>-><constructor>(<args>);
```

- `pod` is a keyword (case-sensitive, lowercase)
- `<name>` is a unique identifier for this pod instance
- `<module>` is the registered name of an event source module
- `<constructor>` is the factory function on that module
- `<args>` is a comma-separated list of arguments

### Examples

```
# Timer firing every 1 second (argument: interval in milliseconds)
pod fast_timer = timer->new(1000);

# Timer firing every 30 seconds
pod slow_timer = timer->new(30000);

# Cron job running at midnight daily
pod midnight = cron->new("0 0 * * *");

# Cron job running every 5 minutes
pod frequent = cron->new("*/5 * * * *");

# File watcher on a specific path
pod logwatch = inotify->new("/var/log/syslog");

# HTTP server on port 8080
pod api = http->new(8080);

# Public IP monitor
pod ipcheck = public_ip->new();

# GPIO pin 17 event source
pod button = gpio->new(17);
```

## Variables

Variable declarations create named constants that can be interpolated into handler arguments using `{varname}` syntax (no `->` separator, distinguishing them from result captures like `{name->prop}`).

```
var <name> = "<value>";
global var <name> = "<value>";
```

- `var` is a keyword (case-sensitive, lowercase)
- `global` is an optional modifier that marks the variable as global scope
- `<name>` is an identifier for the variable
- `<value>` is a string literal

### Scoping

Variables have two scope levels:

- **Global variables** (`global var`) — accessible everywhere, lowest priority among DSL vars
- **Program-wide variables** (`var`) — accessible everywhere, higher priority than globals

Per-pod scoping is available via YAML config (see below). The resolution order from lowest to highest priority is:

1. YAML global variables
2. DSL global variables (`global var`)
3. YAML pod-scoped variables
4. DSL program-wide variables (`var`)
5. Event data (`{event->field}`)
6. Handler results (`{result->prop}`)

### DSL Syntax

```
# Global variable — shared baseline
global var api_host = "https://api.example.com";
global var alert_email = "ops@example.com";

# Program-wide variable — overrides globals
var timeout = "5000";
var greeting = "hello world";
```

### YAML Config

Variables can also be declared in the YAML config file under the `variables` section:

```yaml
variables:
  global:
    api_host: "https://api.example.com"
    alert_email: "ops@example.com"
  pods:
    my_timer:
      interval: "5000"
    healthcheck:
      timeout: "30000"
```

YAML global variables have the lowest priority. YAML pod-scoped variables override globals but are overridden by DSL variables.

### Interpolation

Use `{varname}` (no `->`) in handler arguments to reference a variable:

```
global var host = "https://example.com";
var path = "/api/v1/health";

pod checker = timer->new(30000);
checker->on_tick => network->http_get("{host}{path}");
checker->on_tick => log->write_info("checking {host}{path}");
```

Variables can be mixed with result captures and environment variables:

```
global var base_url = "${API_BASE_URL}";
var endpoint = "/health";

pod mon = timer->new(60000);
res r := mon->on_tick => network->http_get("{base_url}{endpoint}");
mon->on_tick => log->write_info("url={base_url}{endpoint} status={r->status_code}");
```

## Event Bindings

An event binding connects a specific event from a pod to a handler module function.

```
<pod_name>-><event_name> => <module>-><handler>(<args>);
```

- `<pod_name>` must reference a previously declared pod
- `<event_name>` is the event name emitted by the source module (snake_case)
- `<module>` is the registered name of a handler module
- `<handler>` is the handler function name
- `<args>` is a comma-separated list of handler arguments

### Examples

```
# Print a string when timer ticks
timer1->on_tick => print->string_line("heartbeat");

# Log a warning when a file is modified
logwatch->on_modify => log->write_warning("config file changed");

# Send an email when IP changes
ipcheck->on_different => email->send("alerts@example.com", "admin@example.com", "IP changed", "Check the server");

# Execute a shell command on cron schedule
midnight->on_schedule => system->execute("systemctl restart myservice");

# Fire an HTTP GET when timer ticks
healthcheck->on_tick => network->http_get("http://localhost:8080/health");

# Post event data to a webhook
watcher->on_create => webhook->post("https://hooks.example.com/notify");
```

### Parameterized Events

Some modules (notably HTTP) support event names with parameters. Parameters are enclosed in parentheses after the event name, using the same syntax as handler arguments:

```
# Match GET requests to /api/v1
api->on_get("/api/v1") => http->serve_text("hello from v1");

# Match POST requests to /api/submit
api->on_post("/api/submit") => process->execute("handle-submission");

# Match DELETE requests to /api/users
api->on_delete("/api/users") => log->write_warning("user deletion attempted");
```

Parameters can be strings, numbers, paths, or identifiers:

```
api->on_get("/api/v2.1/users") => http->serve_text("user list");
api->on_get("/static/css/main.css") => http->serve_file("/var/www/css/main.css");
```

Events without parameters remain as bare identifiers — no parentheses needed:

```
ticker->on_tick => print->string_line("tick!");
```

## Comments

Line comments start with `#`. Everything from `#` to the end of the line is ignored.

```
# This is a comment
pod timer1 = timer->new(1000);  # Inline comments work too
```

## String Quoting Rules

String literals are enclosed in double quotes. The following escape sequences are supported:

| Escape | Meaning |
|--------|---------|
| `\"` | Literal double quote |
| `\\` | Literal backslash |
| `\n` | Newline |
| `\t` | Tab |

```
pod t = timer->new(1000);
t->on_tick => print->string_line("Hello, \"world\"!\nSecond line.");
```

## Argument Types

Arguments inside `()` can be:

| Type | Syntax | Examples |
|------|--------|---------|
| String | `"text"` | `"hello"`, `"/var/log"`, `"smtp.gmail.com"` |
| Number | digits, optional decimal | `1000`, `8080`, `3.14` |
| Identifier | alphanumeric, no quotes | `myvar`, `TRUE`, `info` |
| Path | starts with `/` | `/var/log/syslog`, `/api/v1/users` |

Numbers are passed as strings to the module constructor, which parses them. The DSL does not distinguish integers from floats at the syntax level.

## Multiple Bindings Per Pod

A single pod can have multiple event bindings:

```
pod watcher = inotify->new("/etc/nginx");
watcher->on_modify => log->write_info("nginx config modified");
watcher->on_modify => system->execute("nginx -t");
watcher->on_create => log->write_info("new file created in nginx dir");
watcher->on_delete => log->write_warning("file deleted from nginx dir");
```

## Multiple Pods Per Config

A config can declare any number of pods:

```
# Timer pods
pod fast = timer->new(1000);
pod slow = timer->new(60000);

# File watchers
pod config_watch = inotify->new("/etc/myapp/config.yaml");
pod data_watch   = inotify->new("/var/data");

# HTTP server
pod web = http->new(8080);

# Bindings
fast->on_tick           => print->string_line("fast tick");
slow->on_tick           => network->http_get("http://localhost:8080/health");
config_watch->on_modify => system->execute("systemctl reload myapp");
data_watch->on_create   => webhook->post("https://hooks.example.com/new-data");
web->on_get("/status")  => http->serve_text("OK");
```

## Result Capture

The `res` keyword captures a handler's return value into a named variable for
use in subsequent bindings. Results are scoped to the current event dispatch
(i.e., all bindings for one pod processing a single event firing).

```
res <name> := <pod>-><event> => <module>-><handler>(<args>);
```

- `res` is a keyword (case-sensitive, lowercase)
- `<name>` is the result variable name (unique within the pod's bindings)
- `:=` is the assignment operator
- The rest follows normal binding syntax

### String Interpolation

Captured results can be interpolated into string arguments using `{name->property}` syntax:

```
res r := healthcheck->on_tick => network->http_get("https://example.com/health");
healthcheck->on_tick => log->write_info("status: {r->status_code}, body: {r->message_body}");
```

For nested dictionaries (like HTTP response headers), use bracket notation:

```
healthcheck->on_tick => log->write_info("type: {r->response_header[Content-Type]}");
```

### Environment Variable Interpolation

Environment variables can be referenced using `${VAR_NAME}` syntax:

```
pod ticker = timer->new(5000);
ticker->on_tick => network->http_get("${API_BASE_URL}/health");
ticker->on_tick => email->send("${ALERT_FROM}", "${ALERT_TO}", "tick", "heartbeat");
```

This is useful for injecting secrets (API keys, credentials) or environment-specific
configuration (hostnames, ports) without hardcoding them in the DSL.

- `${VAR_NAME}` resolves to the value of the environment variable at runtime
- In non-strict mode: missing variables produce a warning and resolve to empty string
- In strict mode: missing variables abort the binding chain with an error
- A literal `$` not followed by `{` is treated as a regular character
- `${` without a closing `}` is treated literally (same as unclosed `{`)

Environment variables and result variables can be mixed in the same string:

```
res r := healthcheck->on_tick => network->http_get("${API_BASE_URL}/health");
healthcheck->on_tick => log->write_info("host=${API_BASE_URL} status={r->status_code}");
```

### Strict Interpolation Mode

By default, unknown `{result->property}` references and missing `${VAR}` environment variables silently resolve to an empty string. Enable strict mode in the engine config to abort the binding chain instead:

```yaml
engine:
  interpolation_strict: true
```

In strict mode, a reference to an undefined result variable, a missing property, or an unset environment variable produces an error and stops processing the remaining bindings for that event.

### Interpolation Rules

- Expressions are resolved at runtime, not parse time
- `{varname}` (no `->`) resolves DSL/YAML variables from the scope
- `{name->property}` resolves result variables captured with `res`
- `{name->property[key]}` indexes into nested dicts within a result
- `{pipe->property}` resolves to the previous pipe stage result (in pipe chains)
- `{pipe[N]->property}` resolves to the Nth pipe stage result (0-indexed)
- `{pipe[-N]->property}` resolves to the Nth-from-last pipe stage (e.g. `pipe[-1]` = previous)
- `${VAR_NAME}` resolves environment variables via the process environment
- `{expr + expr}` evaluates inline math (see [Inline Math](#inline-math))
- `{expr | filter()}` applies a pipe filter (see [String Interpolation Filters](#string-interpolation-filters))
- `{cond ? true_val : false_val}` evaluates a ternary expression (see [Ternary and Null-Coalescing Operators](#ternary-and-null-coalescing-operators))
- `{expr ?? fallback}` evaluates a null-coalescing expression (see [Ternary and Null-Coalescing Operators](#ternary-and-null-coalescing-operators))
- A bare `$` not followed by `{` is treated literally
- In non-strict mode: missing variables, result names, properties, or env vars produce a warning and resolve to empty string
- In strict mode: missing references abort the current binding chain with an error
- Unclosed braces (`{` or `${`) are treated literally
- If a string contains no `{` or `$` characters, interpolation is skipped entirely (fast path)

**Evaluation order within `{ }`:** The interpolation engine evaluates expressions in this order: (1) null-coalescing `??`, (2) ternary `? :`, (3) inline math `+ - * / %`, (4) variable/result lookup with optional `->` and `[key]`, (5) pipe filters `| filter()`. Each stage is tried only if the previous one did not match.

### Result Capture Example

```
pod healthcheck = timer->new(30000);

# Capture the HTTP response
res tick_result := healthcheck->on_tick => network->http_get("https://example.com/health");

# Use captured values in subsequent handler args
healthcheck->on_tick => log->write_info("health: {tick_result->status_code} {tick_result->message_body}");
healthcheck->on_tick => print->string_line("Content-Type: {tick_result->response_header[Content-Type]}");
```

For a complete list of what each module returns, see [Result Schemas](result-schemas.md).

## Conditionals

Conditionals let bindings branch based on the value of a captured result property. The condition is evaluated at runtime when the event fires; no new `GObject` types or runtime overhead is added when conditionals are not used.

```
if <condition> {
    <statement>;
    ...
} elif <condition> {
    <statement>;
    ...
} else {
    <statement>;
    ...
}
```

A condition is either a simple comparison or a compound expression using logical operators (see [Logical Operators](#logical-operators) below):

```
# Simple comparison
if result->prop op value { ... }

# Compound conditions
if result->status == "ok" && result->count > 0 { ... }
if result->code == "500" || result->code == "503" { ... }
if !result->active == "true" { ... }
```

- `if`, `elif`, and `else` are keywords (case-sensitive, lowercase)
- `<result_name>` must reference a previously captured `res` variable in scope
- `<property>` is the property name to extract from the result
- `<op>` is a comparison operator (see table below)
- `<value>` is a string literal or number to compare against
- The `elif` and `else` blocks are optional
- Multiple `elif` branches are supported (evaluated in order, first match wins)
- Conditionals can nest inside other conditionals, sequential blocks, and parallel blocks
- Inside a conditional block, any statement is valid: bindings, result captures, nested conditionals, sequential blocks, parallel blocks, etc.
- Braces `{ }` are required — there is no single-line shorthand

### Comparison Operators

| Operator | Meaning |
|----------|---------|
| `==` | Equal |
| `!=` | Not equal |
| `<` | Less than |
| `>` | Greater than |
| `<=` | Less than or equal |
| `>=` | Greater than or equal |
| `=~` | Regex match |
| `!~` | Negated regex match |

For ordered comparisons (`<`, `>`, `<=`, `>=`), both sides are parsed as floating-point numbers. For equality (`==`, `!=`), comparison is string-based first; if both sides parse as numbers, numeric comparison is used as a fallback. For regex operators (`=~`, `!~`), the right-hand side is a PCRE pattern matched against the left-hand side.

### Logical Operators

Conditions can be combined using logical operators to form compound expressions:

| Operator | Meaning | Precedence |
|----------|---------|------------|
| `!` | Logical NOT (unary prefix) | Highest (1) |
| `&&` | Logical AND | Middle (2) |
| `\|\|` | Logical OR | Lowest (3) |

**Precedence:** NOT (`!`) binds tightest, then AND (`&&`), then OR (`||`). Use parentheses to override precedence when needed.

**Short-circuit evaluation:** `&&` stops evaluating if the left side is false (the right side is never evaluated). `||` stops evaluating if the left side is true. This means side effects in the right-hand operand may not execute.

**Parentheses** group sub-expressions to override default precedence:

```
# Without parens: !a || b means (!a) || b
if !result->active == "true" || result->expired == "true" {
    ...
}

# With parens: negate the entire OR
if !(result->status == "ok" || result->status == "pending") {
    ...
}
```

**Logical operator examples:**

```
# AND — both conditions must be true
if result->status == "ok" && result->count > 0 {
    t->on_tick => log->write_info("healthy with {result->count} items");
}

# OR — either condition suffices
if result->code == "500" || result->code == "503" {
    t->on_tick => log->write_error("server error: {result->code}");
}

# NOT — invert a condition
if !result->enabled == "true" {
    t->on_tick => log->write_warning("feature is disabled");
}

# Compound — AND + OR with parens
if (result->status == "error" || result->status == "timeout") && result->retries > 3 {
    t->on_tick => email->send("ops@example.com", "admin@example.com", "Alert", "Gave up after {result->retries} retries");
}

# Compound in elif chain
if result->code == "200" && result->latency < 100 {
    t->on_tick => log->write_info("fast and healthy");
} elif result->code == "200" && result->latency >= 100 {
    t->on_tick => log->write_warning("healthy but slow: {result->latency}ms");
} else {
    t->on_tick => log->write_error("unhealthy: {result->code}");
}
```

Logical operators also work in `where` clauses (see [Where Clause](#where-clause-event-guards)):

```
t->on_tick where r->status == "ok" && r->count > 0 => log->write_info("good");
```

### Conditional Examples

**Simple if (no else):**
```
pod checker = timer->new(60000);
res health := checker->on_tick => network->http_get("https://example.com/health");
if health->status_code != "200" {
    checker->on_tick => email->send("alerts@example.com", "ops@example.com", "Down", "Status: {health->status_code}");
}
```

**If/else branch:**
```
pod hourly = cron->new("0 * * * *");
res job := hourly->on_schedule => process->execute_and_capture("/usr/local/bin/hourly-job.sh");
if job->exit_code == "0" {
    hourly->on_schedule => log->write_info("job OK: {job->stdout}");
} else {
    hourly->on_schedule => log->write_warning("job FAILED exit={job->exit_code}: {job->stderr}");
}
```

**Elif chain — route by HTTP status code:**
```
pod checker = timer->new(60000);
res r := checker->on_tick => network->http_get("https://example.com/health");
if r->status_code == "200" {
    checker->on_tick => log->write_info("healthy");
} elif r->status_code == "503" {
    checker->on_tick => log->write_warning("service unavailable");
} elif r->status_code == "500" {
    checker->on_tick => log->write_error("internal server error");
} else {
    checker->on_tick => log->write_warning("unexpected: {r->status_code}");
}
```

**Nested conditional — check alert delivery after send:**
```
var ping_url = "https://example.com/ping";
global var alert_from = "alerts@example.com";
global var alert_to = "pager@example.com";

pod monitor = timer->new(30000);
res ping := monitor->on_tick => network->http_get("{ping_url}");
if ping->status_code != "200" {
    res alert := monitor->on_tick => email->send("{alert_from}", "{alert_to}", "DOWN", "status={ping->status_code}");
    if alert->success == "true" {
        monitor->on_tick => log->write_warning("DOWN, alert sent to {alert_to}");
    } else {
        monitor->on_tick => log->write_error("DOWN and alert FAILED: {alert->error}");
    }
}
```

## Sequential Block

A sequential block groups statements to execute in order, with each statement completing before the next begins. This is useful for multi-step workflows where ordering matters.

```
{
    <statement>;
    <statement>;
    ...
};
```

- Bare `{ }` (without a preceding `parallel` keyword) creates a sequential block
- Statements inside execute one after another
- A trailing `;` is required after the closing `}`
- Sequential blocks can contain any statement type: bindings, result captures, conditionals, parallel blocks, wait statements, retry blocks, etc.
- Sequential blocks can be nested inside parallel blocks, conditionals, and other sequential blocks
- Empty sequential blocks (`{ };`) are valid

### Sequential Block Examples

**Ordered multi-step workflow:**
```
pod t = timer->new(30000);
{
    res auth := t->on_tick => network->http_post("https://api.example.com/login", "{}");
    res data := t->on_tick => network->http_get("https://api.example.com/data");
    t->on_tick => print->string_line("Fetched data: {data->body}");
};
```

**Sequential then parallel (authenticate first, then fan out):**
```
{
    res token := t->on_tick => network->http_post("https://api.example.com/auth", "{}");
    parallel {
        t->on_tick => network->http_get("https://api.example.com/users");
        t->on_tick => network->http_get("https://api.example.com/orders");
    };
    t->on_tick => log->write_info("All done.");
};
```

**Parallel with sequential branches (independent ordered workflows):**
```
parallel {
    {
        res a := t->on_tick => network->http_get("https://service-a/status");
        if a->status_code != "200" {
            t->on_tick => log->write_error("Service A down");
        }
    };
    {
        res b := t->on_tick => network->http_get("https://service-b/status");
        if b->status_code != "200" {
            t->on_tick => log->write_error("Service B down");
        }
    };
};
```

## Include Directive

The `include` directive allows splitting DSL programs across multiple files. It is processed at parse time as text substitution before the main parser runs.

```
include "path/to/file.pod";
```

- Paths are resolved relative to the directory of the config file
- Absolute paths are also supported
- Includes can be nested (up to 32 levels deep)
- Circular includes are detected and produce an error
- Missing files produce an error

### Example

**main config (config.yaml):**
```yaml
pods: |
  include "common-handlers.pod";

  pod api = http->new(8080);
  api->on_get("/status") => http->serve_text("ok");
```

**common-handlers.pod:**
```
pod heartbeat = timer->new(5000);
heartbeat->on_tick => print->string_line("alive");
```

## Where Clause (Event Guards)

The `where` clause filters event dispatch based on a condition. When present, the binding only fires if the condition evaluates to true.

```
<pod>-><event> where <condition> => <module>-><handler>(<args>);
```

- The condition is evaluated at runtime before handler dispatch
- Uses the same comparison operators as conditionals (`==`, `!=`, `<`, `>`, `<=`, `>=`, `=~`, `!~`)
- Supports compound conditions with logical operators (`&&`, `||`, `!`) — same rules as conditionals
- Can be combined with result capture (`res`)

### Examples

```
# Only handle events from GitHub
api->on_post("/webhook") where event->source == "github" => webhook->post("https://ci.example.com/trigger");

# Only log warnings for non-200 status codes
res r := healthcheck->on_tick => network->http_get("https://example.com/health");
healthcheck->on_tick where r->status_code != "200" => log->write_warning("unhealthy: {r->status_code}");

# Compound where clause with AND
healthcheck->on_tick where r->status_code != "200" && r->status_code != "301"
    => log->write_error("unexpected status: {r->status_code}");

# Compound where clause with OR
watcher->on_modify where event->path =~ "\.conf$" || event->path =~ "\.yaml$"
    => system->execute("systemctl reload myapp");
```

## Persistent Results

The `persist` keyword on a `res` binding makes the captured result survive across event dispatches. Without `persist`, results are scoped to a single event firing.

```
res persist <name> := <pod>-><event> => <module>-><handler>(<args>);
```

### Example

```
res persist session := startup->on_startup => ai_claude_code->complete("initialize");

# Later ticks can reference the session result
ticker->on_tick => ai_claude_code->chat("{session->session_id}: new tick");
```

## Circuit Breaker

The `circuit_breaker` modifier protects a binding from cascading failures using a three-state state machine (CLOSED -> OPEN -> HALF_OPEN).

```
<pod>-><event> => <module>-><handler>(<args>) circuit_breaker(threshold: <N>, reset: "<duration>");
```

- `threshold`: number of consecutive failures before the circuit opens
- `reset`: duration string (e.g. `"30s"`, `"5m"`, `"100ms"`) before OPEN transitions to HALF_OPEN
- When OPEN, handler dispatch is skipped entirely
- In HALF_OPEN, one request is allowed through -- success closes the circuit, failure re-opens it

### Example

```
pod checker = timer->new(5000);
checker->on_tick => network->http_get("https://flaky.example.com/data") circuit_breaker(threshold: 5, reset: "30s");
```

## Pipe Operator

The pipe operator (`|`) chains handler outputs into subsequent handler inputs, creating a data pipeline. Each handler's result becomes available to the next handler via `{pipe->field}` interpolation.

```
<pod>-><event> => <handler1>(<args>) | <handler2>(<args>) | <handler3>(<args>);
```

- Handlers execute sequentially left to right
- Each handler's result is stored as `pipe` in the interpolation scope, overwriting the previous
- Indexed access is available via `{pipe[N]->field}` where N is the zero-based stage index (0 = primary handler)
- `{pipe->field}` always resolves to the most recent pipe stage's result
- `{event->field}` always references the original event data, unaffected by piping
- Regular result capture (`res name :=`) works with pipes -- captures the primary handler's result
- If any stage fails, the pipe chain stops and the binding reports failure

### Pipe Scope

| Reference | Resolves To |
|-----------|-------------|
| `{pipe->field}` | Previous stage result (same as `pipe[-1]`) |
| `{pipe[0]->field}` | Primary handler result (stage 0) |
| `{pipe[1]->field}` | First pipe stage result (stage 1) |
| `{pipe[N]->field}` | Nth pipe stage result (0-indexed) |
| `{pipe[-1]->field}` | Previous stage result (same as `pipe`) |
| `{pipe[-2]->field}` | Two stages back |
| `{pipe[-N]->field}` | Nth stage from the end |
| `{event->field}` | Original event data (unchanged) |

### Examples

**Simple two-stage pipe:**
```
pod api = http->new(8080);
api->on_post("/webhook") => transform->json_extract("{event->body}") | log->write("{pipe->data}");
```

**Multi-stage data pipeline:**
```
pod fetcher = timer->new(60000);
fetcher->on_tick => network->http_get("https://api.example.com/data")
    | transform->json_extract("{pipe->message_body}")
    | db->insert("{pipe->data}", "metrics")
    | log->write("stored record {pipe->id}");
```

**Using indexed pipe access:**
```
pod monitor = timer->new(30000);
monitor->on_tick => network->http_get("https://example.com/health")
    | transform->json_extract("{pipe->message_body}")
    | log->write("raw status: {pipe[0]->status_code}, parsed: {pipe[1]->data}");
```

**Pipe with result capture:**
```
pod webhook = http->new(8080);
res raw := webhook->on_post("/ingest") => transform->json_extract("{event->body}")
    | db->insert("{pipe->data}", "events")
    | log->write("ingested from {event->source}: {pipe->id}");
```

**Pipe with where clause:**
```
pod api = http->new(8080);
api->on_post("/hook") where event->source == "github"
    => transform->json_extract("{event->body}")
    | webhook->post("https://ci.example.com/trigger");
```

**Pipe with circuit breaker on primary handler:**
```
pod fetcher = timer->new(5000);
fetcher->on_tick => network->http_get("https://flaky.example.com/data")
    circuit_breaker(threshold: 5, reset: "30s")
    | transform->json_extract("{pipe->message_body}")
    | log->write("fetched: {pipe->data}");
```

**Pipe with persist:**
```
pod startup = timer->new(0);
res persist config := startup->on_tick => network->http_get("https://config.example.com/settings")
    | transform->json_extract("{pipe->message_body}");
```

**Simple IP monitor with pipeline to stdout:**
```
pod ipmon = timer->new(60000);
ipmon->on_tick => network->http_get("https://ifconfig.me")
    | print->string_line("Public IP: {pipe->message_body}");
```

## Retry Block

A retry block wraps one or more statements with automatic retry logic.

```
<pod>-><event> => retry(<max_retries> [, backoff: "<strategy>"]) {
    <statements>;
} [on_failure => <module>-><handler>(<args>);]
```

- `max_retries`: maximum number of retry attempts
- `backoff`: optional -- `"none"` (default), `"linear"`, or `"exponential"`
- `on_failure`: optional handler invoked when all retries are exhausted; `{error}` contains the last error

| Strategy | Delay between attempts |
|----------|----------------------|
| `none` | Constant (1000ms) |
| `linear` | delay x attempt (1s, 2s, 3s, ...) |
| `exponential` | delay x 2^(attempt-1) (1s, 2s, 4s, 8s, ...) |

### Example

```
pod fetcher = timer->new(60000);
fetcher->on_tick => retry(3, backoff: "exponential") {
    network->http_get("https://flaky.example.com/data");
} on_failure => log->write_error("gave up: {error}");
```

## Foreach Loop

The `foreach` construct iterates over items in a result property, executing the
body once per item. The iteration variable is available inside the body via
`{varname}` interpolation.

```
foreach <var> in <result>-><property> {
    <statements>;
};
```

- `<var>` is an identifier bound to the current item for each iteration
- `<result>` must reference a previously captured `res` variable
- `<property>` is the property name containing the iterable value
- The body can contain any valid statements (bindings, conditionals, nested loops)
- An optional separator can be specified: `foreach item in src->list, separator: "," { ... };`

### Separator

By default, items are split by newlines. Use the `separator` option to split on
a different delimiter:

```
foreach item in data->csv_line, separator: "," {
    t->on_tick => print->string_line("field: {item}");
};
```

### Examples

**Iterate over API response items:**
```
pod t = timer->new(10000);
res items := t->on_tick => network->http_get("https://api.example.com/items");

foreach item in items->body {
    t->on_tick => print->string_line("Processing: {item}");
};
```

**Nested foreach with switch:**
```
foreach host in config->hosts {
    res r := monitor->on_tick => network->http_get("{host}/health");
    switch r->status_code {
        case "200" {
            monitor->on_tick => log->write_info("{host} OK");
        }
        default {
            monitor->on_tick => log->write_warning("{host} down: {r->status_code}");
        }
    };
};
```

## Switch/Case

The `switch` construct routes execution based on the value of a result property,
similar to `switch` in C. Each `case` compares the value (string equality) and
executes its body on match. An optional `default` block handles unmatched values.

```
switch <result>-><property> {
    case "<value>" {
        <statements>;
    }
    case "<value>" {
        <statements>;
    }
    default {
        <statements>;
    }
};
```

- Case values are string literals (double-quoted)
- Cases are evaluated top-to-bottom; the first match executes (no fall-through)
- The `default` block is optional and must appear last
- The body of each case can contain any valid statements

### Examples

**Route by status code:**
```
pod checker = timer->new(30000);
res r := checker->on_tick => network->http_get("https://example.com/health");

switch r->status_code {
    case "200" {
        checker->on_tick => log->write_info("healthy");
    }
    case "503" {
        checker->on_tick => log->write_warning("service unavailable");
    }
    default {
        checker->on_tick => log->write_error("unexpected: {r->status_code}");
    }
};
```

**Switch inside foreach:**
```
foreach event in queue->events {
    switch event->type {
        case "urgent" {
            t->on_tick => print->string_line("URGENT: {event}");
        }
        case "normal" {
            wait "500ms";
            t->on_tick => print->string_line("Normal: {event}");
        }
        default {
            t->on_tick => log->write_debug("Skipping: {event}");
        }
    };
};
```

## Wait Statement

The `wait` statement pauses execution for a specified duration. It is useful for
rate limiting, cooldown periods, or sequencing operations with deliberate delays.

```
wait "<duration>";
```

Duration strings support the following suffixes:

| Suffix | Unit | Example |
|--------|------|---------|
| `ms` | Milliseconds | `"500ms"` |
| `s` | Seconds | `"5s"` |
| `m` | Minutes | `"2m"` |
| `h` | Hours | `"1h"` |
| (none) | Milliseconds (default) | `"1000"` |

### Examples

```
# Wait 2 seconds between phases
wait "2s";

# Rate limit API calls
foreach item in batch->items {
    t->on_tick => network->http_post("https://api.example.com/process");
    wait "100ms";
};

# Cooldown after error
try {
    t->on_tick => network->http_get("https://flaky.example.com/data");
} on_error {
    wait "5s";
    t->on_tick => log->write_warning("retrying after cooldown...");
};
```

## Try/On_Error Block

The `try/on_error` construct provides error handling for risky operations. If any
statement in the `try` body fails, execution jumps to the `on_error` body. A
structured `error` result is injected into the scope for the error handler,
providing detailed context about the failure.

```
try {
    <statements>;
} on_error {
    <statements>;
};
```

- The `try` body can contain any valid statements
- If all statements succeed, the `on_error` body is skipped
- If any statement fails, remaining `try` statements are skipped and `on_error` runs
- A structured `error` result is injected into the `on_error` scope (see below)
- `try/on_error` blocks can be nested

### Structured Error Context

Inside an `on_error` block, the `error` result is a structured object with the
following properties, accessible via `{error->property}` interpolation:

| Property | Type | Description |
|----------|------|-------------|
| `message` | string | Human-readable description of the failure |
| `type` | string | Error category (e.g. `"dispatch_error"`) |
| `timestamp` | int64 | Microsecond timestamp when the error occurred (from `g_get_real_time()`) |

The legacy `{error}` shorthand (without `->`) still works and resolves to the
error message string for backwards compatibility.

### Examples

**Basic error handling:**
```
pod fetcher = timer->new(60000);
try {
    res data := fetcher->on_tick => network->http_get("https://api.example.com/data");
    fetcher->on_tick => log->write_info("got: {data->message_body}");
} on_error {
    fetcher->on_tick => log->write_warning("fetch failed: {error->message}");
};
```

**Nested try blocks:**
```
try {
    res primary := t->on_tick => network->http_get("https://primary.example.com");
    try {
        res backup := t->on_tick => network->http_get("https://backup.example.com");
    } on_error {
        t->on_tick => log->write_info("backup unreachable (non-critical)");
    };
} on_error {
    t->on_tick => log->write_error("primary down: {error}");
};
```

**Using structured error properties:**
```
pod api_sync = cron->new("*/10 * * * *");
try {
    res data := api_sync->on_schedule => network->http_get("https://api.example.com/sync");
    api_sync->on_schedule => log->write_info("synced OK");
} on_error {
    # Access structured error fields
    api_sync->on_schedule => log->write_error("sync failed: {error->message} (type: {error->type})");
    api_sync->on_schedule => webhook->post("https://hooks.example.com/alert?error={error->message}&time={error->timestamp}");
};
```

**Try with foreach and wait (resilient batch processing):**
```
foreach item in batch->items {
    try {
        t->on_tick => network->http_post("https://api.example.com/process");
        wait "100ms";
    } on_error {
        t->on_tick => log->write_warning("failed to process {item}: {error->message}");
    };
};
```

## Parallel Block (Fork/Join)

A parallel block declares multiple branches that logically "fork" from the
current execution point. All branches execute, their results merge back into the
parent scope, and execution continues after the block — this is the implicit
"join" point.

```
<pod>-><event> => parallel {
    <statement>;
    <statement>;
};
```

- Each statement inside the block is a separate branch
- Each branch gets a **cloned copy** of the result scope for isolation
- After all branches complete, results merge back (last-write-wins for same result name)
- The handler timeout applies to the entire parallel block
- Statements after the parallel block can reference any results captured inside it

### Fork/Join Pattern

The parallel block is the DSL's fork/join primitive. The "fork" is entering the
block (each statement becomes a branch), and the "join" is the implicit
synchronization point at the closing `};` — execution only continues after all
branches have completed.

```
pod aggregator = timer->new(30000);

# FORK: three branches execute
aggregator->on_tick => parallel {
    res api1 := network->http_get("https://api1.example.com/status");
    res api2 := network->http_get("https://api2.example.com/status");
    res api3 := network->http_get("https://api3.example.com/status");
};

# JOIN: all three results are available here
aggregator->on_tick => log->write_info("results: {api1->status_code} {api2->status_code} {api3->status_code}");
```

### Combining with Other Constructs

Parallel blocks compose with all other DSL constructs, including sequential blocks and if/elif/else chains:

```
pod monitor = timer->new(60000);

# Fork with retry inside each branch
monitor->on_tick => parallel {
    monitor->on_tick => retry(3, backoff: "exponential") {
        res primary := network->http_get("https://primary.example.com/health");
    };
    monitor->on_tick => retry(3, backoff: "exponential") {
        res secondary := network->http_get("https://secondary.example.com/health");
    };
};

# Join point — branch on merged results
if primary->status_code != "200" {
    monitor->on_tick => log->write_error("primary down: {primary->status_code}");
}
```

**Parallel with sequential branches:**
```
# Each parallel branch runs its own ordered workflow
parallel {
    {
        res a := t->on_tick => network->http_get("https://service-a/check");
        if a->status_code != "200" {
            t->on_tick => log->write_error("A is down");
        }
    };
    {
        res b := t->on_tick => network->http_get("https://service-b/check");
        if b->status_code != "200" {
            t->on_tick => log->write_error("B is down");
        }
    };
};
```

### Current Limitations

**Sequential execution.** The current engine implementation executes parallel
branches sequentially (one after another), not concurrently. The infrastructure
for true GLib thread pool dispatch exists in the code (atomic counter, nested
GMainLoop) but is not yet wired up. This means:

- The parallel block is **semantically correct** as a fork/join primitive
- Branch **isolation** works correctly (each branch sees a snapshot of the
  parent scope)
- Result **merging** works correctly (last-write-wins)
- But there is **no wall-clock speedup** from parallel execution today

**No per-branch timeout.** The handler timeout applies to the entire parallel
block, not to individual branches. A single slow branch blocks all subsequent
branches and delays the join point.

**No per-branch error handling.** If a branch fails, execution continues to the
next branch, but there is no way to catch or handle the failure of an individual
branch. Use `try/on_error` inside each branch for per-branch error handling:

```
pod fetcher = timer->new(30000);
fetcher->on_tick => parallel {
    try {
        res api1 := network->http_get("https://api1.example.com/data");
    } on_error {
        log->write_warning("api1 failed: {error}");
    };
    try {
        res api2 := network->http_get("https://api2.example.com/data");
    } on_error {
        log->write_warning("api2 failed: {error}");
    };
};
```

**Last-write-wins scope merge.** If two branches capture a result with the same
name, the branch that executes last wins. With sequential execution, this is
deterministic (last branch in source order). With future true parallelism, the
winner would be non-deterministic. Use unique result names to avoid this.

**No explicit join keyword.** The join is always implicit at the end of the
block. There is no way to join a subset of branches or to continue execution
as soon as the first branch completes (race pattern). These patterns would
require new DSL constructs (e.g., `parallel_any`, `parallel_n`).

### Future: True Parallelism

The engine code already allocates the infrastructure for concurrent execution
(atomic completion counter, GMainLoop for synchronization). When true
parallelism is implemented:

- Each branch will dispatch via `GTask` into the GLib thread pool
- The atomic counter will track branch completion
- The nested GMainLoop will block until all branches finish (join)
- Result merging will use mutex protection for thread safety
- Per-branch timeouts may be added via `GCancellable`

The DSL syntax will not change — existing parallel blocks will automatically
gain concurrency.

### Example

```
pod startup = timer->new(0);
startup->on_tick => parallel {
    network->http_get("https://api1.example.com/data");
    network->http_get("https://api2.example.com/data");
    network->http_get("https://api3.example.com/data");
};
```

## Inline Math

Math expressions can be used inside string interpolation `{ }` blocks. The
engine detects binary math operators and evaluates the expression numerically,
returning the result as a string.

```
var total = "{count + 1}";
var half = "{total / 2}";
var remainder = "{index % 3}";
```

### Supported Operators

| Operator | Meaning |
|----------|---------|
| `+` | Addition |
| `-` | Subtraction |
| `*` | Multiplication |
| `/` | Division |
| `%` | Modulo (remainder) |

### Rules

- Operands can be variables, result properties, or numeric literals
- Spaces around the operator are **required** — `{a + b}` works, `{a+b}` does not
- Operands are resolved against the variable/result scope first, then parsed as numbers
- If either operand cannot be parsed as a number, the expression is not treated as math (falls through to normal interpolation)
- Division by zero produces a warning and resolves to empty string
- Results are formatted as integers when the result has no fractional part, or as floating-point otherwise

### Examples

```
pod t = timer->new(5000);
var base_port = "8080";

# Arithmetic with variables
var next_port = "{base_port + 1}";
t->on_tick => print->string_line("next port: {next_port}");

# Arithmetic with result properties
res r := t->on_tick => network->http_get("https://api.example.com/count");
t->on_tick => print->string_line("count plus one: {r->count + 1}");
t->on_tick => print->string_line("half: {r->count / 2}");
t->on_tick => print->string_line("is even: {r->count % 2}");

# Combined with pipe filters
t->on_tick => print->string_line("padded: {r->count + 100 | default("N/A")}");
```

## String Interpolation Filters

Pipe filters transform the resolved value of an interpolation expression. They
are specified after the expression using `| filter()` syntax inside `{ }` blocks.

```
{expression | filter()}
{expression | filter("arg1")}
{expression | filter("arg1", "arg2")}
```

### Available Filters

| Filter | Arguments | Description |
|--------|-----------|-------------|
| `upper()` | (none) | Converts the string to uppercase |
| `lower()` | (none) | Converts the string to lowercase |
| `trim()` | (none) | Strips leading and trailing whitespace |
| `length()` | (none) | Returns the string length (as a number) |
| `default("fallback")` | fallback value | Returns the fallback if the value is empty or unresolved |
| `replace("old","new")` | search, replacement | Replaces all occurrences of "old" with "new" |
| `substring("start")` | start index | Extracts from start index to end of string (0-based) |
| `substring("start","length")` | start index, length | Extracts length characters starting at start index |
| `regex("pattern")` | PCRE pattern | Returns the first match of the pattern |
| `regex("pattern","replacement")` | pattern, replacement | Replaces all matches of pattern with replacement |

### Rules

- Filter arguments are double-quoted strings
- The `|` separator must appear inside the `{ }` interpolation block — this is distinct from the DSL pipe operator which chains handlers
- If the filter name is unrecognized, a warning is produced and the value passes through unchanged
- If a regex pattern is invalid, a warning is produced and the original value is returned
- Filters apply after all other expression resolution (variables, math, ternary, null-coalescing)

### Examples

```
pod t = timer->new(10000);
res r := t->on_tick => network->http_get("https://api.example.com/user");

# Case conversion
t->on_tick => print->string_line("NAME: {r->name | upper()}");
t->on_tick => print->string_line("email: {r->email | lower()}");

# Whitespace trimming
t->on_tick => print->string_line("cleaned: {r->input | trim()}");

# String length
t->on_tick => print->string_line("name has {r->name | length()} chars");

# Default for missing values
t->on_tick => print->string_line("role: {r->role | default("unknown")}");

# String replacement
t->on_tick => print->string_line("{r->path | replace("/","-")}");

# Substring extraction
t->on_tick => print->string_line("prefix: {r->code | substring("0","3")}");
t->on_tick => print->string_line("rest: {r->code | substring("3")}");

# Regex match — extract first match
t->on_tick => print->string_line("version: {r->body | regex("v[0-9]+\\.[0-9]+")}");

# Regex replace — redact emails
t->on_tick => print->string_line("{r->body | regex("[a-zA-Z0-9.]+@[a-zA-Z0-9.]+","[REDACTED]")}");

# Filter combined with inline math
t->on_tick => print->string_line("{r->count + 1 | default("0")}");
```

## Loop Control

The `break` and `continue` statements control loop execution inside `foreach`
blocks. They work the same as in C or other imperative languages.

```
break;
continue;
```

- `break` immediately exits the innermost enclosing `foreach` loop
- `continue` skips the remaining statements in the current iteration and advances to the next item
- Both must appear inside a `foreach` body — using them outside a loop is a parse error
- The trailing semicolon is required

### Examples

**Skip items with a flag:**
```
pod t = timer->new(30000);
res items := t->on_tick => network->http_get("https://api.example.com/items");

foreach item in items->body {
    if item->skip == "true" {
        continue;
    }
    t->on_tick => print->string_line("Processing: {item}");
};
```

**Stop processing on a sentinel value:**
```
foreach item in items->body {
    if item->done == "true" {
        break;
    }
    t->on_tick => network->http_post("https://api.example.com/process");
};
```

**Combined break and continue:**
```
foreach record in batch->records {
    # Skip invalid records
    if record->valid != "true" {
        continue;
    }

    # Process the record
    try {
        t->on_tick => network->http_post("https://api.example.com/ingest");
    } on_error {
        # Abort the entire batch on critical failure
        if error->type == "dispatch_error" {
            t->on_tick => log->write_error("critical failure, aborting batch: {error->message}");
            break;
        }
        t->on_tick => log->write_warning("skipping failed record: {error->message}");
    };
};
```

## Ternary and Null-Coalescing Operators

These operators provide inline conditional logic within string interpolation
`{ }` blocks. They are evaluated during interpolation, not at parse time.

### Ternary Operator

The ternary operator selects between two values based on a condition:

```
{condition ? true_value : false_value}
```

- The condition is resolved against the variable/result scope
- A value is **truthy** if it is non-empty and not `"0"` or `"false"`
- A value is **falsy** if it is empty, `"0"`, or `"false"`
- Both the true and false branches are resolved against the scope (they can be variables, result properties, or quoted literals)
- Spaces around `?` and `:` are required

```
var label = "{status ? status : "unknown"}";
var msg = "{r->count > 0 ? "has items" : "empty"}";
t->on_tick => print->string_line("state: {r->active ? "ON" : "OFF"}");
```

### Null-Coalescing Operator

The null-coalescing operator provides a fallback when the left side is empty or unresolved:

```
{expression ?? fallback}
```

- If the left expression resolves to a non-empty string, it is returned
- If the left expression is empty, unresolved, or null, the fallback is used
- Spaces around `??` are required
- The fallback can be a quoted literal or a variable/result reference

```
var name = "{user ?? "anonymous"}";
var host = "{config->hostname ?? "localhost"}";
t->on_tick => print->string_line("user: {r->username ?? "guest"}");
```

### Combining with Filters

Both operators can be combined with pipe filters. The filter applies to the final resolved value:

```
var display = "{r->name ?? "N/A" | upper()}";
var label = "{status ? status : "pending" | lower()}";
```

### Examples

```
pod t = timer->new(10000);
res r := t->on_tick => network->http_get("https://api.example.com/status");

# Ternary — choose label based on status
t->on_tick => print->string_line("Status: {r->healthy ? "UP" : "DOWN"}");

# Null coalescing — fallback for optional fields
t->on_tick => print->string_line("Region: {r->region ?? "us-east-1"}");

# Ternary in email subject
if r->status_code != "200" {
    t->on_tick => email->send(
        "bot@example.com",
        "ops@example.com",
        "{r->status_code == "503" ? "Service Unavailable" : "Error"}",
        "Status: {r->status_code}"
    );
}

# Null coalescing chain (nested — inner resolves first)
var display_name = "{r->nickname ?? "{r->username ?? "anonymous"}"}";
```

## Functions

Functions let you define reusable blocks of DSL logic that can be called by name
with arguments. They reduce repetition and make complex automations easier to
maintain.

### Declaration

```
fn <name>(<param1>, <param2>, ...) {
    <statements>;
};
```

- `fn` is a keyword (case-sensitive, lowercase)
- `<name>` is a unique identifier for the function
- Parameters are comma-separated identifiers (zero or more)
- The function body can contain any valid statements: bindings, conditionals, loops, nested function calls, etc.
- Functions must be declared before they are called
- A trailing `;` is required after the closing `}`

### Calling

```
<name>(<arg1>, <arg2>, ...);
```

- Arguments are positional and matched to parameters in declaration order
- Arguments follow the same rules as handler arguments (strings, numbers, identifiers, paths)
- The number of arguments must match the number of declared parameters
- Function calls are statements — they can appear anywhere a statement is valid

### Return

The `return` statement exits the current function early. An optional string value
can be provided, though the return value is not currently capturable with `res`.

```
return;
return "value";
```

### Examples

**Simple reusable notification function:**
```
fn notify(channel, message) {
    pod notifier = timer->new(0);
    notifier->on_tick => webhook->post("{channel}");
    notifier->on_tick => log->write_info("notified {channel}: {message}");
};

pod watcher = inotify->new("/etc/myapp");
watcher->on_modify => log->write_info("config changed");
notify("https://hooks.slack.com/xxx", "Config modified");
```

**Function with conditionals and early return:**
```
fn check_health(url, label) {
    pod checker = timer->new(0);
    res r := checker->on_tick => network->http_get("{url}");
    if r->status_code == "200" {
        checker->on_tick => log->write_info("{label} is healthy");
        return;
    }
    checker->on_tick => log->write_error("{label} is DOWN: {r->status_code}");
    checker->on_tick => email->send("bot@example.com", "ops@example.com", "{label} DOWN", "Status: {r->status_code}");
};

check_health("https://api.example.com/health", "API");
check_health("https://db.example.com/health", "Database");
check_health("https://cache.example.com/health", "Cache");
```

**Function with loop and error handling:**
```
fn process_batch(api_url, batch_name) {
    pod loader = timer->new(0);
    res items := loader->on_tick => network->http_get("{api_url}");

    foreach item in items->body {
        try {
            loader->on_tick => network->http_post("{api_url}/process");
            wait "100ms";
        } on_error {
            loader->on_tick => log->write_warning("{batch_name}: failed item: {error->message}");
            continue;
        };
    };
    loader->on_tick => log->write_info("{batch_name}: batch complete");
};

process_batch("https://api.example.com/v1", "daily-sync");
process_batch("https://api.example.com/v2", "hourly-update");
```

## Error Messages

The DSL parser reports errors with line and column numbers:

```
Error: line 3, column 15: expected '(', got ';'
Error: line 7, column 1: expected 'pod' declaration or binding, got end of input
Error: line 5, column 22: expected argument (string, number, identifier, or path), got ')'
Error: line 12, column 8: expected '{', got ';'
Error: line 14, column 1: expected comparison operator (==, !=, <, >, <=, >=), got '='
```

### Common Mistakes

| Error | Cause | Fix |
|-------|-------|-----|
| `expected ';'` | Missing semicolon at end of statement | Add `;` |
| `expected '('` | Missing parentheses after constructor/handler name | Add `()` even if no args |
| `expected identifier` | Typo in module or function name | Check module name with `podomation list-modules` |
| `expected '='` | Missing `=` between pod name and module reference | Add `=` |
| `expected '{' after if condition` | Braces are required — no single-line if | Wrap the branch in `{ }` |
| `expected comparison operator` | Used `=` instead of `==` in condition | Use `==` for equality |
| `break outside foreach` | `break` used outside a loop body | Move `break` inside a `foreach` block |
| `continue outside foreach` | `continue` used outside a loop body | Move `continue` inside a `foreach` block |
| `expected '(' after fn name` | Missing parameter list in function declaration | Add `()` even if no parameters |

## Available Event Sources

Modules that implement `PodEventSource` and can be used in pod declarations:

| Module Name | Constructor | Events Emitted | Constructor Args |
|-------------|-------------|----------------|------------------|
| `timer` | `new(interval_ms)` | `on_tick` | Interval in milliseconds |
| `cron` | `new(cron_expr)` | `on_schedule` | Cron expression string (`"min hour dom mon dow"`) |
| `http` | `new(port)` | `on_get`, `on_post`, `on_put`, `on_delete`, `on_patch`, `on_head`, `on_options` | TCP port number |
| `inotify` | `new(path)` | `on_modify`, `on_create`, `on_delete`, `on_move` | Filesystem path to watch |
| `process` | `new(command, ...)` | `on_success`, `on_error` | Command and optional arguments |
| `public_ip` | `new()` | `on_same`, `on_different` | (no args; configure interval in YAML) |
| `gpio` | `new(pin)` | `on_high`, `on_low`, `on_change` | GPIO pin number |
| `mq_mqtt` | `new(topic)` | `on_message` | MQTT topic to subscribe to |
| `mq_fifo` | `new(fifo_dir)` | `on_message` | FIFO directory (overrides config) |
| `mq_mqueue` | `new(queue_prefix)` | `on_message` | Queue prefix (overrides config) |
| `ai_chat` | `new()` | `on_response`, `on_chunk`, `on_error` | (no args; configure provider in YAML) |
| `ai_claude_code` | `new()` or `new(session_id)` | `on_response`, `on_chunk`, `on_error` | Optional session ID for resume |
| `ai_opencode` | `new()` or `new(session_id)` | `on_response`, `on_chunk`, `on_error` | Optional session ID for resume |

## Available Handlers

Modules that implement `PodEventHandler` and can be used in event bindings:

| Module Name | Handler Function | Handler Args |
|-------------|------------------|--------------|
| `print` | `string_line(message)` | Message string (printed with newline) |
| `print` | `string(message)` | Message string (printed without newline) |
| `log` | `write_info(message)` | Log message at INFO level |
| `log` | `write_warning(message)` | Log message at WARNING level |
| `log` | `write_error(message)` | Log message at ERROR level |
| `log` | `write_debug(message)` | Log message at DEBUG level |
| `email` | `send(from, to, subject, body)` | Sender, recipient, subject, body |
| `network` | `http_get(url)` | URL to GET |
| `network` | `http_post(url)` | URL to POST (event data as body) |
| `webhook` | `post(url)` | URL to POST (event data as JSON) |
| `system` | `hostname()` | (no args) Returns hostname |
| `system` | `uptime()` | (no args) Returns uptime |
| `system` | `execute(command)` | Shell command to execute |
| `process` | `execute(command, ...)` | Command and arguments |
| `process` | `execute_and_capture(command, ...)` | Command and arguments (captures output) |
| `http` | `serve_text(text)` | Text to serve as HTTP response |
| `http` | `serve_file(path)` | File path to serve |
| `http` | `serve_directory(path)` | Directory path to serve |
| `gpio` | `set_high(pin)` | GPIO pin number |
| `gpio` | `set_low(pin)` | GPIO pin number |
| `gpio` | `toggle(pin)` | GPIO pin number |
| `mq_mqtt` | `publish(topic, payload)` | MQTT topic and message payload |
| `mq_fifo` | `publish(topic, payload)` | FIFO topic and message payload |
| `mq_mqueue` | `publish(topic, payload)` | Queue topic and message payload |
| `ai_chat` | `complete(prompt)` | One-shot completion (no history) |
| `ai_chat` | `chat(message)` | Stateful chat (appends to history) |
| `ai_chat` | `reset()` | Clear conversation history |
| `ai_claude_code` | `complete(prompt)` | One-shot prompt to Claude Code agent |
| `ai_claude_code` | `chat(message)` | Stateful chat with Claude Code agent |
| `ai_claude_code` | `reset()` | Clear conversation history |
| `ai_opencode` | `complete(prompt)` | One-shot prompt to OpenCode agent |
| `ai_opencode` | `chat(message)` | Stateful chat with OpenCode agent |
| `ai_opencode` | `reset()` | Clear conversation history |

## Environment Variables in Config

All string values in the `modules:` YAML section support environment variable expansion
using `${VAR_NAME}` syntax. Variables are resolved at config load time via the process
environment. Unset variables expand to an empty string.

```yaml
modules:
  ai_chat:
    enabled: true
    api_key: "${ANTHROPIC_API_KEY}"
    model: "claude-sonnet-4-20250514"
  email:
    enabled: true
    smtp_pass: "${SMTP_PASSWORD}"
  chat:
    enabled: true
    access_token: "${MATRIX_ACCESS_TOKEN}"
```

This works for **any** module's string config fields — not just AI modules.

## Complete Example

```
# ================================================================
# Home automation config
# ================================================================

# Shared variables — avoid repeating URLs and emails everywhere
global var alert_from = "bot@example.com";
global var alert_to = "ops@example.com";
var health_url = "http://localhost/health";

# Periodic health check with conditional alerting
pod healthcheck = timer->new(30000);
res health := healthcheck->on_tick => network->http_get("{health_url}");
if health->status_code == "200" {
    healthcheck->on_tick => log->write_debug("health OK");
} else {
    healthcheck->on_tick => email->send("{alert_from}", "{alert_to}", "Health check DOWN", "Status: {health->status_code}");
    healthcheck->on_tick => log->write_warning("health DOWN: {health->status_code}");
}

# Cron-based daily backup with success/failure branches
pod backup = cron->new("0 2 * * *");
res bk := backup->on_schedule => process->execute_and_capture("backup.sh");
if bk->exit_code == "0" {
    backup->on_schedule => log->write_info("backup OK");
} else {
    backup->on_schedule => log->write_error("backup FAILED: {bk->stderr}");
    backup->on_schedule => email->send("{alert_from}", "{alert_to}", "Backup failed", "{bk->stderr}");
}

# Watch config directory for changes
pod cfgwatch = inotify->new("/etc/myapp");
cfgwatch->on_modify => system->execute("systemctl reload myapp");
cfgwatch->on_modify => log->write_info("config reloaded");

# HTTP API behind basic auth (configured in modules section)
pod api = http->new(9090);
api->on_get("/api/status") => http->serve_text("running");
api->on_get("/api/health") => http->serve_text("ok");
api->on_post("/api/reload") => system->execute("systemctl reload myapp");

# Public IP monitor with alert delivery check
pod ipmon = public_ip->new();
res mail := ipmon->on_different => email->send("{alert_from}", "{alert_to}", "IP Changed", "Update DNS");
if mail->success == "true" {
    ipmon->on_different => log->write_warning("IP changed, alert sent to {alert_to}");
} else {
    ipmon->on_different => log->write_error("IP changed, alert FAILED: {mail->error}");
}
ipmon->on_same => log->write_debug("IP unchanged");
```


---

## Module Reference

For the full list of available modules, their events, handler actions, parameters, and configuration options, see the **[Module Reference](modules/README.md)**.
