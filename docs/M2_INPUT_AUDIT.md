# Intermittent UI button input — root-cause investigation

Report on the "buttons sometimes do nothing" defect on a Samsung Galaxy A17 5G (Android 17).
Written **before** any code change; every claim cites the file it comes from. What could not be
proven statically is listed as such and has a device check attached.

## Symptom

Taps on editor chrome are unreliable: sometimes they work, sometimes nothing happens. Tapping
Play can leave the editor in `Edit` with no state change, no snackbar and no console line.

## Audit

### 1. Compose click handlers and callback lifecycles

`PanelChip` (`panels/InspectorPanel.kt`) is the only clickable primitive in the editor chrome.
Every toolbar chip, drawer tab, dock tab and panel chip is this one composable, using
`Modifier.clickable { onClick() }` with a default indication. Callbacks are `viewModel::play`
etc. — method references to a `ViewModel` that outlives the composition, so there is no
stale-lambda path: a stale reference would still call the same object.

`clickable` is re-applied on recomposition, and the toolbar recomposes about 4×/second from
frame statistics. That churn is real but harmless for correctness.

**Verdict: no defect found in the handler layer.** It explains *silence after* a tap, not a tap
that never arrives.

### 2. Pointer-input and gesture propagation

The chrome has no `pointerInput`, no `detectTapGestures`, no drag handlers. The only gesture
consumer is the toolbar's `Row(Modifier.horizontalScroll(rememberScrollState()))`
(`shell/EditorToolbar.kt`), which for a `clickable` child means: movement beyond touch slop
becomes a scroll and cancels the click. That is a real, but secondary, source of lost taps — and
it cannot be avoided by button size without removing scrolling.

Chips are ~26 dp tall (`ShellDimens.TOOLBAR_ROW_DP = 38` minus padding), in a row with 6 dp gaps.
A thumb that lands in a gap, or drifts >8 dp, produces exactly "nothing happened, no message".
This is a contributing factor, **not** the root cause: it cannot explain dead taps in the middle
of a chip's own surface.

### 3. GLSurfaceView / AndroidView interception

`EngineSurfaceView` (`EngineSurfaceView.kt`) is a `GLSurfaceView` inside `AndroidView` in
`ViewportSurface`. Its `onTouchEvent` consumes only events inside its own bounds; it is the
viewport's child, not an ancestor of the toolbar. It does not call `setZOrderOnTop` or
`setZOrderMediaOverlay`, so the surface is composited below the window and cannot sit over
Compose chrome.

**Verdict: not the cause.**

### 4. Overlays, drawers, scrims, console sheet, z-order

`EditorShell` (`shell/EditorShell.kt`) puts the toolbar in a `Column` **above** the viewport
`Box`. The scrim, both drawers and the console sheet are children of that viewport `Box`, so
their top edge is the viewport's top edge, not the window's — they cannot cover the toolbar.
The console sheet hugs the bottom of the viewport area. `SnackbarHost` (`EditorActivity.kt`,
`EditorScreen`) is aligned bottom-centre and wraps its content; a snackbar is not clickable and
does not consume pointer input. `AiSettingsDialog` is a separate dialog window and is modal by
design.

**Verdict: nothing inside the app covers the toolbar.**

### 5. Overlapping clickables and hitboxes

No chip overlaps another: the row uses `Arrangement.spacedBy(6.dp)`, docks use `weight`/fixed
widths, and the drawer scrim is behind the drawer content. The only dead area inside a control's
visual row is the 6 dp gap between chips, which is not part of any chip.

**Verdict: no overlap bug.**

### 6. Recomposition and stale state

`panels` is `rememberSaveable`; `state` is collected with `collectAsStateWithLifecycle`. The
transport reads `state.playing/paused` through `playbackUi()` (Stage 2), which is a pure
function, so the chips cannot disagree with the state that produced them. Nothing keeps a
`mutableStateOf` copy of engine state that could go stale.

**Verdict: no stale-state defect.**

### 7. Trace: tap → Compose → ViewModel → JNI → native

| Boundary | Code | Behaviour when it fails |
| --- | --- | --- |
| Finger → Compose | — | **no callback, no log** |
| Chip press | `PanelChip` → `onClick` | no log at all |
| ViewModel | `EditorViewModel.send()` | **returns silently** when `surface == null` or `handle == 0` |
| ViewModel → surface | `EngineSurfaceView.command()` | replies `"engine not ready"` if handle is 0 |
| GL thread → native | `queueEvent { nativeCommand(...) }` | executed when the GL thread runs the queue |
| Native → UI | `onCommandResult` → `reportError` | error shows **only if it was not shown in the last 1.5 s** (`MessageLedger`) |

Three separate places can swallow a tap without a trace: the system (before Compose), `send()`
(silent early return), and `MessageLedger` (dedupe window). A successful command prints nothing
either — only failures and a few explicit `notify()` calls speak. **So a lost tap is
indistinguishable from a successful one by the user.**

### 8. Diagnostics

None existed. There was no way, on the device, to tell "the touch never arrived" from "the touch
arrived and the command was dropped".

## Root cause

**The editor draws its chrome into the areas owned by the system bars, and the system consumes
those touches before Compose ever sees them.**

Evidence:

