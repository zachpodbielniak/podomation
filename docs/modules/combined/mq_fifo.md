# mq_fifo — Unix FIFO Message Queue

**Role:** Combined (Source + Handler)
**DSL name:** `mq_fifo`

Uses Unix named pipes (FIFOs) for local inter-process messaging. Each "topic"
maps to a FIFO file at `{fifo_dir}/{topic}`. As a source, it fires
`on_message` when data arrives. As a handler, it publishes messages by writing
to the FIFO.

This is ideal for integrating shell scripts and local processes with
podomation — any program that can `echo` into a file can push events.

---

## Events (Source)

### `on_message`

Fires when a message is received on a subscribed FIFO. In line-delimited mode
(the default), each newline-terminated line is a separate message. In raw mode,
each `read()` result is emitted as-is.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `topic` | `s` | The topic (FIFO name) the message arrived on |
| `payload` | `s` | Message content |

---

## Handler Actions

### `publish`

Write a message to a FIFO topic.

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `topic` | `s` | yes | Topic (FIFO name) to write to |
| `payload` | `s` | no | Message payload |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `success` | `b` | Whether the write succeeded |
| `topic` | `s` | Topic written to |
| `error` | `s` | Error message (only present on failure) |

---

## Configuration

```yaml
modules:
  mq_fifo:
    enabled: true
    fifo_dir: "/tmp/podomation-fifo"
    line_delimited: true
    create_on_subscribe: true
```

| Field | Default | Description |
|-------|---------|-------------|
| `fifo_dir` | `"/tmp/podomation-fifo"` | Directory where FIFO files are created |
| `line_delimited` | `true` | Treat each newline-terminated line as a separate message |
| `create_on_subscribe` | `true` | Create the FIFO via `mkfifo` if it doesn't exist |

---

## How It Works

1. **Connect** creates the `fifo_dir` directory if it doesn't exist.
2. **Subscribe** creates a FIFO at `{fifo_dir}/{topic}` (if `create_on_subscribe`
   is enabled) and opens it `O_RDWR | O_NONBLOCK`. A GIOChannel watch fires
   `on_message` whenever data arrives.
3. **Publish** opens the FIFO `O_WRONLY | O_NONBLOCK` and writes the payload.
   In line-delimited mode, a trailing newline is appended automatically.

The FIFO is opened `O_RDWR` (not `O_RDONLY`) so it remains open even when
no writer is connected, avoiding EOF/POLLHUP cycling.

---

## Shell Integration

Any process that can write to a file can push events into podomation:

```bash
# Send a message to the "commands" topic
echo "deploy app-v2.1" > /tmp/podomation-fifo/commands

# Pipe output from a script
my-monitor.sh | while read line; do
    echo "$line" > /tmp/podomation-fifo/alerts
done
```

---

## Example

```
fifo = mq_fifo->new();

# React to messages from a shell script
fifo->on_message => print->string_line("FIFO: {payload}");

# Forward FIFO messages to a log
fifo->on_message => log->write_info("fifo/{topic}: {payload}");
```

### Constructor argument

The first constructor argument overrides `fifo_dir`:

```
fifo = mq_fifo->new("/run/myapp/events");
```
