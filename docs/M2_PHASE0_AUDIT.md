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
* Selection outline: two ES 3.0-safe options (stencil-masked scaled-backface silhouette, or a screen-space edge pass). Decision deferred to Stage B with a measured draw-call budget.
* Grid major/minor: requires per-vertex colour or two meshes — a shader variant (`uUseVertexColor`) is the smaller change and stays within ES 3.0.
* Textures: `GL_RGBA8` / `GL_SRGB8_ALPHA8` only; no compressed formats (Mali-G68 supports ASTC, but adding it changes the asset pipeline — out of scope).
* Scene compatibility: any new fields (e.g. `enabled` already exists; per-material `textureScale` if added) must be **optional with defaults** so v1 files still load. Serializer tests enforce this.
* Skills: the remaining relevant skills are read **before** the stage that needs them (§9), not assumed.

---

## 8. Implementation plan (dependency-ordered)

Twelve stages. Each stage ends with: green native tests, green Kotlin tests, CI APK, a self-contained commit, and a doc update. No stage starts before the previous stage's tests are green.

### Stage A — Editor shell rework (Phase 1, D1, D5, D26, D28)

* **Kotlin:** new `EditorShell.kt` with `BoxWithConstraints`; full-bleed viewport; docks become overlay drawers (left/right) with scrim, toggled from the toolbar; console becomes a collapsible bottom sheet (drag handle + snap points, default collapsed on short screens); toolbar gains Select/Move/Rotate/Scale, a Settings entry, and Resume-while-paused; persistent error/snackbar host fed by `state.message` **and** command failures; tab + drawer state kept in `rememberSaveable`.
* **Kotlin:** `EditorViewModel.notify()` gains a one-shot event channel so the same message is not shown twice after recomposition.
* **Tests:** Kotlin JVM — message/event plumbing, drawer state reducer, `EditorState` folding from representative JSON payloads (new `EditorStateFoldTest`).
* **Exit:** on an 851 dp-wide screen the viewport is ≥ 70 % of width with both drawers closed; all toolbar actions reachable one-handed; an induced command error becomes visible.
* **Skills to read:** `jetpack-compose-performance`, `android-profiler`.

### Stage B — Viewport input and camera (Phase 2, D2, D7, D10, D11, D19, D20)

* **Kotlin:** `ViewportGestureController` — a pure-Kotlin state machine (no Android imports beyond a small `PointerSample` data class) implementing: touch-slop tap detection (ViewConfiguration slop), 1-finger orbit with sensitivity multiplier, 2-finger pan (centroid delta) + pinch (span ratio → `zoom` amount), gesture cancel, and a "gizmo claimed" latch. `EngineSurfaceView` delegates to it and sends `down/move/up/pan/zoom` with pointer counts.
* **Kotlin:** camera settings (orbit/pan/zoom sensitivity, invert Y), reset view, frame-all (new native `frameAll` command), orientation indicator drawn in Compose from the `camera` payload (yaw/pitch) — no GL work.
* **Native:** `frameAll` command (union of scene bounds → `Camera::focusOn`); `Camera::pan` clamped around the scene bounds; grid split into minor + major meshes (or per-vertex colour variant); `settings().drawGrid` already exists.
* **Native:** selection outline pass (stencil silhouette) behind a render setting, default on, one extra draw call per selected entity.
* **Kotlin:** `RENDERMODE_WHEN_DIRTY` with an explicit "needs frames" hint (2 frames after any command, continuous while playing or dragging).
* **Tests:** Kotlin — slop/tap/orbit/pan/pinch transitions, sensitivity clamping, no double-pick after drag (≈ 20 cases). Native — `frame_all_frames_scene`, `pan_is_clamped`, `outline_pass_adds_one_draw_call`, `grid_has_two_line_sets`.
* **Exit:** two-finger pan and pinch work with a single code path unit-tested on the host; tap selection survives 6 px of jitter; idle scene renders 0 frames.
* **Skills:** `forge-3d-picking`, `forge-debug-lines`, `forge-scene-renderer`.

### Stage C — Picking correctness and selection model (Phase 3, D6, D19)

* **Native:** triangle-accurate raycast against CPU mesh data with AABB broad phase; ray vs oriented bounds for non-mesh entities (lights/cameras) so they are selectable; `Scene` selection extended to a `std::vector<EntityId>` with `selected()` kept as "primary" for compatibility.
* **Kotlin:** inspector shows "N selected" state; hierarchy multi-highlight; selection cleared on delete (already native).
* **Tests:** ray-triangle unit tests, rotated-object pick, pick priority with nested bounds, light/camera pick, selection survives deletion of another entity, multi-select add/toggle.
* **Exit:** tapping a small object in front of a large one selects the small one; tests fail if AABB-only pick is reintroduced.
* **Skills:** `forge-3d-picking`, `math` notes in `disciplines/*`.

