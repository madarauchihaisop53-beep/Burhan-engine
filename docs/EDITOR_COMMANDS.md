# Editor command protocol

Every editor action is a JSON object sent to the native engine; every reply is a JSON object
containing `ok: true` with data, or `ok: false` with an `error` string. Requests use `cmd`.

Implemented by `EditorSession::handleCommand` (`app/src/main/cpp/editor_bridge/editor_session.cpp`)
and exercised by `tests/test_editor_session.cpp`; the JNI surface is `nativeCommand`.

## Commands

| `cmd` | Arguments | Reply data |
| --- | --- | --- |
| `status` | — | engine/scene stats: `fps`, `drawCalls`, `triangles`, `culled`, `entities`, `playing`, `undoDepth`, `redoDepth`, `graphicsReady`, `gpu{renderer,vendor,version,maxTextureSize}`, `physics{...}` |
| `hierarchy` | — | `nodes:[{id,name,depth,parent,hasMesh,hasLight,hasScript,hasCamera,hasRigidBody}]`, `selected` |
| `inspector` | `entity` (hex id) | `entity{id,name,enabled,position,rotation,scale,mesh?,rigidBody?,script?,light?}`, `material`, `materialId` |
| `select` | `entity` (hex id or "") | `selected` |
| `console` | `sinceSeq` | `entries:[{seq,time,level,tag,message}]` |
| `clearConsole` | — | — |
| `tools` | — | `tools` (engine catalogue), `openai` (function schemas), `gemini` (function declarations) |
| `tool` | `name`, `arguments` (object), `mode` | `tool`, `data` from the tool |
| `assets` | — | `assets:[{id,name,path,type,size,missing}]`, `count`, `missing` |
| `importAsset` | `path` (project-relative) | `rootAsset`, `meshes`, `materials`, `textures`, `entities`, `warnings` |
| `undo` / `redo` | — | `label` |
| `saveScene` | — | `path` |
| `reloadScene` | — | — |
| `setTransform` | `entity`, optional `position`/`rotation`(degrees)/`scale` arrays | `entity`, `position`, `rotation`, `scale` |
| `setMaterial` | `material`, optional `baseColor`/`metallic`/`roughness`/`emissive` | `material`, `value` |
| `setGizmoMode` | `mode`: `select`/`translate`/`rotate`/`scale` | `mode` |
| `focusSelection` | — | `target` |
| `camera` | — | orbit camera state |
| `play` / `pause` / `stop` | — | `playing` |
| `appLifecycle` | `state`: `foreground` / `background` | `app`, `engine`, `playing`, `paused` |
| `scriptErrors` | — | `errors:[...]` |
| `renderSettings` | — | `settings{shadows,shadowMapSize,drawGrid,drawAxes,frustumCulling}` |

## Viewport events

Sent through `nativeViewportEvent`; `type` selects the handler.

| `type` | Fields | Meaning |
| --- | --- | --- |
| `down` | `x`, `y` (pixels) | Begin a tap/drag; picks a gizmo axis when one is under the pointer |
| `move` | `x`, `y` (+ optional `dx`,`dy`,`pointerCount`) | Drags the gizmo handle, otherwise orbits the camera |
| `up` | `x`, `y` | Ends the gesture; a tap without movement ray-picks and selects geometry |
| `pan` | `dx`, `dy` | Two-finger pan of the orbit camera |
| `zoom` | `amount` | Dolly the orbit camera |

Viewport coordinates are in surface pixels; the engine maps them through the current camera
viewport, so no conversion is needed on the Kotlin side.

## Permission modes

`mode` on the `tool` command is one of `assisted`, `autonomous_project`, `autonomous_scene`,
`autonomous_full`. Capabilities are a mask: project mode grants file/script writes, scene mode
grants scene edits, full grants both. The registry rejects a tool whose capability is missing
with `permission denied: ...`, which the editor shows verbatim.

## Threading contract

`nativeCommand`, `nativeViewportEvent` and `nativeRenderFrame` must be called on the thread that
owns the GL context (the `GLSurfaceView` render thread). `EditorViewModel` guarantees this by
queueing through `EngineSurfaceView`; the AI loop uses `executeBlocking`, which hands work to
that same queue and waits off the main thread.
