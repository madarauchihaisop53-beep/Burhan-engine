# Milestone 2 — stage log

One entry per stage. Each entry records what changed, what was tested, what CI reported, and
what is honestly still missing. Device results are only ever listed when a physical run happened.

---

## Stage 1 — Adaptive editor shell

**Commits:** `66995d8` (stage 1) · `a126e2c` + `352d3b5` (review round 1) · `6f34bb3` (review round 2)
**Status:** implemented, CI green, awaiting review. Stage 2 not started.

### What changed

The editor was a fixed `Row`: 212 dp left dock + 286 dp right dock + 132 dp console, with the
viewport squeezed into whatever was left. On a phone that left no usable viewport at all, and no
panel could be closed. It is now a real adaptive shell.

| File | Change |
| --- | --- |
| `editor/shell/LayoutBreakpoint.kt` | **new** — width classes (compact < 600 dp, medium 600–899, expanded ≥ 900) and a resolved `ShellLayout` (panel modes, dock widths, toolbar rows, console default) |
| `editor/shell/ShellPanels.kt` | **new** — which panels are open, with pure open/close/switch/exclusive reducers and per-layout defaults |
| `editor/shell/MessageLedger.kt` | **new** — `EditorEvent`, `EventLevel` and the de-duplication window for notifications |
| `editor/shell/EditorToolbar.kt` | **new** — two-row adaptive toolbar: identity, Save, Undo, Redo, Select/Move/Rotate/Scale, Play/Pause/Stop, Settings, Close, and panel toggles; both rows scroll rather than clip on narrow widths |
| `editor/shell/EditorShell.kt` | **new** — layout: docked columns on wide screens, overlay drawers with a scrim on phones, collapsible console sheet, and a saveable panel state |
| `editor/EditorActivity.kt` | rebuilt the screen around `EditorShell`; the GL surface is created in a dedicated `ViewportSurface` composable; snackbar host fed by `viewModel.events`; Back closes open panels first |
| `editor/EditorViewModel.kt` | one-shot `events` flow; command failures are logged to the console (tag `Editor`, level `ERROR`) and shown as a snackbar; `notify()` now emits too; `paused` folded from engine status |
| `editor/EditorState.kt` | added `paused` |
| `AndroidManifest.xml` | editor orientation `sensorLandscape` → `user` so the adaptive layout can actually be used in portrait |

### Review corrections (round 1)

| Finding | Resolution |
| --- | --- |
| **Panel state did not survive rotation** — `adaptTo()` reset everything on a width-class change | Selection and visibility are now independent fields; `adaptTo()` keeps the selected tab on both sides, keeps the console exactly as the user left it, keeps open panels open and only changes their presentation, opens a dock that becomes available from a closed drawer, and (compact can only show one drawer) keeps the side that was docked. Five rotation scenarios are tested, including a full round trip. |
| **Reported 30 JVM cases, files contained 29** | Corrected throughout. The files did contain 29; with the new rotation and metric coverage the suite is now **50**, counted from `@Test` occurrences rather than estimated. |
| **Layout validation for 360 / 411 / 800 / 1280 dp, portrait and landscape** | Added `ShellMetrics` — the actual allocation function `EditorShell` calls — and 13 tests over six size/orientation pairs. Pure-logic tests are now explicitly separated from rendered-layout tests in this document, with a manual device checklist for the part CI cannot run. |
| **Keep 74 native tests and 8 shader checks; do not weaken tests** | Untouched. The one failing test from `a126e2c` was fixed by correcting the model, not the assertion; no test was deleted, skipped or relaxed. |
| **Re-run CI, update the gate report** | Runs listed below. `46278607125` is green on `352d3b5`. |

### Review corrections (round 2)

| Finding | Resolution |
| --- | --- |
| `ShellMetrics` added 1 dp per open dock, although `SideColumn` receives `layout.leftDockWidthDp` as its complete outer width with the divider inside it | Dock width is now exactly `layout.leftDockWidthDp`. On an 800 dp screen with the 232 dp medium dock the viewport is **568 dp** (was 567); at 1280 dp with both expanded docks it is **782 dp** (was 780). |
| Same class of error in the console path (found while fixing the above) | The modelled sheet height carried a divider that the composable also draws, and the overlay omitted the sheet's own top divider. The metric now reports the list height only (clamped 120–260) and counts `divider + header + divider` around it, so overlay = 294 dp at the expanded default instead of an inconsistent 294/295 pair. |

