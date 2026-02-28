# Module Result Schemas

When using the `res` keyword in the POD DSL, handler results are captured as
`GVariant` dictionaries (`a{sv}`). This document describes the result schema
returned by each module's handlers.

## Syntax Recap

```
res my_result := pod->on_event = module->handler("args");
pod->on_event = log->write_info("status: {my_result->status_code}");
```

Results are scoped per-event-dispatch. Use `{name->property}` to interpolate
values, and `{name->property[key]}` for nested dict lookups.

---

## email

### `send`

Sends an email via SMTP.

| Property   | Type    | Description                          |
|------------|---------|--------------------------------------|
| `success`  | boolean | Whether the email was sent           |
| `to`       | string  | Recipient address                    |
| `from`     | string  | Sender address                       |
| `subject`  | string  | Email subject line                   |
| `error`    | string  | Error message (only on failure)      |

**Example:**
```
res mail := pod->on_tick = email->send("user@example.com", "bot@example.com", "Alert", "Something happened");
pod->on_tick = log->write_info("email sent: {mail->success}");
```

---

## gpio

### `set_high`

Sets a GPIO pin to HIGH.

| Property | Type   | Description                     |
|----------|--------|---------------------------------|
| `pin`    | uint32 | GPIO pin number                 |
| `state`  | string | Pin state: `"high"` or `"low"` |
| `value`  | uint32 | Pin value: `1` or `0`          |

### `set_low`

Sets a GPIO pin to LOW. Same schema as `set_high`.

### `toggle`

Toggles a GPIO pin. Same schema as `set_high`.

**Example:**
```
res pin := pod->on_event = gpio->toggle();
pod->on_event = log->write_info("pin {pin->pin} is now {pin->state}");
```

---

## http

### `serve_text`

Serves a plain text HTTP response.

| Property       | Type   | Description                     |
|----------------|--------|---------------------------------|
| `body`         | string | Response body text              |
| `content-type` | string | MIME content type               |
| `status`       | uint32 | HTTP status code (always 200)   |

### `serve_file`

Serves a file from disk.

| Property       | Type   | Description                     |
|----------------|--------|---------------------------------|
| `body`         | string | File contents                   |
| `content-type` | string | Guessed MIME type               |
| `status`       | uint32 | HTTP status code (always 200)   |

### `serve_directory`

Serves an HTML directory listing.

| Property       | Type   | Description                     |
|----------------|--------|---------------------------------|
| `body`         | string | HTML directory listing          |
| `content-type` | string | Always `"text/html"`            |
| `status`       | uint32 | HTTP status code (always 200)   |

---

## log

### `write_info` / `write_warning` / `write_error` / `write_debug`

Writes a log message at the specified level.

| Property  | Type   | Description                                      |
|-----------|--------|--------------------------------------------------|
| `level`   | string | Log level: `"info"`, `"warning"`, `"error"`, `"debug"` |
| `message` | string | The message that was logged                      |

**Example:**
```
res logged := pod->on_tick = log->write_info("heartbeat");
pod->on_tick = print->string_line("logged at level: {logged->level}");
```

---

## mq (mqtt)

### `publish`

Publishes a message to a topic.

| Property  | Type    | Description                          |
|-----------|---------|--------------------------------------|
| `success` | boolean | Whether the publish succeeded        |
| `topic`   | string  | The topic that was published to      |
| `error`   | string  | Error message (only on failure)      |

---

## network

### `http_get`

Makes an HTTP GET request.

| Property          | Type        | Description                       |
|-------------------|-------------|-----------------------------------|
| `status_code`     | uint32      | HTTP status code                  |
| `message_body`    | string      | Response body text                |
| `response_header` | dict (a{ss})| All response headers as key-value |

**Example:**
```
res r := pod->on_tick = network->http_get("https://example.com/api");
pod->on_tick = log->write_info("status {r->status_code}, type: {r->response_header[Content-Type]}");
```

### `http_post`

Makes an HTTP POST request. Same schema as `http_get`.

---

## print

### `string_line` / `string`

Prints text to stdout.

| Property  | Type   | Description                 |
|-----------|--------|-----------------------------|
| `message` | string | The message that was printed |

---

## process

### `execute`

Spawns a subprocess (fire-and-forget).

| Property  | Type    | Description                               |
|-----------|---------|-------------------------------------------|
| `spawned` | boolean | Whether the process was launched           |
| `error`   | string  | Error message (only if spawn failed)       |

### `execute_and_capture`

Runs a subprocess and captures output.

| Property    | Type   | Description                |
|-------------|--------|----------------------------|
| `exit_code` | int32  | Process exit code          |
| `stdout`    | string | Captured standard output   |
| `stderr`    | string | Captured standard error    |

**Example:**
```
res proc := pod->on_tick = process->execute_and_capture("uptime");
pod->on_tick = log->write_info("exit={proc->exit_code} out={proc->stdout}");
```

---

## system

### `hostname`

Gets the system hostname.

| Property   | Type   | Description        |
|------------|--------|--------------------|
| `hostname` | string | System hostname    |

### `uptime`

Gets the system uptime.

| Property | Type   | Description                       |
|----------|--------|-----------------------------------|
| `uptime` | string | Formatted uptime (e.g. "5d 3h 2m 1s") |

### `execute`

Runs a shell command and captures output.

| Property  | Type   | Description              |
|-----------|--------|--------------------------|
| `stdout`  | string | Command stdout output    |
| `command` | string | The command that was run  |

**Example:**
```
res info := pod->on_tick = system->hostname();
pod->on_tick = print->string_line("running on {info->hostname}");
```

---

## webhook

### `post`

POSTs event data as JSON to a URL.

| Property        | Type   | Description                    |
|-----------------|--------|--------------------------------|
| `status_code`   | uint32 | HTTP response status code      |
| `url`           | string | The URL that was posted to     |
| `response_body` | string | Response body text             |

**Example:**
```
res wh := pod->on_event = webhook->post("https://hooks.example.com/notify");
pod->on_event = log->write_info("webhook returned {wh->status_code}");
```

---

## Source-Only Modules (No Result)

The following modules are event sources only and do not handle events, so
they have no result schema:

- **cron** — Emits `on_schedule` events
- **inotify** — Emits `on_modify`, `on_create`, `on_delete`, `on_move` events
- **public_ip** — Emits `on_same`, `on_different` events
- **timer** — Emits `on_tick` events
