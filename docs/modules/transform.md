# transform — Data Transformation & Filtering

**Role:** Event Handler
**DSL name:** `transform`

Stateless data transformation and conditional filtering handler. Provides JSON path extraction, regex matching, string case conversion, template rendering, and field-based filtering.

---

## Handler Actions

### `json_extract`
Extract a value from event data using a dot-notation path (e.g. `"headers.Content-Type"`). Walks nested `a{sv}` dicts.

**Parameters:** `(path)` -- string

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `value` | string | String representation of the extracted value |
| `path` | string | The requested path |
| `found` | boolean | Whether the path resolved to a value |

### `regex_extract`
Match a regex pattern against a string found in the event data. Searches `body`, then `message`, then falls back to the first string value.

**Parameters:** `(pattern)` -- string (GLib regex syntax)

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `match` | string | Full regex match (empty if no match) |
| `groups` | string array | Captured groups |
| `matched` | boolean | Whether the pattern matched |

### `to_upper`
Convert a string to uppercase (UTF-8 aware).

**Parameters:** `(text)` -- string

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `value` | string | Uppercase result |

### `to_lower`
Convert a string to lowercase (UTF-8 aware).

**Parameters:** `(text)` -- string

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `value` | string | Lowercase result |

### `template`
Render a template string by replacing `{key}` placeholders with values from the event data dict.

**Parameters:** `(template_string)` -- string

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `value` | string | Rendered template output |

### `filter`
Conditionally pass or block an event based on a field comparison.

**Parameters:** `(field, operator, value)`

| Arg | Type | Description |
|-----|------|-------------|
| `field` | string | Event data field name to test |
| `operator` | string | One of: `==`, `!=`, `contains`, `starts_with`, `ends_with` |
| `value` | string | Expected value to compare against |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `passed` | boolean | Whether the filter condition was met |
| `field` | string | The tested field name |
| `value` | string | The actual field value |

---

## Configuration

```yaml
modules:
  transform:
    enabled: true
```

No module-specific configuration fields. The transform module is stateless.

---

## Example

```
http_event->on_post => transform->json_extract("headers.Authorization");
http_event->on_post => transform->filter("method", "==", "POST");
journal_event->on_entry => transform->regex_extract("Failed password for (\\w+)");
journal_event->on_entry => transform->template("Alert: {message} from {unit}");
```