Two new tests pin the metric to the composable geometry — `openDockWidthsEqualTheColumnsSideColumnIsLaidOutWith` and
`openConsoleOverlayEqualsItsParts` — so a future edit that re-adds a divider fails immediately.

### Why it is structured this way

* **The viewport never moves between composition slots.** Docked columns are always composed
  (a zero-width spacer when closed), so the `AndroidView` holding the `GLSurfaceView` keeps its
  position in the `Row`. Moving it would recreate the surface and drop the GL context — the
  engine's scene survives, but the visible flicker and reload cost would not.
* **Layout rules are pure Kotlin.** Breakpoints, panel defaults and reducers have no Android
  dependency, so the rules that caused the phone defect are unit-tested on the host instead of
  being verified by eye on a device I cannot run.
* **Notifications have one path.** A failed command now sets `state.message` (still used by the
  pre-graphics veil), writes an `ERROR` line to the console, and emits one snackbar event.
  `MessageLedger` stops the engine's cascade (one failure per dependent command) from producing
  five identical toasts a second.

### Tests added

`app/src/test/java/com/burhan/engine/editor/shell/` — **50 JVM cases**, no Android framework
(the round-1 report said 30; the three files it described actually contained 29):

| File | Cases | Covers |
| --- | --- | --- |
| `LayoutBreakpointTest` | 10 | thresholds, per-breakpoint panel modes, dock widths, 851 dp landscape, `forWidth` ↔ `forBreakpoint` agreement |
| `ShellPanelsTest` | 20 | defaults per width class, open/close/switch, exclusive drawers, remembered tabs, console toggle, `closeAll`, and five rotation scenarios (dock→drawer, drawer→dock, tablet→phone, phone→tablet, round-trip) |
| `ShellMetricsTest` | 15 | space allocation at 360×800, 411×891, 800×360, 891×411, 800×1280 and 1280×800; dock widths, drawer cap, console clamp, closed-console cost, tiny-window safety, and two geometry invariants that tie the model to `SideColumn` / the console sheet |
| `MessageLedgerTest` | 7 | first message, suppression window, re-emission, distinct messages, blank input, bounded tracking, `clear()` |

**Pure tests vs rendered tests — an explicit boundary.** All 52 cases are *pure*: breakpoints,
reducers and the geometry arithmetic the layout performs. They prove the shell's decisions and
its space budget; they cannot prove how Compose paints them. Rendered-layout coverage needs an
emulator or a device and this project runs neither in CI, so that gap is covered by the manual
checklist at the end of this document, not by a test that pretends to exist.

Baseline preserved: **74 native tests and 8 shader checks**, untouched and unmodified.

### Build and CI — automated

| Run | Commit | Result |
| --- | --- | --- |
| 46276846535 | `66995d8` stage 1 | **success** |
| 46277234516 | `3928961` CI publishing fix | **success** |
| 46278187506 | `a126e2c` review corrections | **failure** — `ShellPanelsTest.closeAllReleasesEverythingButRemembersSelections`, see below |
| 46278607125 | `352d3b5` panel model fix | **success** |
| 46281283051 | `6f34bb3` metrics corrected | **success** |

| Item | Result |
| --- | --- |
| Native suite | 74 / 74 (baseline, unchanged) |
| Shader checks | 8 / 8 (baseline, unchanged) |
| Kotlin suite | 52 cases, compiled and executed by `testDebugUnitTest`, green on `6f34bb3` |
| Debug APK (`debug-latest`) | 13,345,958 bytes · sha256 `87273ff14766b2efb751f32e6f0eba6d12ad046a6bb0ef7e2213134652331594` |

**The failure was real and the fix was in the model, not the test.** `a126e2c` stored the
selected tab only inside `left`/`right` (nullable) and remembered it separately in
`leftTab`/`rightTab`; the two could disagree, so a panel could be constructed open on one tab
while "remembering" another, and closing it appeared to switch the selection. `352d3b5` splits
selection (`leftTab`/`rightTab`) from visibility (`leftOpen`/`rightOpen`) with `left`/`right`
derived, which makes the invalid state unrepresentable. The failing assertion is unchanged.

