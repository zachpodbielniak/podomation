# db_sqlite — SQLite Database

**Role:** Combined (Source + Handler)
**DSL name:** `db_sqlite`

Embedded SQLite database module. As a source, it fires `on_change` when a
subscribed table is modified (INSERT/UPDATE/DELETE via sqlite3_update_hook).
As a handler, it processes SQL queries, executes statements, manages
transactions, and provides SQLite-specific operations like PRAGMA and backup.

---

## Declaration

```
db = db_sqlite->new();
db = db_sqlite->new("/path/to/app.db");
```

The optional constructor argument overrides the `db_path` from config.

---

## Events (Source)

### `on_change`

Fires when a subscribed table is modified (INSERT, UPDATE, or DELETE).

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `table` | `s` | The table that was modified |
| `operation` | `s` | `"INSERT"`, `"UPDATE"`, or `"DELETE"` |
| `rowid` | `x` | The rowid of the affected row |

---

## Handler Actions

### Common (inherited from base)

#### `query`

Execute a SELECT query and return rows.

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `sql` | `s` | yes | SQL query string |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `success` | `b` | Whether the query succeeded |
| `rows` | `av` | Array of row dicts (`a{sv}`) |
| `row_count` | `i` | Number of rows returned |
| `error` | `s` | Error message (only on failure) |

#### `execute`

Execute a non-SELECT statement (INSERT, UPDATE, DELETE, CREATE, etc.).

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `sql` | `s` | yes | SQL statement |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `success` | `b` | Whether the statement succeeded |
| `affected_rows` | `i` | Number of rows affected |
| `error` | `s` | Error message (only on failure) |

#### `execute_script`

Execute multiple SQL statements separated by semicolons.

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `sql` | `s` | yes | SQL script (multiple statements) |

#### `begin` / `commit` / `rollback`

Transaction control. No parameters required.

#### `subscribe`

Subscribe to change notifications for a table.

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `channel` | `s` | yes | Table name to watch |

#### `unsubscribe`

Stop watching a table for changes.

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `channel` | `s` | yes | Table name to stop watching |

### SQLite-Specific

#### `pragma`

Get or set a SQLite PRAGMA value.

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `name` | `s` | yes | PRAGMA name (e.g. `"journal_mode"`) |
| `value` | `s` | no | Value to set (omit for GET) |

**Result:** `a{sv}` — `success`, `value` (for GET), or `error`

#### `table_info`

Return column metadata for a table.

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `table` | `s` | yes | Table name |

**Result:** `a{sv}` — `success`, `columns` (array of column info dicts)

#### `attach`

Attach another SQLite database file.

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `path` | `s` | yes | Path to database file |
| `name` | `s` | yes | Schema name for the attachment |

#### `detach`

Detach a previously attached database.

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `name` | `s` | yes | Schema name to detach |

#### `backup`

Create a backup of the database using the SQLite backup API.

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `path` | `s` | yes | Destination file path |

---

## Configuration

```yaml
modules:
  db_sqlite:
    enabled: true
    db_path: "/var/lib/podomation/app.db"
    wal_mode: true
    busy_timeout_ms: 5000
    foreign_keys: true
```

| Field | Default | Description |
|-------|---------|-------------|
| `db_path` | — | Path to the SQLite database file (required) |
| `wal_mode` | `false` | Enable WAL journal mode for concurrent reads |
| `busy_timeout_ms` | `5000` | Milliseconds to wait when database is locked |
| `foreign_keys` | `false` | Enable PRAGMA foreign_keys enforcement |

---

## Example

```
db = db_sqlite->new();

# Watch the events table for changes
db->subscribe({"channel": "events"});

# Log changes as they happen
db->on_change => log->write_info("table {table} got {operation} on row {rowid}");

# Insert a record when a webhook arrives
web = http_event->new(8080);
web->on_post("/events") => db->execute({"sql": "INSERT INTO events (payload) VALUES ('{body}')"});

# Query and log on a schedule
cron = cron_event->new("*/5 * * * *");
res rows := cron->on_schedule => db->query({"sql": "SELECT COUNT(*) AS total FROM events"});
cron->on_schedule => log->write_info("event count: {rows->rows}");

# Nightly backup
backup_cron = cron_event->new("0 2 * * *");
backup_cron->on_schedule => db->backup({"path": "/var/backups/app.db"});
```
