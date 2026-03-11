# text — Text Processing & Utilities

**Role:** Handler only
**DSL name:** `text`

A comprehensive text utility module for event pipelines. Provides extraction, statistics, validation, transformation, encoding, hashing, format conversion, and formatting handlers — everything commonly needed when processing text payloads.

All handlers accept the input text as the first parameter, **or** fall back to searching `event_data` for a string value (checking keys `body`, then `message`, then the first string value found). This means handlers work equally well inline with literal strings or bound directly to event data.

---

## Handler Groups

### Extraction

Return an array of all matches found in the input text.

**Return shape:** `{value (JSON array string), first (string), count (int), found (bool)}`

| Handler | Description |
|---------|-------------|
| `extract_emails(text)` | All RFC 5322-style email addresses |
| `extract_urls(text)` | All `http://` and `https://` URLs |
| `extract_ips(text)` | All IPv4 addresses |
| `extract_numbers(text)` | All integers, decimals, and scientific notation numbers |

**Example:**
```pod
res emails := alert->on_fire => text->extract_emails("{body}");
alert->on_fire => log->write_info("emails found: {emails->count}, first: {emails->first}");
```

---

### Statistics

Count things in the input text.

**Return shape:** `{count (int), value (string of count)}`

| Handler | Parameters | Description |
|---------|-----------|-------------|
| `word_count(text)` | text | Count words (Unicode-aware tokenisation) |
| `line_count(text)` | text | Count lines (empty string → 0) |
| `char_count(text)` | text | Count Unicode characters |
| `count_occurrences(text, needle)` | text, needle | Count non-overlapping occurrences of a substring |

**Example:**
```pod
res wc := webhook->on_post => text->word_count("{body}");
webhook->on_post => log->write_info("body has {wc->count} words");
```

---

### Validation

Test a property of the text.

**Return shape:** `{result (bool), value ("true"/"false")}`

| Handler | Parameters | Description |
|---------|-----------|-------------|
| `contains(text, needle)` | text, needle | True if needle appears anywhere in text |
| `starts_with(text, prefix)` | text, prefix | True if text begins with prefix |
| `ends_with(text, suffix)` | text, suffix | True if text ends with suffix |
| `is_json(text)` | text | True if text is valid JSON |
| `is_email(text)` | text | True if text is a valid email address |

**Example:**
```pod
res check := api->on_post => text->starts_with("{path}", "/api/v2/");
if check->result == "true" {
    api->on_post => log->write_info("v2 API call");
};
```

---

### Transform

Modify or restructure the text.

**Return shape:** `{value (string)}` unless noted.

| Handler | Parameters | Description |
|---------|-----------|-------------|
| `truncate(text, max[, suffix])` | text, max (int), suffix (default `"..."`) | Truncate to max Unicode characters |
| `slugify(text)` | text | Convert to a URL-friendly lowercase slug |
| `split(text[, delimiter])` | text, delimiter (default `","`) | Split into parts; returns `{value (JSON array), count, parts (strv)}` |
| `first_line(text)` | text | Return only the first line |
| `last_line(text)` | text | Return only the last line |
| `sort_lines(text)` | text | Sort lines alphabetically |
| `unique_lines(text)` | text | Remove duplicate lines (preserves order) |
| `indent(text[, spaces])` | text, spaces (default `4`) | Prefix each line with N spaces |
| `repeat(text, count)` | text, count | Concatenate text with itself N times |
| `reverse(text)` | text | Reverse Unicode characters |

**Examples:**
```pod
# Slug for a URL segment
res slug := event->on_data => text->slugify("{title}");

# Truncate a summary for a notification
res preview := event->on_data => text->truncate("{body}", "200", "…");

# Split a comma-separated tag list
res tags := event->on_data => text->split("{tag_list}", ",");
event->on_data => log->write_info("first tag: {tags->parts[0]}, total: {tags->count}");
```

---

### Encoding

Encode and decode text using standard schemes.

**Return shape:** `{value (string)}`

| Handler | Parameters | Description |
|---------|-----------|-------------|
| `base64_encode(text)` | text | Encode text to Base64 |
| `base64_decode(text)` | text | Decode Base64 to plain text |
| `url_encode(text)` | text | Percent-encode for use in URLs |
| `url_decode(text)` | text | Decode percent-encoded URL text |