**Device: not run.** Nothing was installed on a phone. Touch feel, drawer ergonomics and the
portrait layout remain unverified on hardware. Per-case results are not reproduced here because
the sandbox cannot download the test XML or the APK; the job-level result is the evidence.

### Manual layout checklist (closes the rendered-test gap)

On a device (Developer options → "Smallest width" or a foldable/resizable window), confirm at
360, 411, 800 and 1280 dp, portrait and landscape:

1. The viewport fills the width when panels are closed; no panel ever overlaps the toolbar.
2. Opening the left panel on a phone shows a drawer with a scrim; tapping the scrim closes it.
3. At 800 dp the left panel is docked and the right panel is a drawer.
4. At 1280 dp both panels are docked and the console is open.
5. Rotating keeps the selected tabs; a docked panel becomes a drawer and vice versa; the console
   keeps the open/closed state the user gave it.
6. Back closes open panels before leaving the editor.
7. The console opens from the toolbar `Log` chip and closes from its own `Hide` control.

### Known limitations after this stage

* **Resume is not implemented.** While paused the toolbar shows a non-interactive `Paused` chip
  instead of a Resume button that would silently restart physics. Resume arrives with the
  play-mode snapshot (Stage 2). — **Closed in Stage 2** (below).
* **Console is still a plain list** — no filters, search, clear or timestamps until Stage 13.
  Errors do appear in it now, which they did not before. A closed console costs the viewport
  nothing (it is opened from the toolbar `Log` chip), so the 32 dp handle that used to sit there
  is gone.
* **Drawers do not animate.** They open and close instantly; motion polish is deferred so the
  behaviour is testable first.
* **Panel adaptation has documented rules**, not magic: selection survives, console state
  survives, an open panel stays open as a drawer, a closed drawer opens when it becomes a dock,
  and compact shows at most one drawer (the previously docked side wins). All five are tested.
* **Settings opens the AI provider dialog.** A general settings surface (sensitivity, snapping,
  theme, autosave) lands with the stages that introduce those settings.
* **Landscape is no longer forced.** If the user's device is locked to portrait, the editor is
  now portrait — the layout handles it, but the ergonomics of a portrait 3D viewport have not
  been validated on hardware.
* **No device verification.** Not installed on a phone; touch feel, drawer ergonomics and the
  portrait layout are unverified on hardware.

---

## Stage 2 — Play mode, pause/resume, scene restoration

Commits: `0cf00c6` (plan, written before any source change), `da147b2` (engine + bridge),
`8f6587d` (editor UI), plus this report. Stage 1's "resume is not implemented" limitation is
closed here.

### Defects found in Phase 0 and fixed

| # | Defect | Evidence | Fix |
| --- | --- | --- | --- |
| D4 | Stop never restored the scene; physics/Lua mutated editor data permanently | `Engine::stop()` only reset scripts, cleared physics, cleared the pose override | Snapshot at Play, exact restore at Stop |
| S2-1 | `play()` had no state guard and no snapshot | any button press entered play | explicit state machine, errors on invalid transitions |
| S2-2 | `pause(bool)` accepted any state; no resume path existed | session passed the payload straight through | `pause()` validates, is idempotent, `resume()` added |
| S2-3 | Nothing stopped editor or AI commands from writing while playing | every command executed regardless of `playing_` | 24 commands rejected while playing, second guard inside `applyTool` |
| S2-4 | Viewport gizmo drags could edit the runtime scene | only the *press* was guarded | viewport input is inert during play |
| S2-5 | A 100 ms stall became one solver step after resume | delta clamped but never zeroed | first frame after Play/Resume steps with `dt = 0`; negative/NaN deltas ignored |
| S2-6 | Backgrounding left the game running and accumulating time | nothing paused on `onPause` | activity auto-pauses a running game (pure predicate, tested) |

### Why the snapshot is a `Scene` value copy, not JSON

