# Agent Skills installed in this repository

Third-party, unmodified **Agent Skills** — the open format defined at
[agentskills.io](https://agentskills.io/specification) (`<skill>/SKILL.md` with YAML
frontmatter plus optional `references/`, `assets/`, `scripts/`).

Nothing here was written or reworded for this project. Every skill is a byte-for-byte copy of a
published upstream skill directory, together with its own `references/`/`assets/`; provenance,
commit and per-skill content hash are in [`skills-lock.json`](skills-lock.json), and the upstream
licences are in [`licenses/`](licenses).

- **Location:** `.agents/skills/` — 36 skills, 972 KB.
- **Verification:** `python3 scripts/verify-skills.py` → *Structure: 36/36 valid, Result: PASS*.
- **Discovery entrypoint:** [`../AGENTS.md`](../AGENTS.md) (see "How an agent finds these").

## How an agent finds these

The Agent Skills specification defines the *format*, not the *search path*: each host product
picks a directory. This repository therefore does three things, in order of reliability:

1. **`AGENTS.md` at the repo root** points at this file and at `.agents/skills/`, so any agent
   that reads repository instructions (Arena Agent Mode, Codex, Claude Code, Cursor, …) is told
   where the skills are without relying on native discovery.
2. **`.claude/skills` → `../.agents/skills`** is a symlink, so harnesses that only scan the
   `.claude/skills/` convention find the same files without a duplicate copy.
3. **`.agents/skills-lock.json`** lists every skill with source, commit and hash, so an agent —
   or a human — can enumerate the set without walking the tree.

Arena's public documentation does not describe native skill discovery, so this repository does
not depend on it; the explicit entrypoint above is what makes the skills usable. What *was*
verified is recorded at the end of this file.

## What is installed

`A–L` refers to the coverage checklist for this project: A engine architecture, B C++ game
development, C 3D graphics, D OpenGL/shaders, E lighting, F physics, G procedural worlds,
H animation, I editor, J Android native, K mobile performance, L AI integration.

### Graphics engineering — `Nebulavenus/forge-gpu` (Zlib)

Written by the author of a C99 + SDL3-GPU graphics course; each skill is a technique brief with
API calls, correct ordering, pitfalls and shader snippets. API is WebGPU-style (`SDL_GPU*`) — the
techniques transfer to GL ES 3.0, the call names do not (see "Adapting to GL ES 3.0").

| Skill | Covers | A–L |
| --- | --- | --- |
| `forge-depth-and-3d` | depth buffer, MVP, back-face culling, resize | C |
| `forge-camera-and-input` | quaternion first-person camera, delta time | I |
| `forge-textures-and-samplers` | textures, sampler state, indexed drawing | C |
| `forge-mipmaps` | mip chain generation, trilinear filtering, LOD bias | C, K |
| `forge-normal-maps` | tangents, tangent-space normal mapping | C, E |
| `forge-basic-lighting` | ambient/diffuse/specular, world-space normals | E |
| `forge-blinn-phong-materials` | per-material parameters and shininess | E |
| `forge-environment-mapping` | reflection/refraction from a cube map | E |
| `forge-hdr-tone-mapping` | HDR targets, colour spaces, tone mapping | E |
| `forge-bloom` | Jimenez dual-filter bloom, 13-tap downsample | E |
| `forge-cascaded-shadow-maps` | cascaded directional shadows, PCF | E |
| `forge-point-light-shadows` | omnidirectional point shadows via cube depth maps | E |
| `forge-ssao` | screen-space ambient occlusion | E |
| `forge-instanced-rendering` | per-instance vertex streams, batching | C, K |
| `forge-skinning-animations` | skeletal skinning, joint palettes | H |
| `forge-transform-animations` | TRS keyframe animation | H |
| `forge-procedural-geometry` | parametric surfaces, icosphere, tube/plane generation | G |
| `forge-procedural-sky` | atmospheric scattering (Rayleigh/Mie/ozone), LUTs | E, G |
| `forge-mesh-loading` | OBJ loading, indexed meshes, fly camera | C |
| `forge-scene-renderer` | scene assembly: shadows + lighting + grid in one loop | A, I |
| `forge-asset-pipeline` | content-hashed, plugin-based asset processing | A, I |
| `forge-import-settings-editor` | per-asset import settings, sidecar files, merge layers | I |
| `forge-3d-picking` | ray/screen-space picking for selection | I |
| `forge-debug-lines` | immediate-mode debug line/grid/axis drawing | I |

### Engine-neutral technique — `gamedev-skills/awesome-gamedev-agent-skills` (Apache-2.0)

| Skill | Covers | A–L |
| --- | --- | --- |
| `shader-programming` | GLSL pipeline, coordinate spaces, UV work, dissolve/outline/fresnel/vignette | D |
| `performance-optimization` | CPU vs GPU frame-time measurement, draw-call and overdraw budgets | K |
| `physics-tuning` | fixed timestep + interpolation, CCD, tunnelling | F |
| `procedural-gen` | seeded RNG, dungeons, terrain, Poisson placement | G |
| `camera-systems` | follow/orbit/screen-shake camera rigs and damping | I |
| `save-systems` | what to serialise, slots, atomic writes, schema migration | A |
| `collision-layers` *(jammyfu/open-game-skills, MIT)* | stable collision/query categories and an interaction matrix | F |

### Android platform — `android/skills` (Apache-2.0, Google)

