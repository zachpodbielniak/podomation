# mq_mqueue — POSIX Message Queue

**Role:** Combined (Source + Handler)
**DSL name:** `mq_mqueue`

Uses POSIX message queues (`mqueue.h`) for local inter-process messaging.
Each "topic" maps to a queue named `{queue_prefix}_{topic}`. As a source,
it fires `on_message` when a message arrives. As a handler, it publishes
messages to a queue.

POSIX message queues provide true queue semantics (messages stay until
consumed), configurable depth and size limits, and priority support. On
Linux, `mqd_t` is a file descriptor, so the module integrates directly with
the GLib main loop via `g_unix_fd_add()`.

---

## Events (Source)

### `on_message`

Fires when a message is received on a subscribed queue.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `topic` | `s` | The topic the message was received on |
| `payload` | `s` | Message payload as a string |

---

## Handler Actions

### `publish`

Send a message to a queue.

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `topic` | `s` | yes | Topic (queue name suffix) to publish to |
| `payload` | `s` | no | Message payload |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `success` | `b` | Whether the publish succeeded |
| `topic` | `s` | Topic published to |
| `error` | `s` | Error message (only present on failure) |

---

## Configuration

```yaml
modules:
  mq_mqueue:
    enabled: true
    queue_prefix: "/podomation"
    max_msg_size: 4096
    max_msgs: 10
    create_on_subscribe: true
```

| Field | Default | Description |
|-------|---------|-------------|
| `queue_prefix` | `"/podomation"` | Prefix for queue names (e.g. `/podomation_mytopic`) |
| `max_msg_size` | `4096` | Maximum message size in bytes |
| `max_msgs` | `10` | Maximum number of queued messages |
| `create_on_subscribe` | `true` | Create the queue if it doesn't exist on subscribe |

---

## How It Works

1. **Connect** stores the queue prefix and marks the broker as connected.
2. **Subscribe** opens the queue with `mq_open(O_RDONLY | O_NONBLOCK)`,
   optionally creating it with `O_CREAT`. A watch on the file descriptor
   fires `on_message` whenever a message arrives.
3. **Publish** opens the queue with `mq_open(O_WRONLY | O_CREAT | O_NONBLOCK)`
   and sends the payload via `mq_send()`.

---

## System Configuration

POSIX mqueues have system-wide limits. On Linux, check and adjust:

```bash
# Current limits
cat /proc/sys/fs/mqueue/msg_max        # max messages per queue (default: 10)
cat /proc/sys/fs/mqueue/msgsize_max    # max message size (default: 8192)
cat /proc/sys/fs/mqueue/queues_max     # max number of queues

# Raise if needed (requires root)
echo 256 > /proc/sys/fs/mqueue/msg_max
```

The mqueue filesystem is mounted at `/dev/mqueue`. You can inspect queues there:

```bash
ls /dev/mqueue/
cat /dev/mqueue/podomation_mytopic   # shows queue stats
```

---

## Shell Integration

Any process that links against `-lrt` can use POSIX mqueues. For quick testing,
use Python:

```python
import posix_ipc
mq = posix_ipc.MessageQueue("/podomation_commands", posix_ipc.O_WRONLY)
mq.send("deploy app-v2.1")
mq.close()
```

Or from C:

```c
#include <mqueue.h>
mqd_t mq = mq_open("/podomation_commands", O_WRONLY);
mq_send(mq, "deploy app-v2.1", 15, 0);
mq_close(mq);
```

---

## Example

```
mq = mq_mqueue->new();

# React to messages from other processes
mq->on_message => print->string_line("Queue: {payload}");

# Forward queue messages to a webhook
mq->on_message => webhook->post("https://api.example.com/events");
```

### Constructor argument

The first constructor argument overrides `queue_prefix`:

```
mq = mq_mqueue->new("/myapp");
```