The first implementation serialised the scene with `SceneSerializer::toJson` and parsed it back
on Stop. Local verification rejected it: rotations are stored as **Euler degrees** in the file
format but as **quaternions** at runtime, so a round trip drifts ~1e-6° per cycle (the test
oracle caught `50.0, 35.0` coming back as `49.999996, 34.999992`), and the material map came back
in a different iteration order. "Exact restoration" is a requirement, so the snapshot became a
value copy of the same `Scene` type: bit-exact floats, no string allocation, no parse, and a
restore (`scene_ = std::move(*runtimeScene_)`) that cannot fail and cannot leave a half-written
scene. It is not a second scene system — same type, same invariants, same serializer untouched.

Cost: `sizeof(Entity)` plus its strings per entity, assets referenced by `AssetId` only. A
200-entity scene snapshots to ~74 KB (estimate) with **no** mesh, texture or GPU duplication.

### What changed

**Engine (`runtime/engine.{hpp,cpp}`)**

* `play()` — copies the scene into `std::optional<Scene>`, resets script errors, re-instantiates
  scripts, syncs physics, applies the scene camera pose, measures its own cost.
* `pause(bool)` / `resume()` / `stop()` — validated transitions; `stop()` tears down scripts and
  physics **before** replacing the scene, then restores, re-syncs render settings and the render
  camera, and frees the snapshot. Undo/redo and the editor camera are never touched.
* `update(dt)` — nothing runs outside play or while paused; delta is rejected when
  negative/NaN, clamped to 100 ms (physics clamps again at 50 ms), and zeroed on the first
  frame after Play/Resume.
* Status gains `playTime`, `runtimeSnapshotBytes` (estimate), `playStartCostMs`.

**Bridge (`editor_bridge/editor_session.cpp`)**

* `play` / `pause` / `resume` / `stop` return real state or an explicit error; `resume` is new.
* A single `isSceneMutation()` list (18 tool-mapped commands + `tool`, `undo`, `redo`,
  `saveScene`, `reloadScene`, `importAsset`) is rejected while playing, with a second guard in
  `applyTool` for the AI path.
* Viewport events are inert during play: no gizmo drags, no orbit/pan/zoom, no tap re-selection.

**Editor (`shell/PlaybackState.kt`, `shell/EditorToolbar.kt`, `EditorViewModel`, `EditorActivity`)**

* Pure mapping from `(playing, paused)` to mode, transport chips, editing permission and badge.
* Play → Pause + Stop + `Playing` badge; Paused → Resume + Stop + `Paused` badge; Save, Undo,
  Redo and gizmo chips are dimmed and inert while the game owns the scene. Panel toggles stay
  live, because looking at a panel is not editing.
* Replies fold into state immediately, so the transport never waits for a status poll.
* `onPause` pauses a running game before the GL thread stops.

### Tests added

`app/src/main/cpp/tests/test_play_mode.cpp` — **19 native cases** covering the 14 required areas:
snapshot creation and size, exact restore after physics, runtime-created entities removed,
runtime-deleted entities restored with their components, component/material/name edits reverted,
undo/redo depth and usability preserved, selection + scene name + editor camera preserved,
pause freezes physics *and* script time, resume continues without a delta spike, pause
idempotency, invalid transitions, 30-second frame clamped to 100 ms, negative/NaN deltas
ignored, failing Lua script reported without breaking play or restore, five play/stop cycles
byte-identical, session-level edit blocking (including viewport and AI commands), a scene load
refused while playing, and the transport state document the toolbar consumes.

`app/src/test/java/com/burhan/engine/editor/shell/PlaybackStateTest.kt` — **11 JVM cases**: every
mode's chips, stale `paused` flag, Stop always reachable, no duplicate chips, no Play while
playing, no Resume when running, editing allowed only in edit mode, background auto-pause.

### Verification — this sandbox finally had a host compiler

Earlier stages could only be verified by CI. This session `g++ 12.2` was present, so the whole
suite was built and run locally before pushing:

| Check | Result |
| --- | --- |
| Native suite (host, `-O2 -Wall -Wextra`) | **93 / 93** (74 preserved + 19 new), zero warnings from new code |
| Native suite under AddressSanitizer | clean (no leaks, no UB reported) |
| Shader checks | 8 / 8 (unchanged) |
| Kotlin suite | 63 cases (52 + 11), compiled and run by CI |
| APK (`debug-latest` at `8f6587d`) | 13,378,726 bytes · sha256 `7cc8a43c8b91cd07914611c18d397cef391d1a3cd52dc0f492424042b10aeab3` |

