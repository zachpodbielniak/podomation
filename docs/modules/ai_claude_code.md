# AI Claude Code Module (`ai_claude_code`)

**Type:** Combined (Source + Handler)
**DSL name:** `ai_claude_code`
**Library:** `libpod-module-ai_claude_code.so`

The Claude Code module wraps the `claude` CLI to provide AI agent capabilities with full tool use, file editing, and command execution. Supports session persistence and resume.

---

## Events (Source)

| Event | Description | Data |
|-------|-------------|------|
| `on_response` | Fires when a response is received | `text`, `model`, `stop_reason`, `input_tokens`, `output_tokens`, `session_id`, `cost_usd` |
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
  ai_claude_code:
    enabled: true
    model: "sonnet"              # opus, sonnet, haiku
    system_prompt: ""            # custom system prompt
    max_tokens: 0                # 0 = default
    session_id: ""               # resume a specific session
    session_persist: true        # persist sessions across invocations
    skip_permissions: true       # skip interactive permission prompts
    working_directory: ""        # working directory for the agent
```

---

## DSL Usage

### New session

```
pod agent = ai_claude_code->new();
agent->complete("Fix the failing test in src/main.c");
```

### Resume a session

The constructor argument is the session ID to resume:

```
pod agent = ai_claude_code->new("session-abc123");
agent->chat("Now also add a test for the edge case");
```

### Event-driven agent

```
pod agent = ai_claude_code->new();

# Trigger agent on file changes
pod watcher = inotify_event->new("/path/to/project/src");
watcher->on_modify => ai_claude_code->complete("A file was modified: {path}. Review it for issues.");

# Log agent responses with session tracking
agent->on_response => log->write_info("Agent [{session_id}]: {text} (cost: ${cost_usd})");
agent->on_error => log->write_error("Agent error: {error}");
```

### Result capture with session resume

```
# First interaction — capture session_id
res first := trigger->on_event => ai_claude_code->complete("Set up the project structure");

# Use captured session_id for follow-up (in a separate pod)
pod followup = ai_claude_code->new("{first->session_id}");
followup->chat("Now add the test suite");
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
| `cost_usd` | string | Estimated cost in USD |

---

## See Also

- [ai_chat](ai_chat.md) — HTTP API providers (Claude, OpenAI, Gemini, Grok, Ollama)
- [ai_opencode](ai_opencode.md) — OpenCode CLI agent
