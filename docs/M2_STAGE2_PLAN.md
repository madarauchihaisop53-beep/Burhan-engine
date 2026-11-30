# Stage 2 — play mode, pause/resume, scene restoration · implementation plan

Written after a read-only inspection of `8ab7af2` (Stage 1 accepted). No source file had been
modified when this was written.

## Phase 0 findings

| Area | Current state | Consequence |
| --- | --- | --- |
| `Engine::play()` | Sets `playing_`, clears script errors, resets script instances, `physics_.syncFromScene`, applies the scene camera pose | No guard for already-playing; no snapshot |
| `Engine::pause(bool)` | Assigns `paused_` unconditionally | Valid from any state |
| `Engine::stop()` | Early-returns when not playing; resets scripts, clears physics, drops the pose override | **Scene is never restored — every runtime mutation persists** (defect D4) |
| Session commands | `play` → `engine_.play()`; `pause` takes `paused` from the payload; `stop` ignores the result; no `resume` | Invalid transitions are silently "ok" |
| Mutation guard | None. All editor and AI commands execute while `playing_` | Undo during play edits a simulated scene; `saveScene` would persist runtime state |
| Undo stack | Untouched by play/stop | History survives, but is also unprotected during play |
| Serializer | `toJson`/`fromJson` round-trip entity ids, materials, hierarchy, `selected`, environment and every component; `fromJson` clears then rebuilds | Exactly the snapshot primitive needed — no second scene system |
| `Engine::loadScene()` | Parses into a temporary `Scene`, then move-assigns, then clears undo | The atomic-restore pattern to mirror (without clearing undo) |
| Delta time | Kotlin clamps to 0.1 s; `PhysicsWorld::step` clamps to 0.05 s; `FrameTimer` clamps raw to 0.5 s | A resume frame still steps up to 50 ms in one go |
| `ScriptSystem::resetInstances` | Unrefs instances, resets `started`, clears input/time | `on_destroy` is never called; no memory leak, but no teardown hook |
| Camera | `camera_` (editor orbit) is not touched during play; only `renderCamera_` gets a pose override | Editor camera survives by construction; keep it that way |
| Selection | Serialized as `selected` and restored when the entity exists | Restoring the snapshot restores selection for free |

## Design

**One scene, one snapshot.** No parallel runtime scene. When Play is pressed the editor scene is
serialised with the existing `SceneSerializer::toJson` into an in-memory `Json`; gameplay
continues to mutate the live scene (physics and Lua already own it); Stop deserialises the
snapshot into a temporary `Scene` and move-assigns it, so a failed restore cannot leave a
half-written scene.

**Validated at capture.** Play parses the snapshot back into a probe `Scene` before committing to
play mode. If that ever fails, Play is refused — the user never enters a mode that cannot be
exited cleanly.

**Preserved across the session:** undo/redo stack (never touched), editor camera (never touched),
selection (inside the snapshot), scene name, materials, environment, component values.

**Runtime isolation is enforced, not implied.** While `playing_`, the editor bridge rejects every
scene-mutating command (transform, material, undo/redo, save, reload, import, all 17 tool-mapped
commands and the raw `tool` command) with an explicit error. The viewport also refuses gizmo drags.

**Timing.** `Engine::update` clamps the incoming delta to `[0, 0.1]`, and the first frame after
Play or Resume steps with `dt = 0`, so resuming never teleports a body or double-starts a script.

**State machine.**

```
Edit --play--> Playing --pause--> Paused --resume--> Playing
                 |                   |
                 +------stop---------+------> Edit (scene restored)
```

Invalid transitions (play twice, resume when not paused, stop when not playing, pause when not
playing) return errors. `pause(true)`/`pause(false)` stay idempotent so a double tap cannot wedge
the mode.

**Backgrounding.** The activity auto-pauses on `onStop` when playing (pure predicate, JVM-tested),
so a backgrounded game neither keeps simulating nor accumulates a delta to spend on return.

## Deliverables by commit

1. **`m2/stage-2a` — engine lifecycle.** `play/pause/resume/stop` with snapshot, validated
   capture, atomic restore, delta guard, `runtimeSnapshotBytes` / `playTime` / `playStartCostMs`
   in status; new native suite `tests/test_play_mode.cpp` (~16 cases).
2. **`m2/stage-2b` — bridge.** `resume` command, explicit state validation, mutation guard for
   editor and AI paths, viewport gizmo guard; ~5 session tests.
3. **`m2/stage-2c` — editor UI.** Pure `PlaybackState` mapping (mode badge, which button is shown,
   what editing is allowed), toolbar Resume + disabled edit controls, `EditorViewModel.resume()`,
   auto-pause on background; JVM tests.
4. **`m2/stage-2d` — report.** Gate report, CI numbers, APK hash, limitations.

## Performance (Galaxy A17 5G reference)

* No per-frame copies: the snapshot exists only between Play and Stop.
* One serialise + one probe parse per Play, measured as `playStartCostMs` and reported.
* Stop releases the snapshot before returning (`runtimeSnapshotBytes` returns to 0).
* Assets are untouched: no re-decode, no GPU resource churn; only transforms and scene
  membership change during play.
* No UI-thread blocking: all of this runs on the GL thread inside a command, as today.

Measured numbers will be reported as measured; anything not run on a device stays "not measured".

## Out of scope for this stage

`on_destroy` invocation on Stop (documented limitation), pause-time rendering of the *paused*
frame beyond what the existing loop does, snapshot compression, and multi-scene sessions.
