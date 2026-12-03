# Milestone 2 · Phase 0 — Complete Editor Audit

**Repository:** `madarauchihaisop53-beep/Burhan-engine`
**Branch:** `arena/79a9944e-burhan-engine` (18 commits ahead of `main`, PR open)
**Audited commit:** `902d3e0`
**Audit type:** read-only static audit (source, tests, build config). **No device run in this phase.**
**Status:** awaiting approval. No source file was modified to produce this document.

---

## 0. How to read this document

| Mark | Meaning |
| --- | --- |
| **COMPLETE** | Implemented and covered by an automated test that exercises the real code path. |
| **PARTIAL** | Implemented, works for the common case, but a required sub-behaviour is missing or wrong. |
| **UI-ONLY** | A control exists in Compose but does not drive the engine (decorative). |
| **MISSING** | The requirement has no implementation. |
| **DEFECTIVE** | Implemented but demonstrably wrong (with file:line evidence). |

Severity: **S1** blocks the milestone, **S2** breaks a stated acceptance criterion, **S3** quality/latency/memory, **S4** polish.

Every claim below cites a file. Where I could not verify something statically (e.g. GPU behaviour, occlusion of gizmo by geometry, real touch feel), it is explicitly marked *unverified*.

---

## 0.1 Approved plan revisions (2026-11-29)

These are binding for Milestone 2. They supersede anything in this document that contradicts them.

| # | Instruction | Effect on the plan |
| --- | --- | --- |
| 1 | Move **D4** (play/stop scene restoration) into an early stage | D4 is now **Stage 2**, ahead of all viewport work |
| 2 | Move **D12** (atomic scene saving) into an early stage | D12 is now **Stage 3** |
| 3 | Every stage must carry tests for its own change; keep 74 native + 8 shader checks; never weaken tests for a green build | Each stage below lists mandatory tests; test counts may only grow |
| 4 | Stay native Android: Kotlin, C++, JNI, NDK, GL ES 3.0 — no SDL3/WebGPU/desktop architecture | Unchanged; enforced per stage |
| 5 | Galaxy A17 5G (8 GB, Mali-G68) is the performance reference | Budgets defined in §7.1 and owned by Stage 14 |
| 6 | Distinguish automated CI/build tests from physical-device tests; never claim device verification | §7.1 defines what I may and may not claim |
| 7 | One commit per stage, no auto-merge, stop after each stage with a gate report | §8.0 defines the gate; work pauses for review after every stage |

**Layout decision:** full adaptive — split panes on expanded widths, overlay drawers on compact phones, portrait-safe in both. This replaces the "drawers only" recommendation in §8 of the first draft and adds a breakpoint layer to Stage 1.

---

## 1. Executive summary

The repository is in better shape than a "prototype editor" usually is, but the gap to the Milestone 2 specification is large and concentrated in the **Kotlin editor surface**, not in the engine.

What genuinely exists and is test-backed:

* A **real command pipeline**: Compose → `EditorViewModel` → `EngineSurfaceView.queueEvent` → JNI → `EditorSession::handleCommand` → `Engine` → JSON result back onto the GL thread. Not a stub. (`EditorViewModel.kt`, `EngineSurfaceView.kt:72–160`, `editor_session.cpp:175+`)
* A **command-oriented native editor core** with undo, scene save/load, materials, picking, gizmos, physics, Lua scripting, glTF import, asset database, and a **23-tool AI registry** with capability-gated permission modes.
* **74 native host tests + 8 shader checks**, all green in CI; several tests exercise the real editor session / renderer / undo rather than pure helpers (last green CI run for this commit family: `46269887185`).
* Renderer already supports the **4 PBR texture slots** (`baseColor`, `normal`, `metallicRoughness`, `emissive`) with `uHas*Tex` flags (`renderer.cpp:200–214`) — so texture work in Milestone 2 is mostly editor-surface work.
* Native inspector already returns the **entire entity JSON** (all components) plus world position and every material (`editor_session.cpp:buildInspector`) — the Kotlin model throws away most of it, so Phase 6 is largely a Kotlin change.

What blocks the milestone (ordered by cost of delay):

1. **The editor cannot be used on a phone.** `EditorScreen` is a fixed horizontal `Row`: left dock 212 dp + right dock 286 dp + console 132 dp, with the viewport taking the remainder (`EditorActivity.kt:196–300`). On a ~850–890 dp landscape width the viewport gets ~40 %; in any portable width the docks exceed the screen. There is no collapsing, no drawer, no `BoxWithConstraints`, nothing responsive anywhere in the module (grep for `windowWidth|BoxWithConstraints|LocalConfiguration` → 0 hits).
2. **Two-finger camera control does not exist.** `EngineSurfaceView.onTouchEvent` handles only `ACTION_DOWN/MOVE/UP/CANCEL` for pointer 0 (`EngineSurfaceView.kt:125–150`). No `ACTION_POINTER_DOWN`, no pinch, no two-finger pan. The native side already accepts `pan` and `zoom` events (`editor_session.cpp:viewportEvent`) — the client never sends them.
3. **Every gizmo drag frame is its own undo entry** (`editor_session.cpp`, `move` branch records `editEntityCommand` per event). A 1-second drag at 60 Hz writes ~60 undo entries and, with a bounded stack, evicts the user's real history.
4. **Play mode permanently mutates the scene.** `Engine::play()` only flips flags and re-syncs physics/scripts; `Engine::stop()` only clears physics and the pose override (`engine.cpp:play/pause/stop`). There is no scene snapshot and no restore. Physics and Lua edits survive "Stop".
5. **Command errors and notifications are invisible.** `EditorViewModel.notify()` sets `state.message`, but `state.message` is only rendered inside the "not ready yet" overlay (`EditorActivity.kt:236–241`). Once the viewport is live, failed saves, failed imports, rejected transforms and AI errors produce no UI feedback at all.
6. **Hierarchy and assets are read-only browsers.** No rename, delete, create, duplicate, reparent, search, categories, thumbnails, or reference checks (`HierarchyPanel.kt`, `AssetPanel.kt`).
7. **No selection feedback beyond the gizmo.** No outline/highlight pass for the selected object; selection is only visible in the hierarchy row tint.
8. **Save is destructive on interruption.** `DiskFileSystem::writeText` truncates and writes in place (`platform/file_system.cpp:87–100`); no temp file, no rename, no backup, no autosave.

Defects inherited from Milestone 1 that Milestone 2 must fix because they sit directly on the new surfaces: reversed `smoothstep` in `sky.frag:22`, `mediump` fragment coordinates in `unlit.frag`, missing JNI `ExceptionCheck`/exception barrier, and unvalidated `jlong` handles.

---

## 2. Audit method and evidence base

* **Kotlin:** 20 files, 2,825 lines under `app/src/main/java`; read in full: `EditorViewModel.kt` (451), `EditorActivity.kt` (371), `EngineSurfaceView.kt` (232), `EditorState.kt` (98), `panels/HierarchyPanel.kt` (69), `panels/InspectorPanel.kt` (244), `panels/AssetPanel.kt` (73), `panels/ConsolePanel.kt` (63), `panels/AiPanel.kt` (141), `panels/EditFields.kt` (97), `ai/AiAgent.kt` (261).
* **Native:** 11,571 non-third-party lines. Read: `editor_bridge/editor_session.cpp` (580, fully), `runtime/engine.cpp` (play/pause/stop/save/load/update/statsJson), `scene/entity.hpp`, `scene/scene.{hpp,cpp}` (destroy/select), `scene/commands.hpp`, `rendering/material.hpp`, `rendering/camera.cpp`, `rendering/gizmo.cpp` (head), `rendering/renderer.cpp` (grid/axes/material binding), `rendering/procedural.*` (grid), `ai/tool_registry.hpp`, `ai/builtin_tools.cpp` (registry + light tool), `assets/gltf_importer.cpp` (textures), `assets/asset_database.cpp` (sub-asset registration), `platform/file_system.cpp`, `core/log.{hpp,cpp}`.
* **Tests:** 11 native test files, **74 test cases** (13 AI, 11 editor-session, 5 glTF, 7 math, 6 JNI bridge, 5 physics, 6 renderer, 6 scene, 4 scripting, 5 serializer, 6 undo). Kotlin: **2 files / 140 lines** (`ProjectStoreTest`, `AiProviderConfigTest`).
* **Build/CI:** `.github/workflows/android-build.yml` (host native tests + shader verification + ARM64 cross-build + debug APK), `scripts/verify-native.sh`, `scripts/verify-arm64-abi.sh`.
* **Skills:** `.agents/skills/` — 36 skills, 36/36 `verify-skills.py` PASS. Eight `SKILL.md` files read in the previous phase; the remaining relevant ones are queued per stage in §9.