The one real bug local verification caught in Stage 2 *before* CI was the lossy JSON round trip;
the earlier local crash was a stale-object ABI mismatch in my own scratch build, not engine code
(after a full rebuild the suite was green, and ASan agreed).

### CI — automated

| Run | Commit | Result |
| --- | --- | --- |
| 46396882134 | `da147b2` engine + bridge | **success** |
| 46397043837 | `8f6587d` editor UI | **success** — native tests, `assembleDebug testDebugUnitTest`, APK verify, release publish, wrapper smoke test all green |
| 46397853879 | `f5bf10d` load guard + 93rd case | **success** — every step green (only the failure-diagnostics publisher is skipped, as designed) |

APK at the final commit `f5bf10d`: 13,378,726 bytes · sha256
`6e8b215f35b7b51b337b71c304f80cc0f903898798d49e674ced083966cbf31d`.

### Performance — measured vs estimated

Measured on this host (x86-64, `g++ -O2`, 200-entity scene, 50 play/stop cycles):

| Operation | Measured |
| --- | --- |
| `play()` (snapshot + script reset + physics sync) | 0.017 ms average, 0.047 ms worst |
| `stop()` (teardown + restore + render settings) | 0.006 ms average, 0.007 ms worst |
| `update()` while playing (physics + scripts) | 0.0056 ms per frame |
| Snapshot footprint, 200 entities | ~74 KB (estimate, computed from `sizeof(Entity)` + strings) |

**Not measured:** anything on a Galaxy A17 5G. These are desktop numbers with a different
allocator and no ARM; treat them as an order-of-magnitude check, not a device result. The A17
budget (≥30 fps, p95 ≤ 33 ms at 200 entities) remains unproven on hardware.

### Manual device checklist for this stage

1. Press Play: toolbar shows `Pause`, `Stop` and a `Playing` badge; Save/Undo/Redo/gizmos dim.
2. Let the cubes fall, then press Stop: every cube returns to its authored position, name,
   material and selection; undo/redo still work.
3. Press Play, Pause: the frame freezes (no falling, no script motion). Resume: motion continues
   from the paused pose, no jump.
4. Press Pause twice, Resume twice, Stop twice: no crash, no stuck state, console shows the
   rejected duplicate as an error where it is invalid.
5. During play, drag in the viewport: nothing moves. Tap: selection does not change.
6. Send the app to the background while playing, return: the game is paused, not merely frozen
   mid-fall, and resuming is smooth.
7. Rotate the device during play: transport stays reachable in both orientations.

### Known limitations after this stage

* **`on_destroy` is not invoked on Stop.** Script instances are unref'd (no leak) but a script's
  teardown hook never runs; that needs an entity-lifetime pass, not a snapshot fix.
* **Inspector fields stay enabled during play.** The engine rejects the write and the console
  shows `editing is disabled in play mode`, but the field itself is not greyed out. Panel-level
  read-only states land with the Inspector stage.
* **Render settings are view-only during play, but the scene copy wins on Stop.** Toggling
  shadows during play reverts with the restored scene, which is correct for content but
  surprising for a preference; splitting view preferences from scene state is a later cleanup.
* **Process death loses the session.** The engine (and therefore the snapshot) lives in the
  Activity's ViewModel; configuration changes keep it, process death does not. The scene reloads
  from disk, which is the right recovery, but a half-played session is not resumed.
* **No device verification.** Nothing was installed or measured on a phone for this stage.

---

## Stage 2.5 — Intermittent button input (defect report from the A17)

Full investigation: `docs/M2_INPUT_AUDIT.md` (written before any code change). This section
records the fix and its status.

### Root cause

