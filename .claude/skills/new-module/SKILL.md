---
name: new-module
description: Scaffold a new Podomation module (event source, handler, or combined source+handler) end to end — C source files with full introspection, the PodEventKind enum entry, a single-TU unit test, a data/examples config, docs, and build + CLI + LSP verification. Use when the user wants to add a module under modules/, e.g. "add a foo module".
---

# Create a new Podomation module

Podomation modules are self-contained `.so` plugins under `modules/<name>/`.
They are **auto-discovered** by the build (`for dir in modules/*/` in the root
`Makefile`) and loaded at runtime by a directory scan — there is **no central
registry to edit**. The CLI (`list-modules`/`help-module`) and the language
server are **fully dynamic**: they load the built `.so` and call the module's
introspection vfuncs, so completion/hover/help quality is entirely determined by
how completely you implement those vfuncs.

Follow these steps. Replace `<name>` (lowercase snake_case, must equal
`get_name()`), `<Name>` (PascalCase), and `<NAME>` (UPPER) throughout.

## 0. Gather requirements

Confirm with the user (use AskUserQuestion if unclear):

- **Module name** — lowercase snake_case (e.g. `power`, `mqtt_bridge`).
- **Role** — event **source** (emits events), **handler** (callable actions), or
  **combined** (both). This decides the file layout and which interfaces to
  implement.
- **Events** it emits and their payload fields; **handlers** it exposes and their
  params/return fields.
- **Backend** — sysfs/poll, D-Bus, a network client, a library, etc.
- Whether it needs **constructor args** (`<name>->new(arg)`), like `timer`/`gpio`.

## 1. Pick the closest template and copy it

These are the canonical, tested templates — read the matching one in full first:

| Role | Template | Why |
|------|----------|-----|
| Combined (source+handler) | `modules/gpio/`, `modules/power/` | multi-file split; `power` is the fullest worked example (D-Bus + sysfs fallback + every introspection vfunc + edge-triggered events) |
| Source only | `modules/timer/`, `modules/public_ip/`, `modules/cert_monitor/` | single file; constructor args; periodic polling / state-change emission |
| Handler only | `modules/log/`, `modules/system/`, `modules/transform/` | `handle_event` dispatch + param/return introspection |
| Talks to D-Bus | `modules/dbus/` (signals), `modules/power/` (proxies + `g-properties-changed` + method calls) | GDBus setup; `gio-2.0`/`gio-unix-2.0` are already linked for modules |

File layout for a **combined** module (drop `*-source.c` or `*-handler.c` for
single-role modules):

```
modules/<name>/
  pod-<name>-module.h      # G_DECLARE_FINAL_TYPE + pod_module_register
  pod-<name>-private.h     # struct _Pod<Name>Module, shared helper protos, interface _init decls
  pod-<name>-module.c      # GObject boilerplate, PodModule vtable, shared helpers, pod_module_register
  pod-<name>-source.c      # PodEventSource impl (if it emits events)
  pod-<name>-handler.c     # PodEventHandler impl (if it exposes actions)
  Makefile                 # copy verbatim from modules/gpio/Makefile, set MODULE_NAME = <name>
```

The `Makefile` is identical for every module except `MODULE_NAME`:

```make
MODULE_NAME = <name>
MODULE_SO = $(OUTDIR)/libpod-module-$(MODULE_NAME).so
SOURCES = $(wildcard *.c)

.PHONY: all
all: $(MODULE_SO)

$(MODULE_SO): $(SOURCES)
	$(CC) $(MODULE_CFLAGS) -I$(SRCDIR) -shared -fPIC $^ -o $@ $(MODULE_LDFLAGS)
```

## 2. House style (enforced — the build uses `-std=gnu89 -Wall -Wextra -Wformat=2 -Wshadow`)

- SPDX + copyright header on every file (`SPDX-License-Identifier: AGPL-3.0-or-later`).
- C89: declarations at the **top of each block** (no C99 mixed decls), `/* block comments only */`, no `//`.
- 4-space indent, Allman braces (opening brace on its own line).
- Naming: `pod_<name>_module_function` (snake_case), `Pod<Name>Module` (PascalCase).
- Each `.c` starts with `#include <podomation.h>` (defines `PodModule` etc.) then
  the private header. (Standalone-lint errors on the headers are expected — the
  `.c` includes `<podomation.h>` first.)