Nothing in this document is inferred from marketing text; every statement is either a code reference or marked *unverified*.

---

## 3. Architecture as it actually is

```
Compose (EditorScreen)
  ├─ EditorToolbar        Save/Undo/Redo/Play/Pause/Stop/Close
  ├─ AndroidView { EngineSurfaceView }       ← 1-finger events only
  ├─ ConsolePanel (fixed 132 dp)
  ├─ Left dock  212 dp : Hierarchy | Assets
  └─ Right dock 286 dp : Inspector | AI

EditorViewModel (StateFlow<EditorState>)
  ├─ send(cmd, args) → EngineSurfaceView.command() → queueEvent → JNI executeCommand
  ├─ 1 Hz refresh loop: console(sinceSeq) + status
  ├─ onCommandResult(request, response) → fold into state by "cmd"
  └─ AiAgent.run(prompt, mode, toolsCatalog) on Dispatchers.IO
        └─ toolExecutor(name, args, mode) → executeBlocking("tool") on GL thread

JNI → EditorSession.handleCommand(Json)  (single-threaded, GL thread)
        → Engine (scene, undo, physics, scripts, assets, tools)
```

Key structural facts:

* **One dispatcher for all edits.** All mutation happens on the GL thread via `queueEvent`; `executeBlocking` exists only for the AI path and uses a latch. This is the right base for coalescing and for play-mode guards.
* **Undo is command-object based** (`scene/commands.hpp`), with `editEntityCommand`, `reparentEntityCommand`, `editSceneMaterialCommand`, create/delete/duplicate. `reparentEntityCommand` exists and is tested (`undo_reparent_and_composite`) but is **not exposed** by any command or AI tool.
* **Selection lives in `Scene`** (`selected_`, `Scene::select`, cleared on destroy at `scene.cpp:122–124`) — single-selection only, no multi-select scaffolding.
* **Asset database registers sub-assets** for glTF meshes and images, links material texture slots (`asset_database.cpp:270–290`) — good foundation for the asset browser and for texture assignment.
* **Logging is a bounded ring buffer** (4,000 entries, `core/log.hpp:53`) with `entriesAfter(seq)` for incremental console reads and `clear()` — everything the console phase needs already exists natively.

---

## 4. Feature-by-feature audit

### 4.1 Phase 1 — Editor UI shell (dark, phone-first, collapsible)

| Requirement | State | Evidence |
| --- | --- | --- |
| Dark professional theme | **COMPLETE** | `Theme.kt`, `Burhan*` colour tokens |
| Top toolbar: project + scene name | **COMPLETE** | `EditorActivity.kt:EditorToolbar` |
| Save / Undo / Redo | **COMPLETE** (buttons gated on depth) | same |
| Play / Pause / Stop | **PARTIAL** — no resume label, "Pause" stays selected when paused, Stop only visible while `playing` | same |
| Select / Move / Rotate / Scale in toolbar | **MISSING** — only inside the Inspector (`InspectorPanel.kt:82`) | — |
| Settings entry | **MISSING** — only AI provider settings, reached from the AI panel | `AiPanel.kt:onOpenSettings` |
| Collapsible / responsive panels | **MISSING** — fixed 212 + 286 + 132 dp | `EditorActivity.kt:196–300` |
| Viewport gets most space | **DEFECTIVE (S1)** — ~40 % of landscape width, negative/zero in portrait | same |
| Error / status feedback | **DEFECTIVE (S2)** — `state.message` only inside the not-ready overlay | `EditorActivity.kt:236–241` |
| Panel tab state persistence | **MISSING** — resets on rotation/process death | `leftTab`/`rightTab` are `remember`-local |

### 4.2 Phase 2 — Viewport and camera

| Requirement | State | Evidence |
| --- | --- | --- |
| 1-finger select | **PARTIAL** — works, but any 0.5 px jitter turns the tap into an orbit; no touch slop | `editor_session.cpp` `pointerMoved_` threshold 0.5 |
| 1-finger orbit | **COMPLETE** but hard-coded 0.35°/px | same |
| 2-finger pan | **MISSING client-side**; native `pan` handler exists | `EngineSurfaceView.kt:125–150`, `editor_session.cpp` `pan` |
| Pinch zoom | **MISSING client-side**; native `zoom` handler exists | same |
| Adjustable sensitivity | **MISSING** | — |
| Smooth zoom with clamps | **COMPLETE** — exponential dolly, 0.35…4000 | `camera.cpp:73` |
| Pan clamped to target | **PARTIAL** — `Camera::pan` moves target without limits | `camera.cpp` |
| Reset view / Frame all | **MISSING** — only `focusSelection` | `editor_session.cpp` |
| Grid with major/minor lines | **DEFECTIVE (S2)** — single uniform line mesh, one colour | `procedural.cpp:239`, `renderer.cpp:367` |
| World axes with axis colours | **COMPLETE** | `renderer.cpp:371–376` |
| Selection outline / highlight | **MISSING** — only gizmo axis highlight exists | `renderer.cpp:411–431` |
| Gizmos rendering | **COMPLETE** (overlay pass) | `renderer.cpp` overlay |
| Orientation indicator | **MISSING** | grep `orientation` → 0 |
| No rendering when inactive | **DEFECTIVE (S3)** — `RENDERMODE_CONTINUOUSLY`, full-rate rendering forever | `EngineSurfaceView.kt:67` |

### 4.3 Phase 3 — Picking

| Requirement | State | Evidence |
| --- | --- | --- |
| Tap → entity | **PARTIAL** — ray vs **AABB** only, not triangles | `editor_session.cpp` `up` branch |
| Correct entity among overlapping bounds | **DEFECTIVE (S2)** — large bounds win over visible geometry | same |
| No pick through gizmo | **COMPLETE** — gizmo pick runs first and consumes the event | `down` branch |
| Screen ↔ world conversion | **COMPLETE** — `Camera::screenRay`, tested (`camera_screen_ray_matches_viewport_centre`) | `rendering/camera.cpp`, `test_renderer.cpp` |
| Hierarchy + inspector sync | **COMPLETE** — `onCommandResult` refetches both | `EditorViewModel.kt` |
| Safe after delete | **COMPLETE** — destroy clears selection, inspector returns error | `scene.cpp:122`, `buildInspector` |
| No touch leakage into camera | **PARTIAL** — 0.5 px dead-zone is the only guard | — |
| Multi-select-ready | **MISSING** — single `selected_` field | `scene.hpp:76–99` |
| Tapping lights/cameras | **MISSING** — only mesh entities are hit-tested | `up` branch filters `hasMesh()` |

### 4.4 Phase 4 — Gizmos

