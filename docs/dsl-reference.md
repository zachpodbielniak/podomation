# DSL Language Reference

The POD DSL is a lightweight declarative language for wiring event sources to event handlers. It lives in the `pods:` section of a YAML config file (as a block scalar) or can be appended programmatically from C.

## Overview

A POD DSL program consists of **pod declarations** and **event bindings**. A pod declaration creates a named instance of an event source module. Event bindings attach handler modules to specific events emitted by that source.

```
# Declare a timer that fires every 2 seconds
POD ticker = TimerEvent:New(2000);

# When it ticks, print a message
ticker->OnTick = Print:StringLine("tick!");
```

The engine parses this DSL at startup, resolves module references against loaded modules, creates `PodPod` and `PodBinding` objects, and connects signals so that when the source fires an event, the bound handler is invoked.

## Grammar

### Formal Specification

```
program       = { statement } EOF
statement     = pod_decl | res_binding | binding
pod_decl      = "POD" IDENTIFIER "=" MODULE_NAME ":" FUNC_NAME "(" arg_list ")" ";"
res_binding   = "res" IDENTIFIER ":=" IDENTIFIER "->" EVENT_NAME "=" MODULE_NAME ":" FUNC_NAME "(" arg_list ")" ";"
binding       = IDENTIFIER "->" EVENT_NAME "=" MODULE_NAME ":" FUNC_NAME "(" arg_list ")" ";"
EVENT_NAME    = IDENTIFIER [ "-" PATH ]
arg_list      = [ arg { "," arg } ]
arg           = STRING | NUMBER | IDENTIFIER | PATH
PATH          = "/" { IDENTIFIER | NUMBER | "." | "-" | "/" }
MODULE_NAME   = IDENTIFIER
FUNC_NAME     = IDENTIFIER
```

### Human-Readable Summary

| Construct | Syntax | Example |
|-----------|--------|---------|
| Pod declaration | `POD name = Module:Constructor(args);` | `POD t = TimerEvent:New(1000);` |
| Event binding | `name->Event = Module:Handler(args);` | `t->OnTick = Print:StringLine("hi");` |
| Result capture | `res name := pod->Event = Module:Handler(args);` | `res r := t->OnTick = Network:HttpGet("url");` |
| Comment | `# text` | `# This is a comment` |
| Arguments | comma-separated, inside `()` | `(1000, "hello", /path/to/file)` |

## Pod Declarations

A pod declaration creates a named automation unit backed by an event source module.

```
POD <name> = <Module>:<Constructor>(<args>);
```

- `POD` is a keyword (case-sensitive)
- `<name>` is a unique identifier for this pod instance
- `<Module>` is the registered name of an event source module
- `<Constructor>` is the factory function on that module
- `<args>` is a comma-separated list of arguments

### Examples

```
# Timer firing every 1 second (argument: interval in milliseconds)
POD fast_timer = TimerEvent:New(1000);

# Timer firing every 30 seconds
POD slow_timer = TimerEvent:New(30000);

# Cron job running at midnight daily
POD midnight = CronEvent:New("0 0 * * *");

# Cron job running every 5 minutes
POD frequent = CronEvent:New("*/5 * * * *");

# File watcher on a specific path
POD logwatch = InotifyEvent:New("/var/log/syslog");

# HTTP server on port 8080
POD api = HttpEvent:New(8080);

# Process that runs a command
POD backup = ProcessEvent:New("rsync", "-avz", "/data/", "/backup/");

# Public IP monitor with expected IP
POD ipcheck = PublicIpEvent:New("203.0.113.42");

# GPIO pin 17 event source
POD button = Gpio:New(17);
```

## Event Bindings

An event binding connects a specific event from a pod to a handler module function.

```
<pod_name>-><EventName> = <Module>:<Handler>(<args>);
```

- `<pod_name>` must reference a previously declared pod
- `<EventName>` is the event name emitted by the source module
- `<Module>` is the registered name of a handler module
- `<Handler>` is the handler function name
- `<args>` is a comma-separated list of handler arguments

### Examples

```
# Print a string when timer ticks
timer1->OnTick = Print:StringLine("heartbeat");

# Log a warning when a file is modified
logwatch->OnModify = Log:WriteWarning("config file changed");

# Send an email when IP changes
ipcheck->OnDifferent = Email:Send("admin@example.com", "IP changed", "Check the server");

# Execute a shell command on cron schedule
midnight->OnSchedule = System:Execute("systemctl restart myservice");

# Fire an HTTP GET when timer ticks
healthcheck->OnTick = Network:HttpGet("http://localhost:8080/health");

# Post event data to a webhook
watcher->OnCreate = Webhook:Post("https://hooks.example.com/notify");
```

### Path-Style Events