The editor window is edge-to-edge — enforced by the platform on Android 15+ for `targetSdk 35` —
and the app applied **no window insets anywhere**. The Compose tree therefore started at `y = 0`
of the window, so toolbar row 1 (Play/Pause/Stop, Save, Undo/Redo, Settings, Close) and the
console handle were drawn inside the status-bar and navigation-bar strips. Those strips belong to
**system windows**, which receive the touch before the app does. Row 1 is 38 dp tall and a status
bar is 24–32 dp, so roughly the top two-thirds of every transport chip was a dead zone — which is
exactly why some taps worked and others produced nothing at all.

The silence had two independent causes: a lost touch never reaches the app, and a command that
reached the app but could not be sent was dropped without a message (`EditorViewModel.send()`
returned early), plus an identical error was suppressed for 1.5 s by `MessageLedger`.

### What changed

| Change | File |
| --- | --- |
| `enableEdgeToEdge(SystemBarStyle.dark(TRANSPARENT))` + `WindowInsets.safeDrawing` padding on the screen root | `EditorActivity`, `MainActivity` |
| Pure readiness gate; a user-initiated command that cannot be sent reports an error instead of vanishing | `shell/CommandGate.kt`, `EditorViewModel` |
| A failed user tap always reports, even inside the de-duplication window (which still protects the 1 Hz refresh loop) | `EditorViewModel.emit/reportError` |
| `InputTrace` boundary tracer: chip press + window coordinates, layout insets, command queued, command dropped with reason, native reply, viewport touch | `InputTrace.kt`, `PanelChip`, `EngineSurfaceView`, `EditorViewModel` |

Button sizes, the layout model and the renderer were **not** touched, per instruction.

### Tests

| Check | Result |
| --- | --- |
| `CommandGateTest` (new) | 10 JVM cases: readiness truth table, distinct reasons, the user-initiated set, quiet refresh commands |
| Kotlin suite | 73 cases (63 + 10) |
| Native suite | 93 / 93 (no native code touched) |
| Shader checks | 8 / 8 |

### CI

| Run | Commit | Result |
| --- | --- | --- |
| 46404563992 | `bd53e39` | **failure** — my own Compose API mistakes: `WindowInsets.safeDrawing` read inside `LaunchedEffect` (it is a `@Composable` getter) and `calculateLeftPadding()` without a `LayoutDirection` in Compose 1.7 |
| 46405109835 | `e9a1178` | **success** — native tests, `testDebugUnitTest`, APK verify, release publish, smoke test |

APK `debug-latest` at `e9a1178`: 13,378,726 bytes · sha256
`5663211e35ed3dab6afac019301edf4cb5bbf4bb0bfe01ad26a9067cb64aefc2`.

The failure was diagnosed from the workflow's `::error::` annotations (Kotlin diagnostics in the
PR comment are truncated to the log tail; check-run annotations carry the file, line and message).

### Device verification — required, not yet performed

No device is attached to this environment, so the fix is verified by build, tests and static
reasoning only. On the A17, with the trace enabled:

```
adb shell setprop log.tag.BurhanInput DEBUG
adb logcat -s BurhanInput
```

1. A working tap must print `tap 'Play'` then `queued 'play'` then `reply 'play' ok`.
2. A tap that produces **no** `tap` line means the touch never reached Compose — the trace's
   `layout … insets t=… b=…` line then says how tall the strips are; if that recurs after this
   fix, the touch is being consumed by something other than the system bars and the log localises
   it immediately.
3. Run the full matrix: Play, Pause, Resume, Stop, Save, Undo, Redo, Settings, panel toggles,
   drawers, console expanded/collapsed, rapid repeated taps, portrait and landscape.
4. Expected improvements to confirm: portrait equals landscape, top and bottom halves of a chip
   behave the same, and the project/scene name no longer sits under the clock.

### Known limitations after this fix

* **Chips are still ~26 dp tall** (below the 48 dp touch-target guideline) and the toolbar is
  still a horizontally scrolling row, so a finger that drifts more than the touch slop starts a
  scroll and cancels the click. This is I3 in the audit; it belongs with the Stage 4 input work,
  and enlarging chips would have masked the cause instead of fixing it.
* **The keyboard now shrinks the editor** (`safeDrawing` includes the IME), which is correct but
  new: the AI panel's input stays visible instead of being covered.
* **`enableEdgeToEdge` applies to both activities.** On API < 35 the app now also draws behind the
  bars and pads them out itself, so the contract is identical on every version.

