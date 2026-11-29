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
  play-mode snapshot (Stage 2).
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