**Example:**
```pod
# Encode a bearer token payload
res encoded := auth->on_login => text->base64_encode("{payload}");
```

---

### Hashing

Compute cryptographic digests. Returns lowercase hex strings.

**Return shape:** `{value (hex string)}`

| Handler | Parameters | Description |
|---------|-----------|-------------|
| `hash_sha256(text)` | text | SHA-256 hex digest |
| `hash_md5(text)` | text | MD5 hex digest |
| `hash_sha1(text)` | text | SHA-1 hex digest |

**Example:**
```pod
# Verify a webhook signature
res sig := webhook->on_post => text->hash_sha256("{body}");
if sig->value == "{headers.X-Hub-Signature-256}" {
    webhook->on_post => log->write_info("signature OK");
};
```

---

### Format Conversion

Convert between data formats.

**Return shape:** `{value (string), ok (bool)}`

| Handler | Parameters | Description |
|---------|-----------|-------------|
| `json_to_yaml(text)` | text | Convert JSON to block-style YAML |
| `yaml_to_json(text)` | text | Convert YAML to JSON |
| `csv_to_json(text)` | text | CSV → JSON array of objects (first row = headers) |
| `json_to_csv(text)` | text | JSON array of objects → CSV |
| `html_strip(text)` | text | Remove HTML tags; decode common entities |

**Examples:**
```pod
# Accept YAML config payload and normalise to JSON
res j := api->on_post => text->yaml_to_json("{body}");
if j->ok == "true" {
    api->on_post => log->write_info("parsed config: {j->value}");
};

# Strip HTML from an email body before storing
res clean := email->on_receive => text->html_strip("{body}");
```

**Notes on CSV parsing:**
- Follows RFC 4180: quoted fields, `""` to escape a literal `"`, CRLF or LF line endings.
- The first row is always treated as the header row.
- `json_to_csv` requires a JSON array of objects with consistent keys.

---

### Formatting

**Return shape:** `{value (string)}`

| Handler | Parameters | Description |
|---------|-----------|-------------|
| `format_bytes(text)` | text (integer string) | Human-readable byte size (e.g. `"1048576"` → `"1 MB"`) |

Units: B, KB, MB, GB, TB, PB.

**Example:**
```pod
res size := metrics->on_report => text->format_bytes("{disk_used}");
metrics->on_report => log->write_info("disk used: {size->value}");
```

---

## Configuration

```yaml
text:
  enabled: true
```

No additional configuration is required. The module has no persistent state.

---

## Full Example

```pod
# Pipeline: receive an HTTP webhook, validate and process its JSON body

pod api = http->new(8080);

# Validate the body is actually JSON before doing anything
res body_check := api->on_post => text->is_json("{body}");

if body_check->result == "true" {
    # Hash the body to verify the HMAC signature
    res sig := api->on_post => text->hash_sha256("{body}");

    # Extract any email addresses mentioned in the payload
    res found_emails := api->on_post => text->extract_emails("{body}");
    api->on_post => log->write_info(
        "emails: {found_emails->count}, first: {found_emails->first}"
    );

    # Convert the JSON body to YAML for a downstream legacy system
    res as_yaml := api->on_post => text->json_to_yaml("{body}");
    if as_yaml->ok == "true" {
        api->on_post => network->http_post(
            "https://legacy.internal/ingest",
            "{as_yaml->value}"
        );
    };
} on_error {
    api->on_post => log->write_warning("invalid payload: {error}");
};
```

---

## Notes

- **Event data fallback:** If the first parameter is omitted, all handlers search `event_data` for a string to use as input — checking keys `body`, `message`, then the first string value found. This lets handlers bind cleanly to event data without extra extraction steps.
- **UTF-8 safety:** `char_count`, `truncate`, `slugify`, and `reverse` are Unicode-aware. Other handlers work on raw bytes but are safe for valid UTF-8 input.
- **`extract_*` results:** The `value` field is a JSON-encoded array string for easy forwarding to downstream systems.
- **Security note:** `hash_md5` and `hash_sha1` are provided for compatibility; prefer `hash_sha256` for security-sensitive uses.