### Stage D — Gizmo correctness, modes, snapping, coalescing (Phase 4, D3, D8, D9, D18)

* **Native:** `beginEdit` / `commitEdit` session semantics: on `down`-with-axis, snapshot the entity; on each `move`, mutate without recording; on `up`, record **one** `editEntityCommand` with the pre-gesture state (no-op if unchanged). Same for Inspector drag commits.
* **Native:** transform math in the **parent's** space: gizmo basis = world matrix of the entity (rotation for move/rotate/scale), translate converts world delta through the inverse parent world matrix, rotate composes `parentWorldRotation⁻¹ * delta * parentWorldRotation`, scale applies along the entity's local basis; world/local toggle switches the basis.
* **Native:** snapping (translate grid, rotate 15°, scale 0.1) with a toolbar toggle; drag delta readout sent back to Kotlin for display.
* **Native:** guard undo/redo and all scene mutation while `playing_` (return a clear error), and block gizmo drags during play.
* **Tests:** single-undo-per-drag, parent-rotated translate/rotate/scale correctness (numeric assertions), world vs local, snapping quantisation, save → load → drag correctness, undo-during-play rejection.
* **Exit:** 60-event drag produces exactly one undo entry and the object lands where the gizmo pointed under a rotated, non-uniformly scaled parent.
* **Skills:** `forge-transform-animations`, `forge-3d-picking`.

### Stage E — Hierarchy actions (Phase 5, D13)

* **Native:** `reparent` command using the existing `reparentEntityCommand` (cycle-safe, world-transform preserving); `createEntity`, `deleteEntity`, `duplicateEntity`, `renameEntity` commands reusing the existing tool implementations (single code path with the AI tools).
* **Kotlin:** expand/collapse (collapsed-id set, persisted), rename dialog with validation, create menu (empty/primitive), delete confirmation naming child count, duplicate, long-press context menu (Rename · Duplicate · Reparent to… · Delete), reparent picker (tree modal, cycle-invalid options disabled), component badges for all six component types, empty state with a create action.
* **Tests:** native — create/delete/duplicate/rename/reparent via commands, each undoable, world transform preserved on reparent, cycle rejected; Kotlin — tree flatten/expand-collapse (pure function) + validation.
* **Exit:** every hierarchy action is undoable, updates selection/inspector, and is reachable without the AI panel.
* **Skills:** `disciplines/*` (editor architecture), `forge-scene-renderer` (badges semantics).

### Stage F — Inspector completion (Phase 6, D15, D16)

* **Native:** commands `setEnabled`, `addComponent`/`removeComponent` (mesh/camera/light/rigidBody/script), `setCamera` (fov/near/far/primary), `setRigidBody` (type/mass/friction/restitution/gravity/layers), `setMaterialExtended` (emissive, strength, opacity, double-sided, specular tint); light editing routed through the existing `set_light_property` implementation; all undoable and validated (glossy errors, no silent clamps).
* **Kotlin:** inspector sections per component with add/remove/enable toggles; parent breadcrumb; name field; light type/colour/intensity/range/spot angle/shadow hint ("point-light shadows unsupported by this renderer"); camera fov/near/far; rigid-body fields; material extended fields; inline validation with revert on escape and an error line under the field; draft-state guard so engine echoes never clobber a focused field.
* **Tests:** native — every new command + undo + invalid input rejection; Kotlin — field draft/commit/validation reducer.
* **Exit:** every property visible in the inspector maps to a real native field; nothing shown that the renderer cannot honour.
* **Skills:** `jetpack-compose-performance`, `shader-programming` (for material semantics).

### Stage G — Materials and textures (Phase 7, D16, D22)

* **Native:** `assignTexture` / `clearTexture` (slot enum), texture import into the asset DB with validation (dimensions, format, upload failure), reference counting, `deleteAsset` refusal while referenced, GPU texture release on removal, material browser commands (`createMaterial`, `assignMaterial`, `deleteMaterial`, `listMaterials`).
* **Kotlin:** material picker, swatch row, four texture slots with "Assign / Replace / Remove / Inspect" and a preview thumbnail, colour picker for base/emissive, opacity/double-sided toggles; import feedback as a typed result (success, unsupported format, corrupt file, missing texture, failure) shown in the console **and** as a snackbar.
* **Tests:** assign/clear/replace with undo, referenced-asset deletion refusal, missing texture fallback renders, corrupt PNG/JPG rejection, serialization round-trip of texture slots.
* **Exit:** a user can import a PNG from SAF and see it on the selected object in under 3 taps, with a clear error if the format is unsupported.
* **Skills:** `forge-asset-pipeline`, `forge-mesh-loading`, `shader-programming`.

