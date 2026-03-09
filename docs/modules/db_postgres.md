# db_postgres — PostgreSQL Database

**Role:** Combined (Source + Handler)
**DSL name:** `db_postgres`

PostgreSQL database module using libpq. As a source, it fires `on_change`
when a LISTEN/NOTIFY notification arrives on a subscribed channel. As a
handler, it processes SQL queries, executes statements, manages transactions,
and provides PostgreSQL-specific operations like LISTEN/NOTIFY, prepared
statements, and COPY.

---

## Declaration

```
pg = db_postgres->new();
```

Connection details come from config fields or environment variables.

---

## Events (Source)

### `on_change`

Fires when a NOTIFY arrives on a subscribed channel. Uses a custom GSource
that watches the PQsocket() file descriptor for async delivery.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `channel` | `s` | The channel name that fired |
| `payload` | `s` | The notification payload (may be empty) |
| `pid` | `i` | Backend PID that sent the notification |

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

Subscribe to a PostgreSQL channel (issues `LISTEN channel`).

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `channel` | `s` | yes | Channel name to listen on |

#### `unsubscribe`

Unsubscribe from a channel (issues `UNLISTEN channel`).

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `channel` | `s` | yes | Channel name to stop listening on |

### PostgreSQL-Specific

#### `listen` / `unlisten`

Aliases for `subscribe` and `unsubscribe`. Same parameters.

#### `notify`

Send a NOTIFY to a channel with an optional payload.

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `channel` | `s` | yes | Channel to notify |
| `payload` | `s` | no | Payload string |

#### `prepare`

Create a named prepared statement.

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `name` | `s` | yes | Statement name |
| `sql` | `s` | yes | SQL with `$1`, `$2`, ... placeholders |

#### `execute_prepared`

Execute a previously prepared statement.

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `name` | `s` | yes | Statement name |
| `params` | `as` | no | Array of parameter values |

#### `table_info`

Return column metadata from `information_schema.columns`.

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `table` | `s` | yes | Table name |

**Result:** `a{sv}` — `success`, `columns` (array of column info dicts)

#### `copy_from`

Bulk-load data using PostgreSQL COPY protocol.

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `table` | `s` | yes | Target table |
| `data` | `s` | yes | Tab-separated row data |

#### `copy_to`

Export table data using PostgreSQL COPY protocol.

**Parameters:** `a{sv}`

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `table` | `s` | yes | Source table |

**Result:** `a{sv}` — `success`, `data` (tab-separated string)

---

## Configuration

Connection can be specified as a full connection string or individual fields.
Individual fields are ignored if `connection_string` is set.

```yaml
modules:
  db_postgres:
    enabled: true
    host: "localhost"
    port: 5432
    dbname: "myapp"
    user: "appuser"
    password: "secret"
    sslmode: "prefer"
```

Or with a full connection string:

```yaml
modules:
  db_postgres:
    enabled: true
    connection_string: "host=localhost port=5432 dbname=myapp user=appuser password=secret"
```

| Field | Default | Description |
|-------|---------|-------------|
| `connection_string` | — | Full libpq connection string (overrides individual fields) |
| `host` | `"localhost"` | PostgreSQL server hostname |
| `port` | `5432` | PostgreSQL server port |
| `dbname` | — | Database name |
| `user` | — | Authentication username |
| `password` | — | Authentication password |
| `sslmode` | `"prefer"` | SSL mode (`disable`, `prefer`, `require`, etc.) |

---

## Example

```
pg = db_postgres->new();

# Listen for notifications on the "orders" channel
pg->subscribe({"channel": "orders"});

# Log incoming notifications
pg->on_change => log->write_info("channel={channel} payload={payload}");

# Forward order notifications to a webhook
pg->on_change => webhook->post("https://api.example.com/order-hook");

# Insert a record from an HTTP endpoint
web = http_event->new(8080);
web->on_post("/orders") => pg->execute({"sql": "INSERT INTO orders (data) VALUES ('{body}')"});

# Query order stats on a schedule
cron = cron_event->new("0 * * * *");
res stats := cron->on_schedule => pg->query({"sql": "SELECT COUNT(*) AS total, SUM(amount) AS revenue FROM orders WHERE created_at > NOW() - INTERVAL '1 hour'"});
cron->on_schedule => log->write_info("hourly orders: {stats->rows}");

# Use prepared statements for repeated queries
pg->prepare({"name": "get_order", "sql": "SELECT * FROM orders WHERE id = $1"});
```