- Cleanup with `g_clear_object`/`g_clear_pointer`; errors via `GError` out-params;
  no `exit()`/`abort()` in module code.

## 3. Type registration + PodModule vtable (`pod-<name>-module.c`)

```c
G_DEFINE_FINAL_TYPE_WITH_CODE(Pod<Name>Module, pod_<name>_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,  pod_<name>_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_<name>_module_event_handler_init))

G_MODULE_EXPORT GType pod_module_register(void) { return POD_TYPE_<NAME>_MODULE; }
```

Wire the `PodModuleClass` vtable in `class_init`: `get_name` (returns `"<name>"`,
must match the DSL name), `get_description`, `get_config_example`, `get_help`,
`activate`, `deactivate`, `configure`, and — if it takes constructor args —
`create_instance` + `get_constructor_params` (model on `modules/timer/`).
Constructor args arrive as a `GPtrArray` of strings; parse and pass to
`g_object_new`. Use `G_PARAM_CONSTRUCT_ONLY` properties for per-pod config so each
pod gets an isolated instance.

`get_help` must use these section headers (the LSP also parses it as a fallback,
and a test asserts them): `CONFIG`, `CONSTRUCTOR`, `EVENTS (source)`, `HANDLERS`,
`EXAMPLES`, `NOTES`.

You usually do **not** need to touch `src/config/` — `enabled` is not generically
enforced (only a few modules read their config), and unknown `modules.<name>:`
YAML keys are silently ignored. Prefer constructor args + sensible defaults.

## 4. Implement interfaces with the FULL introspection set (this is what powers the LSP/CLI)

Event **source** (`pod-<name>-source.c`), `pod_<name>_module_event_source_init`:
- `start(self, context, error)` — set up the backend, capture a baseline
  **without emitting**, attach a `GSource` (poll) or connect D-Bus signals.
- `stop(self)` — tear down / disconnect / `g_source_destroy`.
- `get_event_kind` — return your `POD_EVENT_KIND_<NAME>` (step 5).
- `get_supported_events` — NULL-terminated **base** event names.
- `get_event_data_fields` — describe each event's `a{sv}` payload fields.
- Emit with `g_signal_emit_by_name(self, "event-fired", name, data)` where `data`
  is a sunk `a{sv}` GVariant. **Store booleans as the strings `"true"`/`"false"`**
  so `where event->x == "true"` works; store numbers as `int32`.

Event **handler** (`pod-<name>-handler.c`), `pod_<name>_module_event_handler_init`:
- `handle_event(self, event_name, event_data, params, result)` — dispatch on
  `event_name` with a `g_strcmp0` chain; read positional args from the `params`
  tuple; return a sunk `a{sv}` via `*result`; on an unknown action `g_warning` and
  return `FALSE` (a test asserts this).
- `get_supported_handlers` — NULL-terminated action names.
- `get_handler_params` — per-action `PodHandlerParamInfo[]` (name/type/desc/required).
- `get_handler_return_fields` — per-action `PodHandlerReturnInfo[]`.

### Parameterized events (`on_foo(N)` / `on_foo("bar")`)

Event routing is pure string matching (`src/core/pod-engine.c:event_name_matches`,
exact → `/regex/` → `*?` glob); the source never sees its bindings. So to support
`x->on_battery_left(20)` the source must **emit the literal canonical string**
`"on_battery_left(20)"` (see `power_emit_battery_thresholds` and the HTTP module's
`on_<method>(<path>)`). The parser canonicalizes a NUMBER arg to its text and a
STRING arg to its unquoted contents. **A bare arg containing a hyphen fails to
lex** — document that users must quote it: `on_profile_changed("power-saver")`.

## 5. Add a PodEventKind (only if it's a source with a new kind)

In `src/pod-enums.h` add `POD_EVENT_KIND_<NAME>` (append before the closing of the
enum, after `CUSTOM`, to preserve existing values) plus a doc line. In
`src/pod-enums.c` add the matching `GEnumValue` row before the `{ 0, NULL, NULL }`
sentinel: `{ POD_EVENT_KIND_<NAME>, "POD_EVENT_KIND_<NAME>", "<name>" }`.
(Handler-only modules can skip this.)

