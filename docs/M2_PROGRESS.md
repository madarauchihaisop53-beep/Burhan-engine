# Milestone 2 — stage log

One entry per stage. Each entry records what changed, what was tested, what CI reported, and
what is honestly still missing. Device results are only ever listed when a physical run happened.

---

## Stage 1 — Adaptive editor shell

**Commit:** `m2/stage-1` (see `git log`)
**Status:** implemented, awaiting CI + review. Stage 2 not started.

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

`app/src/test/java/com/burhan/engine/editor/shell/` — 30 JVM cases, no Android framework:

* `LayoutBreakpointTest` (10) — thresholds, per-breakpoint panel modes, dock widths, the 851 dp
  landscape case, and that `forWidth` agrees with `forBreakpoint`.
* `ShellPanelsTest` (12) — defaults per width class, open/close/switch, exclusive drawers, console
  toggle, `closeAll`, and re-adaptation when the width class changes.
* `MessageLedgerTest` (7) — first message, suppression inside the window, re-emission after it,
  distinct messages, blank input, bounded tracking, `clear()`.

Baseline preserved: 74 native tests and 8 shader checks are untouched by this stage.

### Build and CI — automated

| Item | Result |
| --- | --- |
| CI run for `66995d8` (stage 1) | **success** — native host tests, `testDebugUnitTest`, APK build, packaging checks |
| CI run for `3928961` (CI-only follow-up) | **success** — same source tree, workflow file only |
| Native suite | 74 / 74 (baseline, unchanged) |
| Shader checks | 8 / 8 (baseline, unchanged) |
| Kotlin suite | 30 new cases compiled and executed by `testDebugUnitTest`; the job is green, so they passed |
| Debug APK (`debug-latest`) | 13,345,958 bytes · sha256 `088074a602e70e916dd9eb05fba8d1fc945edc933613fcd77c4cadcec512f2af` |

The APK was built from this stage's source tree (`66995d8`); the checksum above was published by
the build at `3928961`, which differs only in the workflow file, so the packaged application is
the same.

**Device: not run.** Nothing here was installed on a phone, so touch feel, drawer ergonomics and
the portrait layout remain unverified on hardware. The sandbox cannot download the APK or the
test XML (artifact hosts are blocked), so per-case results are not reproduced here; the job-level
result is the evidence.

### Known limitations after this stage

* **Resume is not implemented.** While paused the toolbar shows a non-interactive `Paused` chip
  instead of a Resume button that would silently restart physics. Resume arrives with the
  play-mode snapshot (Stage 2).
* **Console is still a plain list** — no filters, search, clear or timestamps until Stage 13.
  Errors do appear in it now, which they did not before.
* **Drawers do not animate.** They open and close instantly; motion polish is deferred so the
  behaviour is testable first.
* **Settings opens the AI provider dialog.** A general settings surface (sensitivity, snapping,
  theme, autosave) lands with the stages that introduce those settings.
* **Landscape is no longer forced.** If the user's device is locked to portrait, the editor is
  now portrait — the layout handles it, but the ergonomics of a portrait 3D viewport have not
  been validated on hardware.
* **No device verification.** Not installed on a phone; touch feel, drawer ergonomics and the
  portrait layout are unverified on hardware.