| Requirement | State | Evidence |
| --- | --- | --- |
| Move / Rotate / Scale | **COMPLETE** geometry + math, tested at unit level | `gizmo.cpp`, `test_renderer` gizmo cases |
| Axis + uniform scale | **COMPLETE** | `gizmo.cpp:157` |
| World vs local mode | **MISSING** — gizmo always world-axis-aligned; scale writes local scale | `axisRotation(axis)` in overlay, `transform.scale` write |
| Correct under rotated parent (move) | **DEFECTIVE (S2)** — subtracts parent translation only, ignores parent rotation/scale | `editor_session.cpp` `translation - parentPosition` |
| Correct under rotated parent (rotate) | **DEFECTIVE (S2)** — world-axis delta applied to local quaternion | same |
| Correct after save/load | **PARTIAL** — transforms round-trip; parent-space bugs persist | `test_serializer` |
| Snapping | **MISSING** | — |
| Numeric entry | **PARTIAL** — Inspector fields exist; no delta readout during drag | `InspectorPanel.kt` |
| Touch-sized handles | **COMPLETE** — screen-constant scale, `kPickTolerance` | `gizmo.cpp:21`, `:7` |
| No pick-through behind gizmo | **COMPLETE** | `down` branch ordering |
| Undo one step per gesture | **DEFECTIVE (S1)** — one command per pointer-move event | `editor_session.cpp` `move` branch |
| Undo stack integrity during long drag | **DEFECTIVE (S2)** — bounded stack evicts real history | `undo_stack_respects_capacity` semantics |

*Unverified:* whether the gizmo is ever occluded by scene geometry (drawn in the overlay pass, but depth state at that point was not traced).

### 4.5 Phase 5 — Hierarchy

| Requirement | State | Evidence |
| --- | --- | --- |
| Full tree with depth | **COMPLETE** (native returns depth + parent) | `buildHierarchy` |
| Expand / collapse | **MISSING** — flat `LazyColumn`, all rows always shown | `HierarchyPanel.kt` |
| Select | **COMPLETE** | `onSelect` |
| Rename | **MISSING** | — |
| Create object | **MISSING** (AI-only) | — |
| Delete with children handling + confirm + undo | **MISSING in UI**; native `delete_object` tool is subtree-safe and undoable | `builtin_tools.cpp`, `undo_delete_restores_children_and_components` |
| Duplicate | **MISSING in UI**; native `duplicate_object` tool exists | `test_ai_tools` |
| Reparent | **MISSING** — `reparentEntityCommand` never wired to a command or UI | `commands.hpp:100` |
| Component badges | **PARTIAL** — mesh/light/camera/script icons only | `iconFor()` |
| Context menu | **MISSING** | — |
| Empty state | **COMPLETE** | `EmptyHint` |

### 4.6 Phase 6 — Inspector

| Requirement | State | Evidence |
| --- | --- | --- |
| Entity id | **COMPLETE** | `InspectorData.id` |
| Parent | **MISSING in Kotlin** — present in native entity JSON, dropped by the VM | `buildInspector` vs `EditorState.kt:66–87` |
| Active/enabled toggle | **MISSING** — `Entity::enabled` exists, no UI and no command | `entity.hpp:101` |
| Transform numeric editing | **COMPLETE** — commit on IME done, undoable per commit | `EditFields.kt`, `test_editor_session_transform_edit_is_undoable` |
| Validation / error feedback | **PARTIAL** — unparsable input is silently ignored, no error, no revert | `EditFields.commit()` |
| No clobbering while editing | **PARTIAL** — `remember(values)` resets the field whenever the engine echoes back, including while the user is typing elsewhere | `EditFields.kt` |
| Component add / remove / enable | **MISSING** | — |
| Light properties | **MISSING in UI** — inspector shows "Light component attached"; full editing exists natively (`set_light_property`: colour, intensity, range, type, castShadow, spotAngle) | `InspectorPanel.kt`, `builtin_tools.cpp:692` |
| Camera FOV / near / far | **MISSING in UI** — `CameraComponent` has fovY/nearZ/farZ; no command exposes them | `entity.hpp` |
| Rigid body editing | **MISSING** — read-only display of type/mass | `InspectorPanel.kt` |
| Material base colour / metallic / roughness | **COMPLETE** | `test_editor_session_material_edit_is_clamped_and_undoable` |
| Emissive / opacity / double-sided / specular tint | **MISSING in UI** — model + renderer support them | `rendering/material.hpp:14–34` |

### 4.7 Phase 7 — Materials and textures

| Requirement | State | Evidence |
| --- | --- | --- |
| Base colour, metallic, roughness editing | **COMPLETE** | `setMaterial` command |
| Albedo / normal / MR / emissive map slots in the pipeline | **COMPLETE** natively — importer, asset DB, renderer binding all support them | `gltf_importer.cpp:369–383`, `asset_database.cpp:270–290`, `renderer.cpp:200–214` |
| Texture import / assign / replace / remove from the editor | **MISSING** — no command, no UI | — |
| Format validation for textures | **PARTIAL** — loader decodes and fails, but the failure is only a log line, not a user-visible result | `texture_loader.cpp`, import path |
| Material creation / assignment UI | **MISSING** (AI tools only) | `builtin_tools.cpp` |
| Lighting create/edit within renderer limits | **PARTIAL** — tools exist; renderer caps point lights at 8, single directional shadow; no UI, no warning at the cap | `renderer.cpp:295`, `renderer.hpp:51` |

### 4.8 Phase 8 — Asset browser

| Requirement | State | Evidence |
| --- | --- | --- |
| List assets | **COMPLETE** | `AssetPanel.kt` |
| Categories (models / textures / materials / scripts / scenes) | **MISSING** — flat list, icon only distinguishes mesh vs other | same |
| SAF import | **COMPLETE** — copy into `imports/`, then `importAsset` | `EditorActivity.kt:copyIntoProject` |
| Import feedback (success / unsupported / corrupt / missing texture) | **PARTIAL** — only a Toast on copy failure; engine-side import errors land in a log the UI does not surface | `EditorViewModel.notify` + §4.1 feedback defect |
| Rename / delete / duplicate / refresh / search / info | **MISSING** | — |
| Referenced-asset delete warning | **MISSING** | — |
| Thumbnails + cache | **MISSING** | — |
| glTF/GLB fidelity tests | **PARTIAL** — 5 tests (triangle GLB, garbage rejection, DB import, missing-file detection, checkerboard texture roundtrip) | `test_gltf.cpp` |

### 4.9 Phase 9 — Undo / redo

| Requirement | State | Evidence |
| --- | --- | --- |
| Create / delete / rename / transform / material / reparent undo | **COMPLETE natively**, well tested (6 undo tests) | `test_undo.cpp` |
| Coalescing | **DEFECTIVE (S1)** for gizmo drags | §4.4 |
| Ordering / dangling refs | **COMPLETE** — entity ids are validated on apply | `scene/commands.cpp` |
| Clear-redo-on-new-edit semantics | **COMPLETE** | `UndoStack::record` |
| Guard during play | **MISSING** — undo/redo allowed while `playing_` is true, while physics owns the transforms | `editor_session.cpp` (no `playing()` check on undo path) |
| UI access to all edit ops | **MISSING** — most operations have no UI, so their undo paths are unreachable in practice | §4.5, §4.6 |

### 4.10 Phase 10 — AI editor