## 6. Unit test (`tests/test-<name>-module.c`)

Auto-built by the `tests/test-*.c` wildcard. `#include` the module `.c` files
directly (single translation unit, like `tests/test-gpio-module.c` /
`tests/test-power-module.c`) — this also exposes static helpers for white-box
testing. Cover, at minimum:

- type registration, `pod_module_register`, parent type, `get_name == "<name>"`,
  `POD_IS_EVENT_SOURCE`/`POD_IS_EVENT_HANDLER` as appropriate;
- `get_supported_events`/`get_supported_handlers` contents + count;
  `get_event_kind`; `get_event_data_fields`; `get_handler_params` +
  `get_handler_return_fields`; `get_constructor_params` + `create_instance`
  (default, with-arg, bad-arg); `get_help` sections; `get_config_example`;
- **handler dispatch**: each action's success path + invalid input + unknown
  action (`g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*")`);
- **source emission / state machine**: connect a recorder to `"event-fired"`
  (an `EventLog` GPtrArray of names — copy the helper from
  `tests/test-power-module.c`) and assert exact event names fire on transitions,
  including **edge cases**: baseline does not emit, no-change does not re-fire,
  boundary/threshold crossings, gating conditions, and re-arm after recovery.

Run one test binary directly: `./build/debug/tests/test-<name>-module`.

## 7. Example + docs

- `data/examples/<name>.yaml` — model on `data/examples/gpio-button.yaml`. Put
  `build/debug/modules` first in `module_paths`. Show pod declaration, event
  bindings, handler calls, and a `modules.<name>: enabled: true` block.
- `docs/modules/<name>.org` — model on `docs/modules/gpio.org` /
  `docs/modules/power.org` (Role/DSL name, Declaration, Events, Handler Actions,
  Configuration/Requirements, Example; `:CUSTOM_ID:` anchors; `=monospace=`).
- `docs/modules/README.org` — add one row to the Sources / Handlers / **Combined**
  table.
- `README.md` — bump the module count and the role-section list.
- `CLAUDE.md` — add `<name>` to the Sources / Handlers / Combined list under
  "Module Names".

## 8. Build and verify (run all of these)

```bash
make DEBUG=1 modules                                   # builds lib + the new .so, no warnings
./build/debug/tests/test-<name>-module                 # or: make DEBUG=1 test  (full suite)
make DEBUG=1 binary lsp                                 # CLI + language server

./build/debug/podomation -M build/debug/modules list-modules | grep <name>
./build/debug/podomation -M build/debug/modules help-module <name>
./build/debug/podomation --config=data/examples/<name>.yaml -M build/debug/modules validate
./build/debug/podomation --config=data/examples/<name>.yaml -M build/debug/modules simulate   # binding topology
```

- `list-modules` should show the correct **role** (source / handler / **dual**).
- LSP completion is automatic; sanity-check by confirming `help-module` lists your
  events and handlers (the LSP reads the same introspection vfuncs). For a deeper
  check, drive the LSP over stdio: `initialize` → `initialized` → `didOpen` a
  `.pod` doc → `textDocument/completion` after `<name>->on_` and `<name>->` and
  confirm your events/handlers come back.
- If a source touches real hardware/services, do a brief `run` to confirm it
  starts cleanly and captures a baseline without emitting on startup.

## Definition of done — checklist

- [ ] `modules/<name>/` builds to `build/debug/modules/libpod-module-<name>.so` with no warnings.
- [ ] All required interface + introspection vfuncs implemented (events, handlers, **and** their `*_params`/`*_data_fields`/`*_return_fields`).
- [ ] `get_help` has CONFIG/CONSTRUCTOR/EVENTS/HANDLERS/EXAMPLES/NOTES.
- [ ] `POD_EVENT_KIND_<NAME>` added in both `pod-enums.h` and `pod-enums.c` (sources).
- [ ] `tests/test-<name>-module.c` passes, including emission/edge-case tests; full `make DEBUG=1 test` is green.
- [ ] `data/examples/<name>.yaml` validates and `simulate` shows the expected bindings.
- [ ] `list-modules` (correct role) and `help-module <name>` look right; LSP completes events + handlers.
- [ ] `docs/modules/<name>.org` + `README.org` row + `README.md` count + `CLAUDE.md` list updated.
