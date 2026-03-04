# AI Chat Module (`ai_chat`)

**Type:** Combined (Source + Handler)
**DSL name:** `ai_chat`
**Library:** `libpod-module-ai_chat.so`

The AI chat module provides access to HTTP API-based AI providers (Claude, OpenAI, Gemini, Grok, Ollama). Supports stateful conversations with history, one-shot completions, and streaming.

---

## Events (Source)

| Event | Description | Data |
|-------|-------------|------|
| `on_response` | Fires when a response is received | `text`, `model`, `stop_reason`, `input_tokens`, `output_tokens` |
| `on_chunk` | Fires for each streaming chunk (reserved) | `text` |
| `on_error` | Fires on provider error | `error` |

## Actions (Handler)

| Action | Arguments | Description |
|--------|-----------|-------------|
| `complete(prompt)` | prompt string | One-shot completion (no history) |
| `chat(message)` | message string | Stateful chat (appends to history) |
| `reset()` | none | Clear conversation history |

---

## Configuration

```yaml
modules:
  ai_chat:
    enabled: true
    provider: "claude"           # claude, openai, gemini, grok, ollama
    api_key: "${ANTHROPIC_API_KEY}" # supports ${ENV_VAR} expansion
    model: "claude-sonnet-4-20250514"
    system_prompt: "You are a helpful assistant."
    max_tokens: 4096             # 0 = provider default
    stream: false                # streaming (reserved)
    base_url: ""                 # custom API base URL (empty = default)
```

### Providers

| Provider | Config value | Notes |
|----------|-------------|-------|
| Anthropic Claude | `claude` or `anthropic` | Requires `api_key` |
| OpenAI | `openai` | Requires `api_key` |
| Google Gemini | `gemini` or `google` | Requires `api_key` |
| xAI Grok | `grok` or `xai` | Requires `api_key` |
| Ollama | `ollama` | Local, no API key. Use `base_url` for custom host |

---

## DSL Usage

```
# Create an AI chat instance
pod ai = ai_chat->new();

# One-shot completion (no history)
ai->complete("Summarize this log entry: {body}");

# Stateful conversation
ai->chat("Hello, how are you?");

# Reset conversation history
ai->reset();
```

### Event-driven pattern

```
# Respond to HTTP requests with AI
pod api = http_event->new("/api/ask", "POST");
api->on_post => ai_chat->complete("{body}");

# Log AI responses
pod ai = ai_chat->new();
ai->on_response => log->write_info("AI said: {text}");
ai->on_error => log->write_error("AI error: {error}");
```

### Result capture

```
res answer := trigger->on_event => ai_chat->complete("What is 2+2?");
if answer->stop_reason == "end_turn" {
    trigger->on_event => print->string_line("Answer: {answer->text}");
}
```

---

## Response Data

| Field | Type | Description |
|-------|------|-------------|
| `text` | string | The response text |
| `model` | string | Model that generated the response |
| `stop_reason` | string | Why generation stopped (`end_turn`, `max_tokens`, etc.) |
| `input_tokens` | string | Number of input tokens used |
| `output_tokens` | string | Number of output tokens generated |

---

## See Also

- [ai_claude_code](ai_claude_code.md) — Claude Code CLI agent
- [ai_opencode](ai_opencode.md) — OpenCode CLI agent
