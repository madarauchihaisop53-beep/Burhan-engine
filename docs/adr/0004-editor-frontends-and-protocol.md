# ADR 0004 — Editor frontends, property reflection, and protocol v2

- **Status:** proposed (needs approval; nothing implemented yet)
- **Context:** M3 assessment, finding R6 and §3.3; builds on [0001](0001-json-command-bridge.md)

## Problem

Today the editor is a Compose app that polls the native side with whole-document JSON commands and
re-renders from the reply. Measured on the host:

| Entities | `hierarchy` command | JSON payload |
| --- | --- | --- |
| 1,000 | 4.0 ms | 149 KB |
| 5,000 | 17.8 ms | 747 KB |
| 20,000 | 83.4 ms | 2.99 MB |

Every panel refresh serialises the entire model, crosses JNI, and is parsed by `org.json` in Kotlin —
on the same thread that renders. Two further limits:

- **No reflection**: the inspector is hand-written Kotlin per component (`InspectorPanel.kt`,
  `EditFields.kt`). Every new component means new UI code, new AI tool schema code, and new
  serialization code — three sources of truth.
- **No multi-select, no prefabs, no docking persistence, no import settings UI.**

ADR 0001 (one command bus) is right and stays. What has to change is the *transport shape* and the
*missing reflection layer*, not the principle.

## Decision

1. **`editor_core` (C++) behind a thin `EditorSession`.**
   Selection, command registry + undo, property registry, panel view models, gizmo interaction,
   asset browser model, play-mode state, layout persistence. No UI dependency; host-tested.
   `EditorSession` keeps its current JSON surface for compatibility and tests.
2. **Property registry = one source of truth.** Components, materials and settings register fields
   once (name, type, range, category, default, flags). It drives:
   - inspector field generation (including the Kotlin side, via descriptors, not hand-written panels),
   - AI tool schemas,
   - serialization of components,
   - import settings UI.
3. **Protocol v2, additive.**
   - `describe` → property descriptors per type, cached by the frontend.
   - `snapshot` (paged, `sinceRevision`) → deltas instead of full dumps; a revision counter per
     panel scope.
   - `patch` → `{entity, field, value}` value updates (inspector edits, AI edits) through commands,
     so undo/validation stay in one place.
   - `batch` → several commands in one JNI call (a UI action is one round trip).
   - Binary fast path for high-rate data (drag deltas, frame stats) via a packed struct; JSON stays
     for everything else.
   - Existing commands remain valid; v1 replies are still produced where a frontend asks for them.
4. **Frontends share `editor_core`, not widgets.** Android keeps Compose. A desktop shell is decided
   at P6 (SDL3 + ImGui for tooling speed is the leading candidate). No cross-platform UI toolkit is
   built or adopted now.
5. **Budget tests on the wire.** Protocol tests assert payload size and latency ceilings for 20k
   entities so the regression cannot come back silently.
6. **Multi-select, prefabs v1, layout persistence, import settings** are P3 deliverables on top of
   this, not separate rewrites.

## Consequences

**Good**

- Panel cost becomes proportional to what changed, not to project size.
- A new component appears in the inspector, the AI tool list and the serializer from one
  registration — removing the largest recurring per-feature cost in the editor.
- AI tools gain typed schemas automatically, which makes verification and undo reliable.

**Cost / risks**

- Two protocol generations coexist during P3. Mitigation: v1 stays as a compatibility layer with its
  existing tests; v2 lands beside it and the frontend migrates panel by panel.
- Descriptor-driven UI can become generic and ugly. Mitigation: descriptors carry hints
  (slider/colour/asset-picker/vector/curve), and panels may override for special cases.
- Kotlin changes cannot be compiled in this sandbox; they ship through CI, as today.

## Alternatives considered

| Alternative | Why rejected (for now) |
| --- | --- |
| Move the editor UI to C++ (ImGui) now, drop Compose | Abandons a working, tested Android editor and the platform's native UX; revisit for the desktop shell at P6 |
| Keep polling full documents, optimise JSON | The payload grows with the project; the ceiling is structural |
| Expose a C++ object graph to Kotlin (JNI object handles) | Two live models, lifetime bugs, and no undo/validation path; the command bus exists for good reasons |
| Web-based editor UI | Violates the native-engine direction and adds a browser runtime |

## Migration plan

1. P3-a: `editor_core` extraction with no protocol change (tests unchanged).
2. P3-b: property registry + inspector descriptors for the components that exist today.
3. P3-c: v2 queries (`describe`, paged `snapshot`, `patch`, `batch`) with budget tests; Kotlin panels
   migrate in order: hierarchy → inspector → assets → console.
4. P3-d: multi-select, prefabs v1, layout persistence.

## Acceptance

- Adding a test component requires zero Kotlin edits to appear in the inspector (automated check).
- 20k-entity hierarchy refresh ≤ 4 ms and ≤ 32 KB on the wire (host benchmark test).
- All mutating commands are undoable or explicitly flagged non-undoable (enforced by a test over the
  command registry).
- Existing 63 JVM cases and the native editor-session suite stay green throughout.