| Skill | Covers | A–L |
| --- | --- | --- |
| `android-jni-security` | JNI boundary audits: buffer sizes, pinned arrays, TOCTOU paths, JNI ref lifecycles, pending exceptions | J |
| `android-profiler` | Perfetto tracing, CPU/GPU/memory profiling, jank, ANR triage | J, K |
| `jetpack-compose-performance` | recomposition avoidance for the editor UI | I, K |
| `appfunctions` | exposing app functions to AI agents via `androidx.appfunctions` | L |
| `litert-runtime` | on-device LiteRT/`.tflite` inference, CPU/GPU delegates | L |

## Adapting to GL ES 3.0 (read before applying a `forge-*` skill)

The `forge-*` skills target SDL3's GPU API. BURHAN targets **OpenGL ES 3.0** through its own
`GlApi` function table. Techniques carry over; these specifics do not:

| forge-gpu / WebGPU | BURHAN / GL ES 3.0 |
| --- | --- |
| `SDL_CreateGPUTexture`, `SDL_CreateGPUGraphicsPipeline` | `glGenTextures`, program + FBO state (`rendering/`) |
| Storage textures, `SDL_DispatchGPUCompute` | **not in ES 3.0** — do LUT/noise work on the CPU or as full-screen fragment passes |
| `SDL_DrawGPUIndexedPrimitives` with indirect buffers | `glDrawElements`; indirect drawing needs ES 3.1 |
| Point-light shadow cube map in one pass | one pass per cube face (no layered rendering in ES 3.0) |
| Push uniforms | `glUniform*` / UBOs (`glUniformBlockBinding`) |
| HLSL snippets in the skills | translate to GLSL ES 3.00 (`#version 300 es`) |

Two skills go beyond ES 3.0 by design: `forge-ssao` (needs depth texture sampling — available in
ES 3.0 — but the skill's compute-based blur needs a fragment pass) and `forge-procedural-sky`
(compute-shader LUT generation). Use them as design references, not as literal ports.

## Known gaps in the public skill ecosystem

- No high-quality **C++ engine-architecture** skill was found: the closest are `forge-scene-renderer`,
  `forge-asset-pipeline` and `save-systems`. Nothing on ECS design for C++ beyond engine-specific
  (Unity/Bevy) material, which was excluded as not portable.
- No **OpenGL ES 3.0-specific** skill exists that passed quality review (the two candidates found
  had no licence or no substantive content).
- Physics coverage is tuning-level (`physics-tuning`); no public skill teaches writing a
  rigid-body solver.

## Out-of-tree links

53 links inside `forge-*` skills point at tutorial source in the upstream repository
(`../../../lessons/…`), which is 265 MB and was not vendored. They resolve against the pinned
commit:

`https://github.com/Nebulavenus/forge-gpu/tree/31f44fce9b69cb124b38c1bc90177ef17f1342c8/lessons/gpu/<lesson>/`

All in-skill references (`references/*.md`, `assets/*`) resolve locally; `scripts/verify-skills.py`
reports the distinction explicitly.

## Inspected but not installed

| Source | Why not |
| --- | --- |
| `Skyrant/gamedev-agent-skills` | a 74-skill subset/mirror of `gamedev-skills/awesome-gamedev-agent-skills` (80 skills, Apache-2.0); installed from the canonical, larger repository instead |
| `jammyfu/open-game-skills` (195 skills) | gameplay/feel oriented rather than engine engineering, and skills cross-reference siblings by relative path (`../../assets/model-pipeline/SKILL.md`, `../performance-budget/SKILL.md`), so installing them a la carte breaks those references. Only the self-contained `collision-layers` was installed |
| `a5c-ai/babysitter` game-development set | the 150 skills are capability stubs ("– G-buffer design – Light volumes"); no instruction content to preserve |
| `LuisAlejandro544/Dibujo-` `opengl-es` | no licence file |
| `Top3d-ai/world-builder` `procedural-terrain` | no licence file; Blender-centric |
| `KaijuEngine/kaiju` skills | 2 skills, both engine-internal Go/Vulkan specifics |

## Licences

| Source | Licence | File |
| --- | --- | --- |
| `Nebulavenus/forge-gpu` | Zlib | [`licenses/forge-gpu-LICENSE.txt`](licenses/forge-gpu-LICENSE.txt) |
| `gamedev-skills/awesome-gamedev-agent-skills` | Apache-2.0 | [`licenses/awesome-gamedev-agent-skills-LICENSE.txt`](licenses/awesome-gamedev-agent-skills-LICENSE.txt) |
| `android/skills` | Apache-2.0 | [`licenses/android-skills-LICENSE.txt`](licenses/android-skills-LICENSE.txt) |
| `jammyfu/open-game-skills` | MIT | [`licenses/open-game-skills-LICENSE.txt`](licenses/open-game-skills-LICENSE.txt) |

Per-skill licence overrides declared by upstream (for example
`jetpack-compose-performance` → "Complete terms in LICENSE.txt") are preserved inside the skill
directory as copied.

## What was verified — and what was not

Verified here:

- 36/36 skill directories satisfy the specification's structural contract (`SKILL.md` present,
  `name` matches the directory and the character rules, `description` present and ≤ 1024
  characters, non-empty body).
- Every in-skill reference resolves on disk; the 53 upstream-only links are reported separately.
- The set contains no duplicate skill names, so the flat `.agents/skills/` namespace is unambiguous.
- The files are unmodified copies: `scripts/verify-skills.py` and `skills-lock.json` hash them.

Not verified: whether a given Arena build auto-discovers `.agents/skills/` at runtime. Arena's
documentation does not describe a skill search path, and this repository cannot observe the
host's loading behaviour from inside a session. The explicit `AGENTS.md` entrypoint exists for
that reason — an agent that reads it will load the right `SKILL.md` regardless.