Some modules (notably HTTP) support event names with path suffixes. The path is separated from the event name by a dash:

```
# Match GET requests to /api/v1
api->OnGet-/api/v1 = HttpEvent:ServeText("hello from v1");

# Match POST requests to /api/submit
api->OnPost-/api/submit = Process:Execute("handle-submission");

# Match DELETE requests to /api/users
api->OnDelete-/api/users = Log:WriteWarning("user deletion attempted");
```

The path can contain slashes, dots, dashes, identifiers, and numbers:

```
api->OnGet-/api/v2.1/users = HttpEvent:ServeText("user list");
api->OnGet-/static/css/main.css = HttpEvent:ServeFile("/var/www/css/main.css");
```

## Comments

Line comments start with `#`. Everything from `#` to the end of the line is ignored.

```
# This is a comment
POD timer1 = TimerEvent:New(1000);  # Inline comments work too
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
POD t = TimerEvent:New(1000);
t->OnTick = Print:StringLine("Hello, \"world\"!\nSecond line.");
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
POD watcher = InotifyEvent:New("/etc/nginx");
watcher->OnModify = Log:WriteInfo("nginx config modified");
watcher->OnModify = System:Execute("nginx -t");
watcher->OnCreate = Log:WriteInfo("new file created in nginx dir");
watcher->OnDelete = Log:WriteWarning("file deleted from nginx dir");
```

## Multiple Pods Per Config

A config can declare any number of pods:

```
# Timer pods
POD fast = TimerEvent:New(1000);
POD slow = TimerEvent:New(60000);

# File watchers
POD config_watch = InotifyEvent:New("/etc/myapp/config.yaml");
POD data_watch = InotifyEvent:New("/var/data");

# HTTP server
POD web = HttpEvent:New(8080);

# Bindings
fast->OnTick = Print:StringLine("fast tick");
slow->OnTick = Network:HttpGet("http://localhost:8080/health");
config_watch->OnModify = System:Execute("systemctl reload myapp");
data_watch->OnCreate = Webhook:Post("https://hooks.example.com/new-data");
web->OnGet-/status = HttpEvent:ServeText("OK");
```

## Result Capture

The `res` keyword captures a handler's return value into a named variable for
use in subsequent bindings. Results are scoped to the current event dispatch
(i.e., all bindings for one pod processing a single event firing).

```
res <name> := <pod>-><Event> = <Module>:<Handler>(<args>);
```