1. `app/build.gradle.kts:25` — `targetSdk = 35`. On Android 15+ (the device runs Android 17),
   edge-to-edge is **enforced** for target 35: the app window extends behind the status and
   navigation bars whether or not the app asks for it.
2. `app/src/main/res/values/themes.xml` — no `windowOptOutEdgeToEdgeEnforcement`; the editor theme
   additionally sets `windowLayoutInDisplayCutoutMode=shortEdges`, so the window reaches into the
   punch-hole cutout as well.
3. Neither `enableEdgeToEdge()` nor any `WindowInsets` / `fitsSystemWindows` / `windowInsetsPadding`
   appears anywhere in `app/src/main` (grep: zero hits). The Compose tree assumes it starts below
   the bars.
4. `EditorShell` → `Column` starts at `y = 0` of the window, so toolbar row 1 occupies
   `y ∈ [0, 38) dp`. A typical status bar is 24–32 dp tall (more with a cutout). **Roughly the top
   70 % of the first toolbar row lies inside the status-bar window**, which receives the touch.
5. Row 1 is exactly where Play/Pause/Stop, Save, Undo, Redo, Settings and Close live
   (`EditorToolbar`). Row 2 (gizmos, panel toggles) starts at 38 dp and is mostly below the bar —
   which is why some controls feel reliable and others do not.
6. The console sheet hugs the bottom of the window and its 32 dp handle overlaps the navigation
   bar strip in the same way.

That is the intermittency: a tap's **outcome depends on which part of the same button the finger
touches**, and the difference is invisible because the editor is dark and the system bar is
translucent. Nothing in the app reports the loss, because the touch never reaches the app.

Root cause, one sentence: *edge-to-edge enforcement puts the toolbar and console inside the
system-bar strips, and the app applies no insets, so the system swallows part of every button's
area.*

### Falsifiable predictions (to confirm on the device)

| # | Prediction | Check |
| --- | --- | --- |
| P1 | Portrait is much worse than landscape (no status bar strip in landscape) | try the same button in both |
| P2 | The **lower** part of a chip works, the **upper** part does not | tap top vs bottom edge deliberately |
| P3 | The project/scene name and the clock overlap visually | look at the top-left corner |
| P4 | Panel toggles / gizmo chips (row 2, compact widths) are reliable | compare with Play |
| P5 | With the diagnostic build, a failing tap produces **no `tap …` line** at all | logcat, below |

If P5 fails (a `tap …` line *does* appear and then nothing follows), the remaining cause is
inside the command path and the trace will say where.

## Secondary defects found (same symptom, independent of the bars)

| # | Defect | Code | Effect |
| --- | --- | --- | --- |
| I1 | `send()` discards commands with no surface or no engine handle, silently | `EditorViewModel.send()` | tap has no effect and no message at any boundary |
| I2 | `MessageLedger` suppresses an identical message for 1.5 s | `shell/MessageLedger.kt` | a repeated failing tap produces no new feedback |
| I3 | The toolbar is always a horizontal scroller; chips are ~26 dp with 6 dp gaps | `EditorToolbar`, `PanelChip` | slight drag cancels a click; gap taps hit nothing |
| I4 | No input diagnostics anywhere | — | the failure cannot be located on a device |

## Fix plan (smallest reliable change)

1. **Own the window area.** `enableEdgeToEdge(SystemBarStyle.dark(TRANSPARENT))` in both
   activities, and apply `Modifier.windowInsetsPadding(WindowInsets.safeDrawing)` to each screen
   root (editor and project manager). The chrome then starts below the status bar and ends above
   the navigation bar on every API level, with the same dark background behind the bars.
2. **Never fail silently.** Route every command through a pure readiness gate
   (`commandReadiness`); a user-initiated command that cannot be sent reports an error
   immediately, and a failed command always reports, bypassing the dedupe window. Refresh-loop
   commands stay quiet so startup does not spam.
3. **Make the boundary traceable.** `InputTrace` (tag `BurhanInput`, enabled with
   `adb shell setprop log.tag.BurhanInput DEBUG`) logs: chip press with its window coordinates,
   the insets and toolbar position at layout time, every command queued, every command dropped
   with a reason, and every native reply.
4. **Do not touch button sizes or the layout model.** Chip geometry stays as Stage 1 defined it;
   the metric tests stay untouched.

I3 (touch-target size, scroll arbitration) is reported but not changed here: it needs the Stage 4
viewport-input work and its own measurements, and fixing it by enlarging chips would mask the
question rather than answer it.

## Test plan

* **Automated (JVM):** `CommandGateTest` — readiness truth table, the user-initiated command set,
  and that a drop always carries a reason. Existing 63 cases stay untouched.
* **Automated (native):** unchanged suite must stay green (no native code is touched).
* **Device checklist:** the five predictions above, then the full matrix — Play, Pause, Resume,
  Stop, Save, Undo, Redo, Settings, panel controls, drawers, console expanded/collapsed, rapid
  repeated taps, portrait and landscape — with the trace enabled and its lines recorded.

## What this report cannot claim

No device was available in this environment: the fix is verified by build, tests and static
reasoning only. Whether the bars were the only cause is answered by P5 on the device, which is
why the trace ships with the fix instead of a silent patch.
