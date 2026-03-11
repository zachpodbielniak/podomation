# DSL Language Reference

The POD DSL is a lightweight declarative language for wiring event sources to event handlers. It lives in the `pods:` section of a YAML config file (as a block scalar) or can be appended programmatically from C.

## Overview

A POD DSL program consists of **pod declarations**, **event bindings**, **variable declarations**, **conditionals** (with if/elif/else chains), **sequential blocks**, and **parallel blocks**. A pod declaration creates a named instance of an event source module. Event bindings attach handler modules to specific events emitted by that source. Conditionals branch the dispatch logic based on captured handler results. Sequential and parallel blocks control execution ordering.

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
handler_ref   = MODULE_NAME "->" FUNC_NAME "(" arg_list ")"
where_clause  = "where" IDENTIFIER "->" IDENTIFIER compare_op value
circuit_breaker = "circuit_breaker" "(" "threshold" ":" NUMBER "," "reset" ":" STRING ")"
conditional   = "if" IDENTIFIER "->" IDENTIFIER compare_op value "{" { statement } "}"
                { "elif" IDENTIFIER "->" IDENTIFIER compare_op value "{" { statement } "}" }
                [ "else" "{" { statement } "}" ]
compare_op    = "==" | "!=" | "<" | ">" | "<=" | ">="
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
- A bare `$` not followed by `{` is treated literally
- In non-strict mode: missing variables, result names, properties, or env vars produce a warning and resolve to empty string
- In strict mode: missing references abort the current binding chain with an error
- Unclosed braces (`{` or `${`) are treated literally
- If a string contains no `{` or `$` characters, interpolation is skipped entirely (fast path)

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
if <result_name>-><property> <op> <value> {
    <statement>;
    ...
} elif <result_name>-><property> <op> <value> {
    <statement>;
    ...
} else {
    <statement>;
    ...
}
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

For ordered comparisons (`<`, `>`, `<=`, `>=`), both sides are parsed as floating-point numbers. For equality (`==`, `!=`), comparison is string-based first; if both sides parse as numbers, numeric comparison is used as a fallback.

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
<pod>-><event> where <result>-><property> <op> <value> => <module>-><handler>(<args>);
```

- The condition is evaluated at runtime before handler dispatch
- Uses the same comparison operators as conditionals (==, !=, <, >, <=, >=)
- Can be combined with result capture (`res`)

### Examples

```
# Only handle events from GitHub
api->on_post("/webhook") where event->source == "github" => webhook->post("https://ci.example.com/trigger");

# Only log warnings for non-200 status codes
res r := healthcheck->on_tick => network->http_get("https://example.com/health");
healthcheck->on_tick where r->status_code != "200" => log->write_warning("unhealthy: {r->status_code}");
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
statement in the `try` body fails, execution jumps to the `on_error` body. The
`{error}` variable is available in the error handler containing the failure message.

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
- `{error}` is interpolated with the failure message in the error handler
- `try/on_error` blocks can be nested

### Examples

**Basic error handling:**
```
pod fetcher = timer->new(60000);
try {
    res data := fetcher->on_tick => network->http_get("https://api.example.com/data");
    fetcher->on_tick => log->write_info("got: {data->message_body}");
} on_error {
    fetcher->on_tick => log->write_warning("fetch failed: {error}");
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

**Try with foreach and wait (resilient batch processing):**
```
foreach item in batch->items {
    try {
        t->on_tick => network->http_post("https://api.example.com/process");
        wait "100ms";
    } on_error {
        t->on_tick => log->write_warning("failed to process {item}: {error}");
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
