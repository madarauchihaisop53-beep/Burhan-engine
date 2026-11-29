# ADR 0001 — A single JSON command bridge between UI, AI and engine

- **Status:** accepted
- **Context:** milestone 1

## Problem

Three very different callers need to change engine state: the Compose editor, the AI agent, and
future tooling (CI scene generation, prefab scripts). Building three C++ entry points would mean
three places to enforce permissions, undo grouping and thread-affinity rules — and three chances
for them to disagree.

## Decision

All mutations travel through one JSON document in, one JSON document out, handled by
`EditorSession::handleCommand` and exposed to Kotlin as a single JNI method (`nativeCommand`).

- Requests: `{"cmd": "...", ...}`; replies: `{"ok": true, ...}` or `{"ok": false, "error": "..."}`.
- Kotlin parses replies into immutable UI state; it never keeps a parallel scene model.
- The AI's tools are executed by the same dispatcher (`tool` command), so permissions and the
  undo stack apply identically.
- The protocol is documented in `docs/EDITOR_COMMANDS.md` and locked by tests.

## Consequences

- **Good:** one permission/undo/validation path; the bridge is testable without Android
  (`tests/test_native_bridge.cpp`); the AI cannot bypass engine APIs because it has no other door.
- **Good:** the same surface can later be driven over a socket for desktop-free automation.
- **Cost:** JSON encoding overhead per interaction. Measurements so far: a command reply is a few
  hundred bytes and the bridge is not on the per-frame path (rendering uses no JSON except the
  once-per-frame stats document, which is throttled to the UI at 4 Hz).
- **Cost:** shape changes must keep `docs/EDITOR_COMMANDS.md` and the Kotlin parsers in sync; the
  tests are the guard rail.
