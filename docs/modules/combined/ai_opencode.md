# AI OpenCode Module (`ai_opencode`)

**Type:** Combined (Source + Handler)
**DSL name:** `ai_opencode`
**Library:** `libpod-module-ai_opencode.so`

The OpenCode module wraps the `opencode` CLI to provide AI agent capabilities. Supports session persistence and resume, similar to the Claude Code module.

---

## Events (Source)

| Event | Description | Data |
|-------|-------------|------|
| `on_response` | Fires when a response is received | `text`, `model`, `stop_reason`, `input_tokens`, `output_tokens`, `session_id` |
| `on_chunk` | Fires for each streaming chunk (reserved) | `text` |
| `on_error` | Fires on agent error | `error` |

## Actions (Handler)

| Action | Arguments | Description |
|--------|-----------|-------------|
| `complete(prompt)` | prompt string | One-shot prompt (no history) |
| `chat(message)` | message string | Stateful chat (appends to history) |
| `reset()` | none | Clear conversation history |

---

## Configuration

```yaml
modules:
  ai_opencode:
    enabled: true
    model: "anthropic/claude-sonnet-4-20250514"
    system_prompt: ""
    max_tokens: 0
    session_id: ""
    session_persist: true
    skip_permissions: true
    working_directory: ""
```

---

## DSL Usage

### New session

```
pod agent = ai_opencode->new();
agent->complete("Refactor the database layer to use connection pooling");
```

### Resume a session

```
pod agent = ai_opencode->new("session-xyz789");
agent->chat("Add error handling to the pool manager");
```

### Event-driven pattern

```
pod agent = ai_opencode->new();

# Trigger on schedule
pod nightly = cron_event->new("0 2 * * *");
nightly->on_schedule => ai_opencode->complete("Run the nightly code review on /path/to/project");

# Track responses
agent->on_response => log->write_info("OpenCode [{session_id}]: {text}");
agent->on_error => log->write_error("OpenCode error: {error}");
```

---

## Response Data

| Field | Type | Description |
|-------|------|-------------|
| `text` | string | The response text |
| `model` | string | Model that generated the response |
| `stop_reason` | string | Why generation stopped |
| `input_tokens` | string | Number of input tokens used |
| `output_tokens` | string | Number of output tokens generated |
| `session_id` | string | Session identifier (for resume) |

---

## See Also

- [ai_chat](ai_chat.md) — HTTP API providers (Claude, OpenAI, Gemini, Grok, Ollama)
- [ai_claude_code](ai_claude_code.md) — Claude Code CLI agent