- `res` is a keyword (case-sensitive, lowercase)
- `<name>` is the result variable name (unique within the pod's bindings)
- `:=` is the assignment operator
- The rest follows normal binding syntax

### String Interpolation

Captured results can be interpolated into string arguments using `{name->property}` syntax:

```
res r := healthcheck->OnTick = Network:HttpGet("https://example.com/health");
healthcheck->OnTick = Log:WriteInfo("status: {r->status_code}, body: {r->message_body}");
```

For nested dictionaries (like HTTP response headers), use bracket notation:

```
healthcheck->OnTick = Log:WriteInfo("type: {r->response_header[Content-Type]}");
```

### Interpolation Rules

- Expressions are resolved at runtime, not parse time
- Missing result names produce a warning and resolve to empty string
- Missing properties produce a warning and resolve to empty string
- Expressions without `->` produce a warning and resolve to empty string
- Unclosed braces (`{`) are treated literally
- If a string contains no `{` characters, interpolation is skipped entirely (fast path)

### Result Capture Example

```
POD healthcheck = TimerEvent:New(30000);

# Capture the HTTP response
res tick_result := healthcheck->OnTick = Network:HttpGet("https://example.com/health");

# Use captured values in subsequent handler args
healthcheck->OnTick = Log:WriteInfo("health: {tick_result->status_code} {tick_result->message_body}");
healthcheck->OnTick = Print:StringLine("Content-Type: {tick_result->response_header[Content-Type]}");
```

For a complete list of what each module returns, see [Result Schemas](result-schemas.md).

## Complete Example

```
# ================================================================
# Home automation config
# ================================================================

# Periodic health check with result capture
POD healthcheck = TimerEvent:New(30000);
res health := healthcheck->OnTick = Network:HttpGet("http://localhost/health");
healthcheck->OnTick = Log:WriteInfo("health: {health->status_code} {health->message_body}");

# Cron-based daily backup
POD backup = CronEvent:New("0 2 * * *");
backup->OnSchedule = Process:Execute("backup.sh");
backup->OnSchedule = Log:WriteInfo("daily backup started");

# Watch config directory for changes
POD cfgwatch = InotifyEvent:New("/etc/myapp");
cfgwatch->OnModify = System:Execute("systemctl reload myapp");
cfgwatch->OnModify = Email:Send("ops@example.com", "Config Changed", "Check /etc/myapp");

# HTTP API
POD api = HttpEvent:New(9090);
api->OnGet-/api/status = HttpEvent:ServeText("running");
api->OnGet-/api/health = HttpEvent:ServeText("ok");
api->OnPost-/api/reload = System:Execute("systemctl reload myapp");

# Public IP monitor
POD ipmon = PublicIpEvent:New("93.184.216.34");
ipmon->OnDifferent = Email:Send("admin@example.com", "IP Changed", "Update DNS");
ipmon->OnDifferent = Webhook:Post("https://hooks.example.com/ip-changed");
ipmon->OnSame = Log:WriteDebug("IP unchanged");

# MQTT subscriber (requires mqtt.enabled: true)
POD mq = MqttEvent:New("sensor/temperature");
mq->OnMessage = Log:WriteInfo("MQTT message received");
mq->OnMessage = Webhook:Post("https://hooks.example.com/sensor");
```

## Error Messages

The DSL parser reports errors with line and column numbers:

```
Error: line 3, column 15: expected '(', got ';'
Error: line 7, column 1: expected 'POD' declaration or binding, got end of input
Error: line 5, column 22: expected argument (string, number, identifier, or path), got ')'
```

### Common Mistakes

| Error | Cause | Fix |
|-------|-------|-----|
| `expected ';'` | Missing semicolon at end of statement | Add `;` |
| `expected '('` | Missing parentheses after constructor/handler name | Add `()` even if no args |
| `expected identifier` | Typo in module or function name | Check module name with `podomation list-modules` |
| `expected '='` | Missing `=` between pod name and module reference | Add `=` |
| `expected 'POD' declaration or binding` | Statement does not start with `POD` or a pod name | Check syntax |

## Available Event Sources

Modules that implement `PodEventSource` and can be used in pod declarations:

| Module Name | Constructor | Events Emitted | Constructor Args |
|-------------|-------------|----------------|------------------|
| `TimerEvent` | `New(interval_ms)` | `OnTick` | Interval in milliseconds |
| `CronEvent` | `New(cron_expr)` | `OnSchedule` | Cron expression string (`"min hour dom mon dow"`) |
| `HttpEvent` | `New(port)` | `OnGet`, `OnPost`, `OnPut`, `OnDelete`, `OnPatch`, `OnHead`, `OnOptions` | TCP port number |
| `InotifyEvent` | `New(path)` | `OnModify`, `OnCreate`, `OnDelete`, `OnMove` | Filesystem path to watch |
| `ProcessEvent` | `New(command, ...)` | `OnSuccess`, `OnError` | Command and optional arguments |
| `PublicIpEvent` | `New(expected_ip)` | `OnSame`, `OnDifferent` | Expected IP address string |
| `Gpio` | `New(pin)` | `OnHigh`, `OnLow`, `OnChange` | GPIO pin number |
| `MqttEvent` | `New(topic)` | `OnMessage` | MQTT topic to subscribe to |

## Available Handlers

Modules that implement `PodEventHandler` and can be used in event bindings:

| Module Name | Handler Function | Handler Args |
|-------------|------------------|--------------|
| `Print` | `StringLine(message)` | Message string (printed with newline) |
| `Print` | `String(message)` | Message string (printed without newline) |
| `Log` | `WriteInfo(message)` | Log message at INFO level |
| `Log` | `WriteWarning(message)` | Log message at WARNING level |
| `Log` | `WriteError(message)` | Log message at ERROR level |
| `Log` | `WriteDebug(message)` | Log message at DEBUG level |
| `Email` | `Send(to, subject, body)` | Recipient, subject, body |
| `Network` | `HttpGet(url)` | URL to GET |
| `Network` | `HttpPost(url)` | URL to POST (event data as body) |
| `Webhook` | `Post(url)` | URL to POST (event data as JSON) |
| `System` | `Hostname()` | (no args) Returns hostname |
| `System` | `Uptime()` | (no args) Returns uptime |
| `System` | `Execute(command)` | Shell command to execute |
| `ProcessEvent` | `Execute(command, ...)` | Command and arguments |
| `ProcessEvent` | `ExecuteAndCapture(command, ...)` | Command and arguments (captures output) |
| `HttpEvent` | `ServeText(text)` | Text to serve as HTTP response |
| `HttpEvent` | `ServeFile(path)` | File path to serve |
| `HttpEvent` | `ServeDirectory(path)` | Directory path to serve |
| `Gpio` | `SetHigh(pin)` | GPIO pin number |
| `Gpio` | `SetLow(pin)` | GPIO pin number |
| `Gpio` | `Toggle(pin)` | GPIO pin number |
| `MqttEvent` | `Publish(topic, payload)` | MQTT topic and message payload |