### Stage H — Asset browser (Phase 8, D14)

* **Native:** asset commands for rename/delete/duplicate/refresh/info, category listing, reference queries, thumbnail render (offscreen FBO → RGBA → cache with content hash), cache invalidation on import/delete.
* **Kotlin:** category tabs, search with debounce, grid/list toggle, thumbnails with placeholder and missing badge, info sheet (path, size, type, references, hash), delete confirmation listing referencing entities, refresh, empty state.
* **Tests:** asset DB rename/delete/duplicate (with undo where applicable), reference query correctness, thumbnail cache key/invalidations, search filter (pure Kotlin).
* **Exit:** deleting a referenced asset warns with the exact referencing entities and offers to re-point them.
* **Skills:** `forge-asset-pipeline`.

### Stage I — Undo hardening (Phase 9)

* **Native:** coalescing rules finalised (gesture, field commit, drag); play-mode guard; undo/redo command results return depth + a human label; material/component/reparent commands verified for dangling-reference safety after deletion.
* **Kotlin:** undo/redo toolbar state, undo history list (optional, read-only), toast with the label of the undone step.
* **Tests:** extension of `test_undo` to 12+ cases covering every command type, ordering, redo invalidation, and history capacity under a long drag.
* **Exit:** a 5-second gizmo drag leaves exactly one undo entry; undoing a parent deletion restores children, components, and world transforms.

### Stage J — AI editor completion (Phase 10, D17)

* **Native:** new tools `reparent_object`, `set_enabled`, `add_component`, `remove_component`, `set_camera`, `select_object`, `focus_selection`, `assign_texture`, `clear_texture`, `delete_material`, `set_material_extended`, `explain_script` (reads the file and returns its text for the model), `validate_script` (syntax check via Lua), `save_scene` (project mode). Each declares its capability bit.
* **Kotlin:** confirmation dialog for destructive/dangerous tools (`delete_object`, `delete_material`, `write_project_file`, `save_scene`) whenever the mode is Scene/Full; a "success only after engine confirmation" policy in `AiAgent` (assistant text suppressed until the tool batch resolves); typed error rendering with a "Retry" action; conversation history persisted per project (JSON file); token/iteration status.
* **Tests:** registry schema snapshots, capability gating per mode for every new tool, confirmation-required path (Kotlin), tool-failure propagation, no-success-without-ok policy.
* **Exit:** "delete the red cube and put a light inside the torus" performs exactly the requested operations, asks before deleting, and reports failure honestly.
* **Skills:** `forge-3d-picking` (selection tools), `android-jni-security` (JNI surface), `disciplines/*`.

### Stage K — Console (Phase 11, D27)

* **Native:** `clearConsole` command; timestamps in `buildConsole`; command errors written into the logger (so they are visible and exportable).
* **Kotlin:** level filter chips, search field, clear button, copy-all, timestamp column, per-source tag filter, bounded Compose list with stable keys, no recomposition of the whole list (immutable slice).
* **Tests:** filter/search reducer, ring drain with gaps, error routing.
* **Exit:** a failing import appears in the console with a timestamp and the failing path.

### Stage L — Play/Pause/Stop correctness (Phase 12, D4, D18)

* **Native:** `Engine::play()` snapshots the scene (serialized JSON in memory) and the undo depth; `stop()` restores the snapshot, clears play-time mutations, and preserves the editor camera (not the play camera); `pause()` keeps simulation time frozen; edits rejected while playing (with an explicit error); physics handles rebuilt on both transitions; snapshot memory bounded.
* **Kotlin:** clear affordance — Play disables editing controls, Stop returns to the exact pre-play scene, Resume label appears while paused.
* **Tests:** play → move via physics → stop → transform equals pre-play; script spawn during play discarded on stop; pause/resume preserves velocities; undo depth unchanged by play; no invalid handles (physics stats consistent after transitions).
* **Exit:** "Stop" always returns to the scene the user had before pressing Play.

### Stage M — Performance and measurement (Phase 13, D20, D21, D22, D23)

