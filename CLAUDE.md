# Podomation -- Claude Code Instructions

## Project Overview

Podomation is a modular, event-driven automation engine. C codebase on GLib/GObject.

## Build & Test

```bash
make DEBUG=1          # Debug build -> build/debug/
make                  # Release build -> build/release/
make test             # Run all tests
make test-verbose     # Verbose test output
make DEBUG=1 test     # Debug tests
```

Output: `build/release/` or `build/debug/` (with `DEBUG=1`).

## Code Style

- **C standard:** `-std=gnu89` (K&R-style declarations, no C99 features like `//` comments or mixed declarations)
- **Indentation:** 4 spaces, no tabs
- **Braces:** Allman style (opening brace on its own line)
- **Naming:** `pod_module_function_name` (snake_case), `PodModuleName` (PascalCase for types)
- **GObject conventions:** standard GLib/GObject patterns (G_DEFINE_TYPE, properties, signals, dispose/finalize)
- **Comments:** `/* C89 block comments only */` -- no `//` line comments
- **License header:** Every source file needs SPDX and copyright

## Architecture

```
src/
  core/       - Engine, binding, pod, scope (the runtime)
  dsl/        - Lexer, parser, AST, interpolation
  config/     - YAML config loading, C config compilation
  module/     - Module manager, base PodModule class
  interfaces/ - PodEventSource, PodEventHandler, PodLifecycleHook
  secrets/    - Secret store integration
modules/      - Built-in module implementations (.so plugins)
tests/        - Unit tests (GLib test framework)
deps/         - Bundled libraries (yaml-glib, crispy, mcp-glib, ai-glib)
```

## DSL Syntax (Current)

```
pod name = module->constructor(args);
name->event => handler->function(args);
res result := name->event => handler->function(args);
handler1->func(args) | handler2->func("{pipe->field}");
if result->prop == "value" { ... } else { ... }
```

**Important:** The DSL uses `->` for member access and `=>` for binding. Module names are snake_case (e.g., `timer_event`, `http_event`, `public_ip_event`).

## Testing

Tests use GLib's test framework (`g_test_*`). Test files are in `tests/` and named `test-*.c`.

```bash
make test                           # Run all
./build/debug/tests/test-dsl-pipe   # Run specific test binary
```

## Key Files

| File | Purpose |
|------|---------|
| `src/core/pod-engine.c` | Main engine -- binding dispatch, pipe execution, lifecycle |
| `src/dsl/pod-dsl-parser.c` | Recursive descent parser |
| `src/dsl/pod-dsl-lexer.c` | Tokenizer |
| `src/core/pod-interpolation.c` | `{result->prop}` and `{pipe->field}` resolution |
| `src/core/pod-binding.c` | Runtime binding object |
| `src/core/pod-pod.c` | Pod instance object |
| `src/core/pod-scope.c` | Variable/result scope |
| `src/config/pod-config.c` | YAML config loading |

## Conventions

- Modules are `.so` shared objects loaded at runtime from `module_paths`
- Each module exports a `pod_module_register` symbol returning a GType
- Module DSL names (e.g., `timer_event`) may differ from YAML config keys (e.g., `timer`)
- Use `g_autoptr`, `g_clear_pointer`, `g_clear_object` for cleanup
- Error handling via `GError` out-parameters
- No `exit()` or `abort()` in library code -- propagate errors up

## PodModuleClass Virtual Methods

| Method | Purpose | ABI slot |
|--------|---------|----------|
| `activate` | Activate the module | core |
| `deactivate` | Deactivate the module | core |
| `get_name` | Return module name (e.g., "timer_event") | core |
| `get_description` | One-line description | core |
| `configure` | Apply runtime config | core |
| `create_instance` | DSL constructor (`module->new(args)`) | core |
| `get_dependencies` | NULL-terminated array of dependency names | added |
| `get_config_example` | YAML config snippet for `--generate-config --modules` | added |
| `get_help` | Full help text for `help-module` subcommand | added |
| padding[4] | Reserved for future ABI-compatible additions | remaining |

When adding a new virtual method, consume one padding slot and update this table.

## CLI Subcommands

| Command | Purpose |
|---------|---------|
| `run` | Start the engine (default) |
| `validate` | Check config + DSL without starting |
| `list-modules` | Show all loaded modules with role and description |
| `help-module <name>` | Print detailed help for a specific module |
| `admin <cmd>` | Send JSON-RPC to running engine |
| `replay` | Replay events from event store |

## Writing DSL Examples

**CRITICAL: Always verify DSL syntax against `data/examples/*.yaml` files.** Never write DSL from memory. The example files are tested and correct. Common mistakes to avoid:
- Using PascalCase (wrong: `TimerEvent.New()`) instead of lowercase (`timer_event->new()`)
- Using `.` instead of `->` for member access
- Inventing syntax that doesn't exist (e.g., `pod "name":` blocks)

## Git Commits

Use Conventional Commits: `feat:`, `fix:`, `docs:`, `test:`, `chore:`, `refactor:`
