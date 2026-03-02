# inotify_event — Filesystem Watcher

**Role:** Event Source
**DSL name:** `inotify_event`

Watches a file or directory using Linux inotify and fires events when it changes.

---

## Declaration

```
watcher = inotify_event->new("/etc/myapp/config.yaml");
```

The constructor takes the path to watch (file or directory).

---

## Events

### `on_modify`

A watched file was modified.

### `on_create`

A file was created inside the watched directory.

### `on_delete`

A watched file or directory entry was deleted.

### `on_move`

A file was moved (renamed) inside the watched directory.

**Event data** (all events): `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `path` | `s` | Path that triggered the event |
| `event_type` | `s` | One of `"modify"`, `"create"`, `"delete"`, `"move"` |
| `other_path` | `s` | Destination path (move events only) |

---

## Configuration

No global config fields. The watch path is set via the constructor argument.

---

## Example

```
# Reload app config when it changes
cfg_watch = inotify_event->new("/etc/myapp/config.yaml");
cfg_watch->on_modify => system->execute("systemctl reload myapp");

# Log new files in an upload directory
uploads = inotify_event->new("/var/uploads");
uploads->on_create => log->write_info("new upload");
```