* **Native:** frame-time p95/p99 in stats; GPU timer query behind a setting (ES 3.0 `EXT_disjoint_timer_query` if present, otherwise CPU-only); per-object inverse cached in the entity's world matrix update; transparent/opaque sort; optional instancing for repeated meshes (feature-flagged, measured); texture memory accounting + eviction of unreferenced GPU textures; `RENDERMODE_WHEN_DIRTY` interactions verified.
* **Kotlin:** performance HUD (fps, ms p95, draws, tris, textures, entities, memory) behind a toggle; benchmark scene command; exportable report line.
* **Numbers policy:** the report will contain **before/after measurements only if a device run is available**. I will publish the harness, the exact scene, and the raw numbers; without a device I will state "not measured" rather than claim an improvement.
* **Skills:** `performance-optimization`, `android-profiler` (requires `.pftrace`; will document how to capture), `jetpack-compose-performance`.

### Stage N — Persistence hardening (Phase 14, D12)

* **Native:** atomic save (write `scene.json.tmp` → fsync → rename → keep `scene.json.bak`); autosave on a timer and on background (Kotlin lifecycle hook); quarantine of corrupt files (`scene.json.corrupt-<ts>`) with a user-visible recovery dialog; versioned migration hook (`migrate(v1→v2)` seam, unused today); load validates before replacing the live scene (already true) and surfaces the error.
* **Kotlin:** save status (dirty indicator), "Recovered from backup" banner, save-on-exit guard.
* **Tests:** interrupted write simulation, backup recovery, corrupt-file quarantine, migration seam, byte-for-byte determinism of serialized output.
* **Skills:** `save-systems`.

### Stage O — Test suite, CI, APK, docs (Phase 15)

* **Targets:** native 74 → **≈ 120**; Kotlin 2 files → **≈ 8 files / 60+ cases**; shader checks 8 → 10 (add outline/precision cases).
* **CI:** keep native + shader + ABI + APK; add Kotlin unit test job and a `--warnings-as-errors` native build; publish APK artifact with SHA-256.
* **Docs:** `docs/STATUS.md` rewrite, `docs/ARCHITECTURE.md` update, `docs/TESTING.md` (automated vs device), `docs/PERFORMANCE.md` (method + numbers or "not measured"), `docs/LIMITATIONS.md`, `docs/SKILLS.md` (which skill informed which subsystem and what had to be adapted for GL ES 3.0).
* **Deliverable:** final implementation report with modified/new file lists, per-feature completion table, test/build/CI results, APK link + size + SHA-256, known issues, device results (only if actually run), perf numbers (only if measured).

---

## 9. Skill → stage map (read before coding, not after)

| Stage | Skills to read (full `SKILL.md` + references) | Known adaptation needed |
| --- | --- | --- |
| A | `jetpack-compose-performance`, `android-profiler` | Compose guidance assumes Material3 defaults and `LazyColumn` keys; adapt to a 1 Hz state stream (avoid whole-screen recomposition) |
| B | `forge-3d-picking`, `forge-debug-lines`, `forge-scene-renderer` | forge skills assume SDL3 GPU + Vulkan/D3D12; keep the pass structure, discard the API surface |
| C | `forge-3d-picking` | Triangle picking skill assumes a BVH; start with AABB broad phase + per-mesh triangles, no BVH |
| D | `forge-transform-animations` | Skill animates transforms over time; reuse the parent-space composition math only |
| E–F | `disciplines/*` (editor architecture), `forge-scene-renderer` | Engine-neutral; keep |
| G–H | `forge-asset-pipeline`, `forge-mesh-loading` | Skill assumes `.forgepak` derived caches and SHA-256 content addressing; adapt to the existing JSON asset index and sub-asset ids |
| I | `forge-scene-renderer`, `disciplines/*` | Undo semantics are engine-specific; skills only inform the boundaries |
| J | `android-jni-security`, `forge-3d-picking` | JNI guidance is directly applicable (ExceptionCheck, `@Keep`, no C++ exceptions across JNI) |
| K–L | `disciplines/*`, `save-systems` | Bounded console + snapshot/restore guidance is portable |
| M | `performance-optimization`, `android-profiler`, `jetpack-compose-performance` | Profiler requires a `.pftrace`; will document the capture recipe |
| N | `save-systems` | Skill favours append-only journals; adapt to atomic rename + backup, matching the existing JSON schema |

Skills that turned out **not** to apply and will not be used as code sources: SDL3 GPU program/instancing skills (API-incompatible), the 53 upstream-only forge links (not installed), `collision-layers` (physics already has layers).

---

## 10. Risks and open decisions