---

## Stage 2b — Asset import audit (Problem A / Problem B)

**Commit:** `11576df` · **Report:** [`docs/M2_ASSET_AUDIT.md`](M2_ASSET_AUDIT.md)
**Status:** fixes implemented, CI green, APK published. Not merged. Stage 3 not started.

The knight GLB could not be uploaded into this environment, so the reproduction uses synthetic
assets generated by `scripts/make-synthetic-assets.py` (7 files under
`app/src/main/assets/samples/m2/`, 2.2–3.2 KB each, byte-deterministic). **No claim in this stage is
about the knight file.**

### What was actually broken

| # | Defect | Evidence | Fix |
| --- | --- | --- | --- |
| B1 | A failed import left a persisted, empty asset record | truncated GLB → `ok=0` while the asset count went 10 → 11, record survived restart | `importFile` rolls back every registration made by the call |
| B2 | Imported geometry was never rebuilt, so a saved model came back empty | after a fresh `Engine::initialize`: `model(id) == nullptr` for every imported model, mesh upload logs "mesh data not loaded" | `AssetDatabase::restoreModelData()` re-parses model files after `loadIndex` |
| B3 | The import never saved the scene | only the asset index was written, the entity graph was not | `importAsset` saves scene + index, and reports a failed save |
| B4 | Nothing framed the import | camera untouched | `importAsset` calls the shared `focusOn()` |
| A1 | Group-node transforms above a mesh were dropped | the "anchor" branch for mesh-less nodes sat after an unconditional `continue` — dead code; grouped 0.01 model imported at unit scale | every glTF node becomes an entity, parents first |
| A2 | Metals had no ambient specular, and diffuse ambient ignored metalness | `pbr.frag` ambient was `hemisphere * albedo * intensity`; `metallic = 1` under the default ambient (0.35) had nothing to reflect | metallic-damped diffuse + Karis analytic split-sum environment BRDF |
| A3 | Normal maps invert on mirrored UV islands (tangent `w` dropped) | source read; not fixable without a vertex-format change | **not fixed**, documented with a device check |

Two hypotheses formed early were wrong and are recorded as such in the report rather than
"fixed": VEC4 `TANGENT` accessors *are* read correctly, and all four material textures *are* bound.

### Verification — local

| Check | Result |
| --- | --- |
| Native suite (host, `-O2 -Wall -Wextra -Wpedantic`) | **102 / 102** (93 preserved + 9 new), no new warnings |
| Native suite under AddressSanitizer + UBSan | clean, 102 / 102, no leaks |
| `python3 scripts/make-synthetic-assets.py --check` | all 7 sample assets match the generator |
| `python3 scripts/verify-skills.py` | 36/36 skills valid |
| Not run locally | `cmake` and `glslangValidator` are absent from this sandbox, so `verify-native.sh` and standalone GLSL validation run in CI only |

New cases: group-node transform, tangent accessor, failed-import rollback, restart restore,
Engine-level restart, editor-session persistence + framing, all-samples import, lighting scene
(directional + 2 point + shadows), PBR shader source guard.

### CI — automated

| Run | Commit | Result |
| --- | --- | --- |
| [46429065291](https://github.com/madarauchihaisop53-beep/Burhan-engine/actions/runs/46429065291) | `11576df` | **success** — native tests, `assembleDebug testDebugUnitTest`, APK verify, release publish, wrapper smoke test all green |

APK `debug-latest` at `11576df`: 13,402,545 bytes · sha256
`50ac59c75271a7e5f5d8589ce85098e677f41608f5ef053b934c65802ab79211`.

The APK grew by ~24 KB over `e08a812` (13,378,726 → 13,402,545); the sample GLBs account for
~19 KB and the rest is the shader and code change. Asset download from the release is blocked in
this environment (`release-assets.githubusercontent.com` is not reachable), so the packaged-file
list comes from the workflow's own verify step, not from an independent unzip here.

### Still open

- The knight file: §6 of the audit lists the six checks only that file can settle.
- Tangent handedness (A3) needs a vertex-format change plus a GPU.
- No device in this environment: every rendering statement above is about code paths and API
  calls, never about pixels.