| Requirement | State | Evidence |
| --- | --- | --- |
| Real tool registry with provider schemas | **COMPLETE** — 23 tools, OpenAI + Gemini payloads | `builtin_tools.cpp:1410–1432`, `test_ai_tools` |
| Permission modes Assisted / Project / Scene / Full | **COMPLETE** — capability bitmask, enforced in the registry | `tool_registry.hpp:19–37`, `assisted_mode_blocks_mutating_tools` |
| Scene creation: objects, transforms, rename, delete, duplicate, materials, lights, environment, terrain, vegetation, camera, player controller, scripts, physics | **COMPLETE** | registry list |
| Hierarchy operations | **PARTIAL** — create parent/child via `create_object` parent arg, duplicate subtree, delete subtree; **no reparent tool** | registry |
| Scene understanding | **COMPLETE** — `list_objects`, `describe_scene` (structure, components, materials) | `describe_scene_reports_structure` |
| Lua generation / explanation / modification / error reporting | **PARTIAL** — `create_script`, `attach_script`, `write_project_file` exist; no explicit "explain/modify" tool and no script error surface to the model | `builtin_tools.cpp:1432` |
| Conversation history | **PARTIAL** — in-memory only in the ViewModel, lost on process death | `EditorViewModel` |
| Tool status display | **COMPLETE** — inline tool rows in the transcript | `AiPanel.kt`, `AiAgent.run` |
| Error explanation to the user | **PARTIAL** — provider errors and tool failures appear as raw text rows | `AiAgent.run` |
| Confirmations before destructive operations | **MISSING** — `delete_object`, `write_project_file`, `create_script` execute immediately when the mode allows | `AiAgent.run` loop |
| Never claim success without engine confirmation | **PARTIAL** — the loop feeds tool results back, but nothing prevents the model from asserting success in the same turn as a failed tool; no policy guard | `AiAgent.run` |
| No fabricated capabilities | **PARTIAL** — tool schemas constrain the model, but tools like `set_light_property` are accepted even where the renderer cannot honour them (per-light shadows) without validation | `builtin_tools.cpp:692`, `renderer.cpp:295` |

### 4.11 Phase 11 — Console

| Requirement | State | Evidence |
| --- | --- | --- |
| info / warn / error levels | **COMPLETE** | `log.hpp`, `ConsolePanel.kt` |
| Native / script / import / AI-tool messages | **COMPLETE** — tags distinguish sources | `buildConsole` |
| Filter / search | **MISSING** | — |
| Clear | **MISSING in UI** — `Logger::clear()` exists | `core/log.hpp:46` |
| Timestamps | **MISSING in UI** — dropped from `ConsoleLine` | `EditorState.kt:58–63` |
| Bounded memory | **COMPLETE** — 4,000 entries, incremental `sinceSeq` batches | `log.hpp:53` |
| Non-blocking | **COMPLETE** — GL thread only, no IO | `EngineSurfaceView` log poll |
| Errors from commands appear here | **MISSING** — command results are folded into state and never logged | `EditorViewModel.onCommandResult` |

### 4.12 Phase 12 — Play / Pause / Stop

| Requirement | State | Evidence |
| --- | --- | --- |
| Edit ↔ play separation | **MISSING (S1)** — no snapshot, no restore | `engine.cpp:play/stop` |
| Lua + physics simulation | **COMPLETE** — gated on `playing_ && !paused_` | `engine.cpp:update` |
| Pause preserves state | **COMPLETE** — physics/scripts simply stop stepping; time does not accumulate | same |
| Stop restores editor state | **DEFECTIVE (S1)** — only re-syncs, clears physics, drops the camera override; scene mutations persist | `engine.cpp:stop` |
| No invalid handles across transitions | **PARTIAL** — physics rebuilds on play, but undo during play can invalidate handles mid-step | `physics_world.cpp` + §4.9 |

### 4.13 Phase 13 — Performance

| Requirement | State | Evidence |
| --- | --- | --- |
| Frame time / FPS / draws / triangles / culled / cpuMs | **COMPLETE** in stats | `statsJson` |
| p95/p99 frame time, GPU time | **MISSING** | — |
| Texture/mesh memory accounting | **PARTIAL** — bytes + GPU counts, no eviction | `assets_.cpuMemoryBytes()`, no unload path |
| Draw-call hygiene | **PARTIAL** — per-object `glm::inverse` per draw, no sorting, no instancing | `renderer.cpp:334` (carried from M1) |
| No redundant rendering | **DEFECTIVE (S3)** — continuous mode | `EngineSurfaceView.kt:67` |
| No main-thread blocking | **COMPLETE** — everything on GL thread; AI on IO | — |
| Measured improvements | **NONE YET** — no device baseline exists; this audit makes no performance claims | — |

### 4.14 Phase 14 — Persistence

| Requirement | State | Evidence |
| --- | --- | --- |
| Save/load scene, transforms, hierarchy, materials, components | **COMPLETE** — 5 serializer tests incl. dangling parents, foreign files, newer version | `test_serializer.cpp` |
| Version schema + rejection of newer formats | **COMPLETE** | `serializer_rejects_newer_format_version` |
| Migration | **MISSING** — no migration hook (schema has only v1 so far) | `scene/serializer.cpp` |
| Interrupted-save protection | **DEFECTIVE (S2)** — truncating in-place write | `platform/file_system.cpp:87–100` |
| Recovery from invalid files | **PARTIAL** — engine falls back to a starter scene and logs a warning; the corrupt file is not quarantined, and the next save overwrites it | `engine.cpp:52–57` |
| Asset index persistence | **COMPLETE** | `saveAssetIndex`, `loadIndex` |
| Backward compatibility | **COMPLETE** for v1 files | serializer |

### 4.15 Phase 15 — Tests / CI / APK

| Requirement | State | Evidence |
| --- | --- | --- |
| 74 native tests + 8 shader checks kept green | **COMPLETE** | CI |
| Selection / picking / transforms / undo / hierarchy / persistence / materials / import / AI / play transitions | **PARTIAL** — transform, undo, persistence, materials, import, AI, play-start are covered; **picking is AABB-only and only tested for a centred tap**, **play-stop restore is untested (and unimplemented)**, **hierarchy UI ops untested (unimplemented)** | `test_editor_session`, `test_undo` |
| Kotlin tests | **MINIMAL** — 2 files, no ViewModel, no gesture, no state-folding tests | `app/src/test` |
| Debug APK via CI | **COMPLETE** | `android-build.yml` |
| Automated vs device distinction | **RESPECTED** — this document does not claim any device result | — |

---

## 5. Defect register

| ID | Sev | Area | Defect | Evidence |
| --- | --- | --- | --- | --- |
| D1 | S1 | UI | Fixed 212/286/132 dp docks leave the viewport unusable on phones; no responsive layout anywhere | `EditorActivity.kt:196–300` |
| D2 | S1 | Gestures | No two-pointer handling: pan/pinch unreachable | `EngineSurfaceView.kt:125–150` |
| D3 | S1 | Undo | One undo entry per pointer-move event during gizmo drag; bounded stack evicts history | `editor_session.cpp` `move` |
| D4 | S1 | Play | Stop does not restore the scene → play edits are permanent | `engine.cpp:play/stop` |
| D5 | S1 | Feedback | Command errors invisible once the viewport is live | `EditorActivity.kt:236–241` |
| D6 | S2 | Picking | AABB-only hit test selects wrong entity with overlapping bounds | `editor_session.cpp` `up` |
| D7 | S2 | Tap | 0.5 px movement converts a tap into an orbit (no touch slop) → unreliable selection | `editor_session.cpp` |
| D8 | S2 | Gizmo | Parent rotation/scale ignored for move and rotate | `editor_session.cpp` |
| D9 | S2 | Gizmo | World-aligned gizmo writes local scale; no world/local mode | `renderer.cpp` overlay + `transform.scale` |
| D10 | S2 | Viewport | Grid has no major/minor lines | `procedural.cpp:239`, `renderer.cpp:367` |
| D11 | S2 | Viewport | No selection outline/highlight | `renderer.cpp:360–440` |
| D12 | S2 | Persistence | Non-atomic truncating save; no backup/autosave | `platform/file_system.cpp:87–100` |
| D13 | S2 | Hierarchy | Rename/create/delete/duplicate/reparent/collapse/context menu absent | `HierarchyPanel.kt` |
| D14 | S2 | Assets | No categories/search/rename/delete/duplicate/info/thumbnails/reference checks | `AssetPanel.kt` |
| D15 | S2 | Inspector | Parent/enabled/light/camera/components absent; native payload already contains them | `EditorState.kt` vs `buildInspector` |
| D16 | S2 | Materials | No texture assign/replace/remove UI despite full renderer support | `renderer.cpp:200–214` |
| D17 | S2 | AI | No reparent tool; no confirmation before destructive tools; no success guard | `builtin_tools.cpp`, `AiAgent.kt` |
| D18 | S2 | Play | Undo/redo allowed during play | `editor_session.cpp` |
| D19 | S2 | Tests | Picking, gesture, play-restore and hierarchy-op paths untested; Kotlin suite is 2 files | `app/src/test` |
| D20 | S3 | Perf | Continuous rendering at all times | `EngineSurfaceView.kt:67` |
| D21 | S3 | Perf | Per-object matrix inverse per draw; no sorting/instancing | `renderer.cpp:334` |
| D22 | S3 | Memory | No texture/mesh eviction; GPU memory grows with imports | asset DB (no unload path) |
| D23 | S3 | Stats | No p95 frame time, no GPU timing, no texture bytes | `statsJson` |
| D24 | S3 | JNI | No `ExceptionCheck`/exception barrier; unvalidated `jlong`; public `external fun`s (M1 carry-over) | `jni_bridge.cpp` |
| D25 | S3 | Shaders | Reversed `smoothstep` in `sky.frag:22`; `mediump` coords in `unlit.frag` | M1 carry-over |
| D26 | S4 | UI | Pause button does not change to "Resume" while paused | `EditorActivity.kt:EditorToolbar` |
| D27 | S4 | Console | No filter/search/clear/timestamps | `ConsolePanel.kt` |
| D28 | S4 | Editor | Tab selection not persisted | `EditorActivity.kt` |