| # | Risk | Mitigation |
| --- | --- | --- |
| R1 | Outline pass costs a draw call per selected object and may need stencil state that interacts with the shadow pass | Prototype in Stage B behind a flag; measure with the HUD; fall back to a projected-bounds highlight |
| R2 | Selection multi-select changes a core type (`Scene::selected_`) touched by many tests | Keep `selected()` as primary; add `selection()` alongside; migrate call sites incrementally |
| R3 | Play snapshot doubles scene memory for large scenes | Serialize to a compact JSON in memory (already the serializer format), cap by entity count, and document the bound |
| R4 | Coalescing changes undo semantics that existing tests assert | New tests assert "one entry per gesture"; keep per-command `editEntityCommand` for non-gesture edits so old tests stay valid |
| R5 | Compose recomposition at 1 Hz over a large hierarchy can stutter | Immutable state slices + `key`s + `derivedStateOf`; measure with the profiler in Stage M |
| R6 | No local Gradle/SDK/NDK in the sandbox — every stage is validated by CI, which adds latency | Keep stages small, one commit each, watch CI before proceeding |
| R7 | Device verification cannot be done by me | I will provide the APK + a scripted checklist; device results will be labelled "user-reported" or omitted |
| R8 | Texture assignment needs sampler binding checks on Mali-G68 | Validate with the existing `texture_loader` round-trip test plus a new material texture test; flag device-only risk |
| R9 | Adding fields to scene JSON can break v1 files | All new fields optional with defaults; serializer tests assert v1 load |

---

## 11. Acceptance-criteria → stage traceability

| User acceptance area | Stage |
| --- | --- |
| Dark phone-first toolbar + collapsible panels + AI dock + console | A, K |
| 1-finger select, 2-finger pan/pinch, orbit, sensitivity, clamps, reset, focus, frame-all, grid, axes, outline, gizmos, orientation indicator | B, C, D |
| Picking correctness, screen↔world, hierarchy/inspector sync, deletion safety, no camera leakage, multi-select-ready | B, C |
| Gizmos: modes, world/local, snapping, numeric, touch-sized, no pick-through, parent transforms, save/load | D, F |
| Hierarchy: tree, expand, select, rename, create, delete + children + undo, reparent, badges, context menu, empty state, confirm | E |
| Inspector: id/parent/active, transform validation, immediate update, undo, no clobbering, components add/remove/enable, light/camera props | F |
| Materials: colour/metallic/roughness/maps/emission, texture import/assign/replace/remove/inspect, validation, immediate update, lights within limits | G |
| Assets: categories, SAF import, typed feedback, glTF fidelity, rename/delete/duplicate/refresh/search/info, reference warnings, thumbnails | H |
| Undo/redo: all ops, ordering, no duplicates, no dangling, redo-clear semantics | D, E, I |
| AI editor: tools, scene understanding, Lua, history, tool status, errors, confirmations, permissions, no false success | J |
| Console: levels, sources, filter/search, clear, timestamps, bounded, non-blocking | A, K |
| Play/Pause/Stop: separation, simulation, pause preserves, stop restores, no invalid handles | L |
| Performance: draw calls, overlays, no redundant uploads, no main-thread blocking, bounded allocations, texture/mesh memory, no background rendering, measured | B, M |
| Persistence: save/load all state, recovery, schema + migration, interrupted-save protection, backward compatibility | N |
| Testing: 74+8 baseline kept, new tests, CI APK, automated vs device distinction | O (and every stage) |
| Deliverables: report, file lists, architecture changes, skills per subsystem, feature status, test/build/CI, APK + SHA-256, known issues, device + perf numbers, docs | O |

---

## 12. What this audit does **not** claim

* No device testing was performed. FPS, thermal behaviour, touch feel, and Mali-G68-specific texture behaviour are unknown.
* No performance improvement is claimed; there is no baseline yet.
* No feature is called complete merely because a control exists — §4 marks UI-only and partial states explicitly.
* The 74 native tests are the current baseline; they will not be reduced. Shader checks stay at 8 until Stage O raises them to 10.
* Milestone 3 is not started and is not planned here.

---

## 13. Approval gate

Work on source code begins only after this audit and the implementation plan are approved. Two decisions are worth confirming before Stage A:

1. **Layout approach:** overlay drawers + collapsible console for phones (keeps landscape as today) versus making the editor adapt between landscape/portrait. My recommendation: drawers, landscape-first, with portrait supported by stacking (tablet stays side-by-side).
2. **Order confirmation:** A → B → C → D → E → F → G → H → I → J → K → L → M → N → O, each with its own commit and CI run.
