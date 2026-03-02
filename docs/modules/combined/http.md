# http_event — HTTP Server

**Role:** Combined (Source + Handler)
**DSL name:** `http_event`

Runs an embedded libsoup HTTP server. As a source, it fires events for each incoming
request, routing by method and path. As a handler, it sends responses back to the
pending request.

---

## Declaration

```
web = http_event->new(8080);
```

The constructor takes the **port number** to listen on.

---

## Events (Source)

Events are named by HTTP method, with the request path as an optional parameter:

```
# Any GET request
web->on_get => ...

# GET /status specifically
web->on_get("/status") => ...

# POST /api/data
web->on_post("/api/data") => ...
```

Supported method events: `on_get`, `on_post`, `on_put`, `on_delete`, `on_patch`, `on_head`, `on_options`

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `method` | `s` | HTTP method (e.g. `"GET"`) |
| `path` | `s` | Request path |
| `query` | `s` | Raw query string |
| `query_params` | `a{ss}` | Parsed query parameters |
| `headers` | `a{ss}` | Request headers |
| `body` | `s` | Raw request body |
| `json_body` | `v` | Parsed JSON body (if `enable_body_parsing` is set) |

---

## Handler Actions

Handler actions write the HTTP response back to the client. They must be bound to
the same request event to respond to it.

### `serve_text`

Respond with a plain text (or custom content-type) body.

**Parameters:** `a{sv}`

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `text` | `s` | `""` | Response body |
| `content-type` | `s` | `"text/plain"` | MIME type |

**Result:** `a{sv}` with `body`, `content-type`, `status` (200)

### `serve_file`

Read a file from disk and serve it.

**Parameters:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `path` | `s` | Absolute path to the file |

Content-Type is guessed from the file extension and contents.

### `serve_directory`

Generate an HTML directory listing.

**Parameters:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `path` | `s` | Absolute path to the directory |

---

## Configuration

```yaml
modules:
  http:
    default_port: 8080
    bind_address: "0.0.0.0"
    auth_user: ""             # Basic auth username (optional)
    auth_pass: ""             # Basic auth password (optional)
    enable_body_parsing: false  # Parse JSON bodies into json_body
```

If `auth_user` is set, all requests must include a valid `Authorization: Basic ...` header
or a `401 Unauthorized` response is returned automatically.

---

## Example

```
web = http_event->new(8080);

# Simple status endpoint
web->on_get("/status") => http_event->serve_text("OK");

# Serve static files
web->on_get("/docs") => http_event->serve_directory("/var/www/docs");

# Trigger an action on a POST webhook
web->on_post("/deploy") => system->execute("./deploy.sh");
```