---

## 6. Test and CI inventory

**Native (74):** AI 13 · editor-session 11 · math 7 · JNI bridge 6 · physics 5 · renderer 6 · scene 6 · scripting 4 · serializer 5 · undo 6 · glTF 5.
Total = 74 ✓ (matches CI).

Directly reusable for Milestone 2: `editor_session_viewport_tap_selects_geometry`, `editor_session_orbit_drag_changes_camera`, `editor_session_transform_edit_is_undoable`, `editor_session_material_edit_is_clamped_and_undoable`, `editor_session_play_mode_runs_physics`, all six undo tests, five serializer tests, five glTF tests, `gizmo_*` (3), `camera_screen_ray_matches_viewport_centre`.

**Kotlin (2 files, 140 lines):** `ProjectStoreTest` (project creation/open/import dirs), `AiProviderConfigTest` (provider parsing). Nothing covers `EditorViewModel`, `EditorState` folding, or any gesture logic.

**CI:** native host build + tests, shader checks (8), ARM64 ABI verification, debug APK, artifact upload. No instrumented tests (no emulator in CI budget), no lint gate, no performance harness.

**Honest gap statement:** none of the 74 tests can detect D1–D5, D13–D17, because those surfaces did not exist when the tests were written. Milestone 2 must add tests *with* each feature, not after.

---

## 7. Constraints and compatibility check

* GL ES 3.0 / ARM64 only — the plan introduces **no** compute shaders, no instanced arrays without checking `GL_ARB_instanced_arrays`-equivalent ES 3.0 support, no geometry shaders, no SSBOs.
* Selection outline: two ES 3.0-safe options (stencil-masked scaled-backface silhouette, or a screen-space edge pass). Decision deferred to Stage 4 with a measured draw-call budget.
* Grid major/minor: requires per-vertex colour or two meshes — a shader variant (`uUseVertexColor`) is the smaller change and stays within ES 3.0.
* Textures: `GL_RGBA8` / `GL_SRGB8_ALPHA8` only; no compressed formats (Mali-G68 supports ASTC, but adding it changes the asset pipeline — out of scope).
* Scene compatibility: any new fields (e.g. `enabled` already exists; per-material `textureScale` if added) must be **optional with defaults** so v1 files still load. Serializer tests enforce this.
* Skills: the remaining relevant skills are read **before** the stage that needs them (§9), not assumed.

---

### 7.1 Device verification policy and performance reference

**Reference device:** Samsung Galaxy A17 5G — 8 GB RAM, Mali-G68 GPU, Android 17, OpenGL ES 3.0 class.

What I can do in this environment: compile the native code for ARM64, run the 74+ host tests, run the 8 shader checks, drive CI to produce a debug APK, and review the code statically. What I **cannot** do: install or run the APK, measure frame time, feel touch latency, or validate Mali-G68 texture sampling. There is no emulator and no attached device in this sandbox.

Rules I will follow in every report:

* Every result is labelled **automated** (host tests, shader checks, CI build) or **device** — and nothing is labelled device unless a physical run actually happened.
* Performance numbers will be published as `build <commit> · scene <name> · device <model> · fps <n> · p95 <ms> · draws <n>`; if no device run exists, the report says **"not measured"**. No inferred, interpolated or "expected" numbers.
* If you run the APK on the A17 and report numbers, they will be published as **user-reported**, with the build hash, the scene, and the exact procedure, never merged into an "automated" claim.

**Performance budgets for Stage 14** (targets to be validated on the reference device, not current measurements):

| Metric | Budget |
| --- | --- |
| Sustained frame rate, 200-entity benchmark scene | ≥ 30 fps |
| p95 frame time, benchmark scene | ≤ 33 ms |
| Idle editor (no drag, no play, no animation) | 0 rendered frames |
| Editor overlay draw calls (grid + axes + gizmo + outline) | ≤ 8 |
| Allocation in the render loop | none per frame beyond bounded scratch |
| Unreferenced GPU texture lifetime | released within one command |
| Editor memory (Kotlin heap + native) | reported per build, no unbounded growth across 50 import/delete cycles |

---

## 8. Implementation plan (revised order, approved)

**What changed and why.** Play/stop restoration (D4) and atomic saving (D12) moved from the tail of the plan to **Stage 2** and **Stage 3**, ahead of all viewport work. Both are data-integrity defects, and every later stage produces state that must survive a play session and a save. Fixing the lifecycle and the write path first means gizmos, hierarchy, inspector, materials and assets are each tested against a correct snapshot/restore and a correct save, instead of being retrofitted onto a broken one. Both are feasible early: the serializer, the undo stack and the physics rebuild already exist and are already tested (`test_serializer.cpp`, `test_undo.cpp`, `editor_session_play_mode_runs_physics`).

The other thirteen stages keep their original relative order.

### 8.0 Stage gate (applies to every stage)

Nothing about this plan is "fire and forget". Each stage stops for review with a gate report:

```
Stage N — <name>
Commit:        <hash> (pushed to arena/79a9944e-burhan-engine, never to main)
Files:         <new> / <modified>
Native tests:  <before> → <after>, all green
Kotlin tests:  <before> → <after>, all green
Shader checks: 8 → 8 (must not drop)
CI run:        <id>, <status>, APK <size>, SHA-256 <hash>
Device:        not run  |  user-reported (build, scene, procedure)
Known limits:  <honest list>
```

Rules: one commit per stage, message prefixed `m2/stage-N:`; no force-push; no auto-merge; no test deleted, skipped or weakened to obtain green; if a stage cannot meet its exit criteria, it reports that instead of claiming success.

---

### Stage 1 — Adaptive editor shell *(Phase 1 · D1, D5, D26, D28)*

**Scope.** Replace the fixed 212/286/132 dp `Row` with a real layout engine.

* Three breakpoints: **compact** (< 600 dp: overlay drawers over a full-bleed viewport), **medium** (600–900 dp: one dock docked, one drawer), **expanded** (≥ 900 dp: the current split panes). Portrait-safe in all three.
* Toolbar: project + scene name, Save, Undo, Redo, **Select / Move / Rotate / Scale**, Play/Pause/**Resume**/Stop, **Settings**, panel toggles.
* Feedback host: snackbar + console routing for every command failure and notification; the existing "only visible before graphics init" bug is removed at the source (`state.message` becomes a one-shot event channel plus a persistent last-error line).
* Console becomes a collapsible sheet with snap points; default collapsed on compact, open on expanded.
* Tab/drawer/console state survives rotation and process death (`rememberSaveable`).

**Kotlin:** new `EditorShell.kt`, `LayoutBreakpoint.kt` (pure), `EditorToolbar.kt`, `FeedbackHost.kt`; refactor `EditorActivity.kt`; `EditorViewModel` gains the event channel.
**Native:** none.
**Mandatory tests (Kotlin, ~20):** breakpoint selection at 360/411/800/1280 dp in both orientations; drawer and sheet reducers; toolbar action mapping; message dedupe across recomposition; failed-command → visible error event; state folding for representative payloads.
**Exit criteria.** At 360, 411, 800 and 1280 dp the viewport is ≥ 70 % of width with panels closed, every toolbar action is reachable, and an induced save/import error is visible on screen.
**Skills:** `jetpack-compose-performance`, `android-profiler`.

---

### Stage 2 — Play / Pause / Stop lifecycle with scene snapshot *(Phase 12 · D4, D18)*

**Scope.** Play becomes a real mode, not a flag.

* `play()` serialises the scene to an in-memory snapshot (the existing JSON format), records the undo depth and the editor camera; physics handles are rebuilt from the scene.
* `stop()` restores the snapshot exactly — transforms, hierarchy, components, materials — discards play-time spawns, restores undo depth and the editor camera, and rebuilds physics. The play camera override is dropped.
* `pause()` freezes simulation time (physics and Lua do not step, time does not accumulate) and preserves velocities.
* Editing commands and undo/redo are **rejected** while playing, with an explicit error that the UI surfaces; the AI tool layer gets the same guard.
* Snapshot memory is bounded and reported in `status`.

**Native:** `runtime/engine.cpp` (play/pause/stop, snapshot store), `editor_bridge/editor_session.cpp` (mutation guard), `physics/physics_world.cpp` (rebuild both ways).
**Kotlin:** disable edit affordances while playing; Resume label; surface the rejection error.
**Mandatory tests (native, ~8):** pre-play transform equals post-stop transform after physics moved the body; Lua spawn during play is discarded on stop; pause/resume preserves velocity; undo depth unchanged by a play session; mutation rejected while playing; physics stats consistent after play→stop→play; snapshot of an empty scene; snapshot memory bound. **Kotlin (~4):** playing state disables editing, resume label, rejection error surfaced.
**Exit criteria.** Stop always returns to the exact pre-play scene; `editor_session_play_mode_runs_physics` still green; a new test fails if restoration is removed.
**Skills:** `save-systems`, `forge-scene-renderer` (lifecycle boundaries).

---

### Stage 3 — Atomic, validated saving and recovery *(Phase 14 · D12)*

**Scope.** Saving can never destroy the last good scene.

* Write `scene.json.tmp` → flush/validate (re-parse the buffer before committing) → fsync → rename over `scene.json`, keeping `scene.json.bak`.
* Load order: `scene.json` → on failure `scene.json.bak` → on failure quarantine the corrupt file as `scene.json.corrupt-<timestamp>` and fall back to the starter scene with a user-visible status.
* Autosave on a timer and on `Activity.onStop`; dirty indicator in the toolbar; "Recovered from backup" banner.
* Migration seam `migrate(v1 → vN)` wired in but unused; new fields always optional with defaults.

**Native:** `assets`/`platform/file_system.{hpp,cpp}` (atomic write, rename, remove, exists), `scene/serializer.cpp` (atomic save + validation), `runtime/engine.cpp` (save/load/recovery status), `editor_bridge` (save report).
**Kotlin:** dirty state, autosave lifecycle hook, recovery banner, save error surfacing (from Stage 1's host).
**Mandatory tests (native, ~8):** truncated temp file leaves the original intact; backup used when the primary is corrupt; corrupt file quarantined with a distinct name; save validates before replacing; byte-determinism of serialised output; migration seam invoked for an older version; atomic path on `MemoryFileSystem`; save failure returns a typed error. **Kotlin (~4):** autosave triggers, dirty flag transitions, recovery banner state.
**Exit criteria.** Simulated interruption at every write step leaves a loadable scene; existing five serializer tests unchanged and green.
**Skills:** `save-systems`.

---

### Stage 4 — Viewport input and camera *(Phase 2 · D2, D7, D10, D11, D20)*

**Scope.** Real touch control.

* `ViewportGestureController` — pure Kotlin state machine: touch-slop tap detection (`ViewConfiguration`), 1-finger orbit with adjustable sensitivity, **2-finger pan (centroid) and pinch (span ratio → zoom)**, gesture cancel, and a "gizmo claimed this pointer sequence" latch so a drag never leaks into the camera and a tap never leaks into orbit.
* Camera settings (orbit/pan/zoom sensitivity, invert Y), reset view, frame-all.
* Grid with major and minor line sets; selection outline pass (stencil silhouette) behind a render setting; orientation indicator drawn in Compose from the `camera` payload.
* `RENDERMODE_WHEN_DIRTY` with an explicit "needs frames" hint (renders while playing, dragging, or for 2 frames after any command).

**Native:** `frameAll` and `resetView` commands, `Camera::pan` clamping, grid mesh split, outline pass, dirty-render signalling.
**Kotlin:** gesture controller, `EngineSurfaceView` multi-pointer plumbing, camera settings screen, orientation widget.
**Mandatory tests (Kotlin, ~20):** slop, tap vs drag, orbit sensitivity, pinch→zoom mapping, two-finger pan, pointer-id churn, cancel, gizmo latch, one pick per tap. **Native (~5):** frame-all bounds, pan clamp, outline draw-count, grid has two line sets, dirty-render flag consumed.
**Exit criteria.** Pan and pinch both work through one unit-tested path; a 6 px jitter still selects; an idle scene renders zero frames.
**Skills:** `forge-3d-picking`, `forge-debug-lines`, `forge-scene-renderer`.

---

### Stage 5 — Picking correctness and selection model *(Phase 3 · D6)*

**Scope.** Tap picks what the user sees.

* Triangle-accurate raycast against CPU mesh data with AABB broad phase; oriented-bounds picking for lights/cameras so every entity type is selectable; deterministic nearest-hit ordering.
* `Scene` selection extended to a set with a primary, so the inspector and hierarchy can grow into multi-select without another rewrite; deletion clears both.
* Inspector and hierarchy show the multi-selection state.

**Mandatory tests (native, ~10):** ray-triangle unit cases, rotated object pick, nested/overlapping bounds priority, light and camera pick, selection after deleting a *different* entity, multi-select add/toggle, deselect on empty space, pick after camera orbit. **Kotlin (~4):** multi-selection display, primary-only inspector.
**Exit criteria.** A small object in front of a large one is selected by tapping it; a regression to AABB-only picking fails a test.
**Skills:** `forge-3d-picking`.

---

### Stage 6 — Gizmos: coalescing, parent space, world/local, snapping *(Phase 4 · D3, D8, D9)*

**Scope.**

* **One undo entry per gesture**: snapshot on axis grab, mutate without recording per move, commit once on release (no-op if unchanged). Same rule for inspector drag commits.
* Parent-space correctness: gizmo basis from the entity's world matrix; translate converts the world delta through the inverse parent world matrix; rotate composes through the parent world rotation; scale applies along the entity's local basis. **World/local toggle** switches the basis.
* Snapping (translate step, 15° rotate, 0.1 scale) with a toolbar toggle; live delta readout to the UI; save → load → drag correctness.
* Touch sizing and no pick-through preserved from the existing implementation.

**Mandatory tests (native, ~10):** 60-event drag produces exactly one undo entry; parent-rotated translate/rotate/scale numeric assertions; non-uniform parent scale; world vs local basis; snapping quantisation; save/load then drag; undo during drag; cancel mid-drag leaves no entry. **Kotlin (~4):** mode/snap toggle state, delta readout.
**Exit criteria.** A long drag leaves one undo entry, and the object lands where the gizmo points under a rotated, non-uniformly scaled parent.
**Skills:** `forge-transform-animations`, `forge-3d-picking`.

---

### Stage 7 — Hierarchy actions *(Phase 5 · D13)*

**Scope.** Expand/collapse (persisted), rename with validation, create (empty/primitive), delete with child count in the confirmation, duplicate, **reparent** wired to the existing `reparentEntityCommand` with a tree picker that disables cycle-invalid targets, long-press context menu, component badges for all six component types, empty state.
**Native:** `reparent`, `createEntity`, `deleteEntity`, `duplicateEntity`, `renameEntity` commands reusing the AI tool implementations (one code path).
**Mandatory tests (native, ~8):** each command + undo, world transform preserved on reparent, cycle rejected, delete restores children, duplicate deep-copies. **Kotlin (~6):** tree flatten/expand/collapse, rename validation, reparent-target filtering.
**Exit criteria.** Every hierarchy action is undoable, updates selection and inspector, and works without the AI panel.
**Skills:** `disciplines/*`, `forge-scene-renderer`.

---

### Stage 8 — Inspector completion *(Phase 6 · D15, D16)*

**Scope.** id, parent, active toggle, name; transform with inline validation and a draft-state guard so engine echoes never clobber a focused field; component add/remove/enable for mesh/camera/light/rigid body/script; light type/colour/intensity/range/spot angle/shadow hint ("point-light shadows unsupported"); camera FOV/near/far/primary; rigid-body type/mass/friction/restitution/gravity/layers; material extended fields (emissive, strength, opacity, double-sided, specular tint).
**Native:** `setEnabled`, `addComponent`/`removeComponent`, `setCamera`, `setRigidBody`, `setMaterialExtended`; light routed through the existing `set_light_property` implementation; all undoable, all with typed errors.
**Mandatory tests (native, ~12):** one per command + undo + invalid-input rejection; component add/remove round-trip through save/load. **Kotlin (~6):** field draft/commit/validation reducer, echo-does-not-clobber.
**Exit criteria.** Every control maps to a real native field; nothing claims a capability the renderer lacks.
**Skills:** `jetpack-compose-performance`, `shader-programming`.

---

### Stage 9 — Materials and textures *(Phase 7)*

**Scope.** Material picker, swatch, four texture slots (assign/replace/remove/inspect), colour picker, opacity/double-sided; texture import into the asset DB with validation (dimensions, format, upload failure), reference counting, GPU release on removal; typed import results (success / unsupported / corrupt / missing texture / failure) shown in the console and as a snackbar.
**Native:** `assignTexture`, `clearTexture`, texture import + validation, `createMaterial`/`assignMaterial`/`deleteMaterial`/`listMaterials`.
**Mandatory tests (native, ~10):** assign/clear/replace with undo, delete-refusal while referenced, missing texture fallback, corrupt image rejection, serialisation of texture slots, GPU release on removal. **Kotlin (~4):** slot state, typed error rendering.
**Exit criteria.** Import a PNG from SAF and see it on the selected object in ≤ 3 taps, with a clear error for an unsupported format.
**Skills:** `forge-asset-pipeline`, `forge-mesh-loading`, `shader-programming`.

---

### Stage 10 — Asset browser *(Phase 8 · D14)*

**Scope.** Categories, search (debounced), grid/list, thumbnails with cache and missing badge, info sheet (path, size, type, references, hash), rename/delete/duplicate/refresh, reference-check before delete with the referencing entities listed, empty state.

**Native:** asset commands + offscreen thumbnail render + cache keyed by content hash.
**Mandatory tests (native, ~8):** rename/delete/duplicate, reference query, thumbnail cache invalidation, missing-file handling. **Kotlin (~6):** search filter, category grouping, thumbnail state.
**Exit criteria.** Deleting a referenced asset warns with the exact referencing entities and offers to re-point them.
**Skills:** `forge-asset-pipeline`.

---

### Stage 11 — Undo/redo hardening *(Phase 9)*

**Scope.** The remainder after Stage 2 (play guard) and Stage 6 (gesture coalescing): human-readable undo labels, history integrity after deletion of a referenced entity, material/component/reparent commands verified for dangling references, redo invalidation on new edit, capacity behaviour under long drags, undo across save/load boundaries per the documented policy (history cleared on load — stated explicitly in the UI).
**Mandatory tests (native, ~8):** every command type, ordering, redo invalidation, dangling reference safety, capacity under a long drag, undo label correctness.
**Exit criteria.** Each edit type is undoable in one step with a label that matches what happened.
**Skills:** `disciplines/*`.

---

### Stage 12 — AI editor completion *(Phase 10 · D17)*

**Scope.** New tools (`reparent_object`, `set_enabled`, `add_component`, `remove_component`, `set_camera`, `select_object`, `focus_selection`, `assign_texture`, `clear_texture`, `delete_material`, `set_material_extended`, `explain_script`, `validate_script`, `save_scene`), each declaring its capability bit; confirmation dialog for destructive tools in Scene/Full modes; "no success without engine confirmation" policy in `AiAgent`; typed error rendering with retry; per-project conversation history persistence; capability-aware refusal when the renderer cannot honour a request.
**Mandatory tests (native, ~10):** schema snapshots, capability gating per mode for every new tool, failure propagation. **Kotlin (~8):** confirmation required, success-suppression policy, history persistence, mode changes.
**Exit criteria.** "Delete the red cube and put a light inside the torus" performs exactly those operations, asks before deleting, and reports failure honestly.
**Skills:** `android-jni-security`, `forge-3d-picking`, `disciplines/*`.

---

### Stage 13 — Console *(Phase 11 · D27)*

**Scope.** Level filter chips, search, clear (`Logger::clear` command), copy-all, timestamps, source tags, command errors written into the logger, bounded list rendering.
**Mandatory tests (native ~3):** clear command, timestamps present, error routing. **Kotlin (~6):** filter/search reducer, incremental drain with gaps, bounded list.
**Exit criteria.** A failing import appears with a timestamp, its path, and a level filter that can isolate it.
**Skills:** `disciplines/*`.

---

### Stage 14 — Performance and measurement *(Phase 13 · D21, D22, D23)*

**Scope.** p95/p99 frame time, optional GPU timer query, cached inverse matrices, opaque/transparent sorting, feature-flagged instancing for repeated meshes, texture memory accounting + eviction, verified dirty rendering, and a benchmark scene + HUD toggle. Budgets are the ones in §7.1.
**Mandatory tests (native, ~5):** stats fields present and monotonic where expected, inverse-cache correctness, sort determinism, eviction frees reported bytes, dirty flag behaviour.
**Exit criteria.** Budget table computed for every metric: value **or** "not measured on device"; no improvement claimed without numbers.
**Skills:** `performance-optimization`, `android-profiler`, `jetpack-compose-performance`.

---

### Stage 15 — Test suite, CI, APK, documentation *(Phase 15)*

**Scope.** Raise the native suite to ≈ 120 and the Kotlin suite to ≈ 8 files / 60+ cases; shader checks 8 → 10; CI keeps native + shader + ABI + APK and adds Kotlin unit tests; documented APK artifact with SHA-256; docs: `STATUS.md`, `ARCHITECTURE.md`, `TESTING.md` (automated vs device), `PERFORMANCE.md` (method + numbers or "not measured"), `LIMITATIONS.md`, `SKILLS.md`.
**Exit criteria.** Final implementation report with per-feature status, file lists, architecture changes, skills per subsystem, test/build/CI results, APK link + size + SHA-256, known issues, device results (only if actually run), performance numbers (only if measured).
**Skills:** all, consolidated.

---

## 9. Skill → stage map (read before coding, not after)

| Stage | Skills to read (full `SKILL.md` + references) | Known adaptation needed |
| --- | --- | --- |
| 1 | `jetpack-compose-performance`, `android-profiler` | Compose guidance assumes Material3 defaults; adapt to a 1 Hz state stream and 3 breakpoints without whole-screen recomposition |
| 2 | `save-systems`, `forge-scene-renderer` | Skill assumes append-only journals; here the snapshot is an in-memory copy of the existing JSON scene format |
| 3 | `save-systems` | Atomic rename + backup instead of a journal; keep the skill's "validate before commit" discipline |
| 4 | `forge-3d-picking`, `forge-debug-lines`, `forge-scene-renderer` | forge skills assume SDL3 GPU; keep the pass structure, discard the API |
| 5 | `forge-3d-picking` | Skill assumes a BVH; AABB broad phase + per-mesh triangles first |
| 6 | `forge-transform-animations` | Reuse only the parent-space composition math |
| 7–8 | `disciplines/*`, `forge-scene-renderer`, `jetpack-compose-performance` | Engine-neutral; keep |
| 9–10 | `forge-asset-pipeline`, `forge-mesh-loading`, `shader-programming` | Skill assumes `.forgepak` content-addressed caches; adapt to the JSON asset index and sub-asset ids |
| 11 | `disciplines/*` | Undo semantics are engine-specific; skills inform boundaries only |
| 12 | `android-jni-security`, `forge-3d-picking` | Directly applicable (ExceptionCheck, `@Keep`, no C++ exceptions across JNI) |
| 13 | `disciplines/*` | Portable |
| 14 | `performance-optimization`, `android-profiler`, `jetpack-compose-performance` | Profiler requires a `.pftrace`; capture recipe documented, numbers only from a real device |
| 15 | all | — |

Not used as code sources: SDL3-GPU instancing/program skills (API-incompatible), the 53 upstream-only forge links (not installed), `collision-layers` (already implemented).

---

## 10. Risks and open decisions

| # | Risk | Mitigation |
| --- | --- | --- |
| R1 | Outline pass costs a draw call per selected object and may need stencil state that interacts with the shadow pass | Prototype in Stage 4 behind a flag; measure with the HUD; fall back to a projected-bounds highlight |
| R2 | Selection multi-select changes a core type (`Scene::selected_`) touched by many tests | Keep `selected()` as primary; add `selection()` alongside; migrate call sites incrementally |
| R3 | Play snapshot doubles scene memory for large scenes | Serialize to a compact JSON in memory (already the serializer format), cap by entity count, and document the bound |
| R4 | Coalescing changes undo semantics that existing tests assert | New tests assert "one entry per gesture"; keep per-command `editEntityCommand` for non-gesture edits so old tests stay valid |
| R5 | Compose recomposition at 1 Hz over a large hierarchy can stutter | Immutable state slices + `key`s + `derivedStateOf`; measure with the profiler in Stage 14 |
| R6 | No local Gradle/SDK/NDK in the sandbox — every stage is validated by CI, which adds latency | Keep stages small, one commit each, watch CI before proceeding |
| R7 | Device verification cannot be done by me | I will provide the APK + a scripted checklist; device results will be labelled "user-reported" or omitted |
| R8 | Texture assignment needs sampler binding checks on Mali-G68 | Validate with the existing `texture_loader` round-trip test plus a new material texture test; flag device-only risk |
| R9 | Adding fields to scene JSON can break v1 files | All new fields optional with defaults; serializer tests assert v1 load |
| R10 | Moving play/stop and save early touches code that existing tests already cover | Extend, never weaken: `editor_session_play_mode_runs_physics` and the five serializer tests stay untouched in intent; new tests are additive |
| R11 | Atomic save adds flash writes on a mid-range device | Temp + rename only on explicit save and autosave (≥ 60 s apart), never per frame; measured in Stage 14 |
| R12 | Snapshot memory for large scenes on an 8 GB device | JSON snapshot reuse of the existing format, entity-count cap documented, memory reported in `status` |

---

## 11. Acceptance-criteria → stage traceability (revised)

| User acceptance area | Stages |
| --- | --- |
| Dark phone-first shell, adaptive panels, toolbar, AI dock, console | 1, 13 |
| 1-finger select, 2-finger pan/pinch, orbit, sensitivity, clamps, reset, focus, frame-all, grid, axes, outline, gizmos, orientation indicator | 4, 5, 6 |
| Picking correctness, screen↔world, hierarchy/inspector sync, deletion safety, no camera leakage, multi-select-ready | 4, 5 |
| Gizmos: modes, world/local, snapping, numeric, touch-sized, no pick-through, parent transforms, save/load, one undo per gesture | 6 |
| Hierarchy: tree, expand, select, rename, create, delete + children + undo, reparent, badges, context menu, empty state, confirm | 7 |
| Inspector: id/parent/active, transform validation, immediate update, undo, no clobbering, components add/remove/enable, light/camera props | 8 |
| Materials: colour/metallic/roughness/maps/emission, texture import/assign/replace/remove/inspect, validation, immediate update, lights within limits | 9 |
| Assets: categories, SAF import, typed feedback, glTF fidelity, rename/delete/duplicate/refresh/search/info, reference warnings, thumbnails | 10 |
| Undo/redo: all ops, ordering, no duplicates, no dangling, redo-clear semantics, no edit during play | 2, 6, 11 |
| AI editor: tools, scene understanding, Lua, history, tool status, errors, confirmations, permissions, no false success | 12 |
| Console: levels, sources, filter/search, clear, timestamps, bounded, non-blocking | 1, 13 |
| Play/Pause/Stop: separation, simulation, pause preserves, **stop restores**, no invalid handles | 2 |
| Persistence: save/load all state, recovery, schema + migration, **interrupted-save protection**, backward compatibility | 3 |
| Performance: draw calls, overlays, no redundant uploads, no main-thread blocking, bounded allocations, texture/mesh memory, no background rendering, measured | 4, 14 |
| Testing: 74+8 baseline kept, new tests per stage, CI APK, automated vs device distinction | every stage, 15 |
| Deliverables: report, file lists, architecture changes, skills per subsystem, feature status, test/build/CI, APK + SHA-256, known issues, device + perf numbers, docs | 15 |

---

## 12. What this audit does **not** claim

* No device testing was performed. FPS, thermal behaviour, touch feel, and Mali-G68-specific texture behaviour are unknown.
* No performance improvement is claimed; there is no baseline yet.
* No feature is called complete merely because a control exists — §4 marks UI-only and partial states explicitly.
* The 74 native tests are the current baseline; they will not be reduced. Shader checks stay at 8 until Stage 15 raises them to 10.
* Milestone 3 is not started and is not planned here.

---

## 13. Approval status

**Approved with revisions on 2026-11-29.** Binding changes are recorded in §0.1; the revised stage order is in §8.

Still open, to be decided before Stage 1 lands its first commit (neither blocks starting):

1. **Console default position on a compact phone** — collapsed sheet (my recommendation) or always-visible strip. A collapsed sheet keeps the viewport at ≥ 70 % width/height; a strip costs ~132 dp.
2. **Undo policy across scene load** — history cleared on load (my recommendation, matches today's behaviour) versus persisted per scene. Clearing is simpler and already what the engine does.

Starting point: **Stage 1**, gate report for review before Stage 2.
