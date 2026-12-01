# ADR 0002 — Render hardware interface (RHI) and render graph

- **Status:** **accepted** 2026-12-01 (the owner's P0–P8 execution directive approves P0-b).
  Implemented so far: `rhi/rhi.hpp` resource contract, `rhi/gl_device`, `rhi/null_device` and
  `tests/test_rhi.cpp` (P0.2a). Outstanding: command lists/passes/pipelines (P0.2b), renderer
  migration and the "no `gl::` outside `rhi/gl`" gate (P0.2c), render graph (P1.1).
- **Context:** M3 assessment, findings R1–R3 (see [../M3_ASSESSMENT.md](../M3_ASSESSMENT.md))
- **Supersedes:** the comment in `rendering/gl_api.hpp` claiming a Vulkan backend "can hide behind
  the same Renderer interface" — it cannot today, because `Renderer` speaks GL.

## Problem

Every rendering call site in the engine is GL-shaped: `Renderer::drawOpaquePass` calls
`gl.Enable(gl::kBlend)`, binds textures per material, and relies on default state that Vulkan does
not have. `GlApi` is a *function table*, not an abstraction: it exists so the engine can build and
test without linking `libGLESv3` and so tests can record calls. It gives no portability.

Consequences today:

- Adding Vulkan, Metal or desktop GL means rewriting `renderer.cpp`, `shadow_map.cpp`, `texture.cpp`,
  `mesh.cpp` and every future pass.
- There is no place to put a new pass: pass order is hard-coded in `Renderer::render()`.
- Post-processing has nowhere to live (finding R3: LDR default framebuffer, tone mapping per
  fragment).
- Every draw costs ~30 individual uniform uploads because there are no uniform blocks.

## Decision

1. Introduce `rhi::Device` (explicit, handle-based) as the only graphics API the engine sees.
2. Implement `rhi/gl` first, over the existing `GlApi` table, so the loader and shader path do not
   change and the A17 keeps working throughout.
3. Introduce a render graph whose passes declare the resources they read/write; the graph orders
   passes, pools transient targets, and emits (Vulkan) barriers. The GL backend translates target
   requests into framebuffers internally.
4. Move the current four programs into passes: `shadow.directional`, `opaque`, `sky`, `overlay`, and
   add `post.*` targets.
5. Uniform data moves to blocks (frame / view / material / object) uploaded from a frame arena.
6. Capabilities (`rhi::Capabilities`) — not `#ifdef` — select quality tiers and available features.
7. Keep the mock backend, re-pointed at RHI level, so the existing host tests keep asserting call
   order without a GPU.

Reference sketch and tier table: [../M3_TARGET_ARCHITECTURE.md](../M3_TARGET_ARCHITECTURE.md) §4–§6.

## Consequences

**Good**

- Vulkan/high-end work becomes a backend (~8–12 EW) instead of a rewrite of the renderer.
- New effects (bloom, SSAO, TAA, volumetrics) are passes with declared inputs; debug views come free
  from the graph.
- Uniform blocks cut CPU cost per draw; instancing/batching follows naturally (P2).
- Per-tier quality becomes data (a profile), so the A17 keeps running the same engine.

**Cost / risks**

- Almost every file under `rendering/` is touched during P0. No user-visible behaviour changes, but
  it is the largest internal change in the project so far.
- The contract can be wrong in ways only Vulkan reveals. Mitigation: a throw-away Vulkan triangle
  spike inside P0 validates handles, barriers, descriptors and pipeline state before P6 commits.
- GL state leakage must be eliminated: the GL backend has to set full state per pipeline, or GL and
  Vulkan render differently. Golden images (P1 spike) or device comparisons are the check.

## Alternatives considered

| Alternative | Why rejected |
| --- | --- |
| Keep `GlApi`, add GL ES 3.2 features only | Caps the engine at GL forever; desktop and Vulkan become impossible without the same rewrite later |
| Adopt an existing RHI (BGFX, Diligent, Filament) | BGFX is a rendering abstraction, not an engine RHI, and adds a large shader toolchain; Diligent/Filament are heavy relative to a 12k-line engine; ownership and licence surface grow. Revisit if P6 shows our RHI is not carrying its weight. |
| Write the Vulkan backend first and keep GL as a fallback | Doubles risk on the device we actually test; the A17 is GL ES 3.0 only |
| Add post effects directly to the current renderer | Every effect hand-manages state and framebuffers; the graph must exist first |

## Migration plan (strangler)

1. P0: land `rhi/`, `rhi/gl`, `rhi/null`, and a `Renderer` internals rewrite; public API and tests
   unchanged; visual parity checked on the A17.
2. P1: add the graph and the post chain; delete hand-coded pass ordering.
3. P2: add batching/instancing through RHI buffers.
4. P6: add `rhi/vk`; GL becomes the compatibility backend for older devices.

## Progress (2026-12-01)

Landed in P0.2a — no renderer behaviour changed, nothing claimed that is not built:

| Piece | File | What it does |
| --- | --- | --- |
| formats | `rhi/rhi.cpp` | table of formats with GL mapping and an explicit `available` flag; `Rgba16f` is listed **unavailable** with a reason until the P1 HDR target needs it |
| handles | `rhi/detail/resource_table.hpp` | generation-checked `(generation << 16) \| (index+1)` handles; a destroyed handle can never alias a reused slot |
| device contract | `rhi/rhi.hpp` | capabilities, texture/buffer descriptions, shared validation, statistics, `waitIdle()` |
| GL backend | `rhi/gl_device.{hpp,cpp}` | implements the contract over `GlApi`; verifies every entry point it needs and names the missing one; deletes its resources on shutdown |
| null backend | `rhi/null_device.{hpp,cpp}` | recording backend with the same validation and accounting; the renderer tests will be re-pointed at it in P0.2c |
| tests | `tests/test_rhi.cpp` | 7 cases: format honesty, rejection reasons, handle lifetime, accounting, GL call mapping (mock), incomplete table, shutdown cleanup |

Deliberately not in this slice: command lists, pipeline state, draw calls, mip generation (reported,
not silently skipped), and any `Renderer` change.

## Acceptance

- No `GlApi`/`gl::` references outside `rhi/gl` in engine code (test-enforced).
- Existing native suite green; renderer tests re-pointed at the RHI mock.
- A17 visual parity checklist passed and recorded.
- P0 exit criteria in [../M3_ROADMAP.md](../M3_ROADMAP.md) §4 met.

## Addendum (2026-12-01): what P0.2c needs, derived from the code

Inspected `rendering/texture.cpp`, `rendering/mesh.cpp`, `rendering/shadow_map.cpp`. The three classes
still call `gl.Gen*/Delete*/TexImage2D/BufferData/VertexAttribPointer/BindFramebuffer` themselves, so a
`gl::`-free gate cannot pass until the RHI can express four things it does not express today. This is
the gap list, not a wish list — each item exists because a current call site needs it:

1. **Sampler state in `TextureDesc`** (`GpuTexture::create2D` sets wrap U/V, min/mag filter, mipmaps;
   `ShadowMap` additionally needs compare mode `RefToTexture` + compare func `Lequal`). Without it,
   textures created through the RHI would render differently — a silent behaviour change.
2. **`createFramebuffer(desc)` / `destroyFramebuffer`**, where the desc names a depth `TextureHandle`
   and the implementation performs the completeness check and reports it (`ShadowMap::create`
   currently fails with the status code in the message; the same error text must survive).
3. **`createVertexArray(desc)` / `destroyVertexArray`**: attribute index, component count, offset and
   stride are declared, not issued. GL needs a VAO; the null backend must not.
4. **Draw/state routing in `CmdList`**: `bindFramebuffer`, `bindTexture(unit, handle)`,
   `drawIndexed(vertexArray, indexCount, topology)`. This is what removes `gl.BindVertexArray` /
   `glDrawElements` from `mesh.cpp` and `gl.ActiveTexture`/`BindTexture` from `texture.cpp`.

Deliberately *not* in P0.2c: the shader program and uniform path (`shader.cpp`, `renderer.cpp`). Those
are draw-call submission, they belong with the render graph in P1.1, and moving them now would be the
rewrite the owner prohibited. Consequence: the gate must be scoped to **resource ownership plus the
three migrated classes**, not to every `gl::` token in the tree — with the remaining uses pinned by
count so they can only shrink.

Gate design (`scripts/check-gl-isolation.py`, wired into the sanitizers workflow):
- fail on any ownership call (`Gen*`, `Delete*`, `BufferData`, `TexImage2D`, `FramebufferTexture2D`,
  `VertexAttribPointer`) outside `rhi/`;
- fail on any `gl::`/`GlApi` token in `texture.*`, `mesh.*`, `shadow_map.*`;
- print the pinned inventory of remaining `gl::` uses (expected: `shader.cpp`, `renderer.cpp`,
  `gl_api.cpp`) and fail if the count grows.

Parity guard while migrating: `renderer_gl_call_sequence_is_stable` must keep passing unchanged, which
means `CmdList::bindFramebuffer`/`bindTexture`/`drawIndexed` have to emit exactly the calls that are
made today, in the same order — the same discipline that made P0.2b safe.

### As built (2026-12-01, P0.2c)

Landed as designed, with one measured difference: the four gaps were exactly the four that blocked the
migration (sampler/compare state, framebuffers, vertex arrays, and bind/draw on the command list).
`GpuTexture`, `GpuMesh` and `ShadowMap` now hold RHI handles and a device pointer; `destroy()` takes no
arguments because the handle knows its owner.

The gate is `scripts/check-gl-isolation.py`, run in the sanitizer workflow. It fails on any
`gl.Gen*/Delete*/BufferData/TexImage2D/TexParameteri/FramebufferTexture2D/VertexAttribPointer` outside
`rhi/`, on any `gl::`/`GlApi` in the three migrated systems, and on any *new* file joining the pinned
inventory.

**Stated exception:** shader program objects (`gl.CreateShader`, `gl.CreateProgram` in `shader.cpp`) are
still owned outside the RHI. Moving them needs a pipeline-object API that belongs with the render graph
(P1.1); they are pinned by file and count so the exception cannot grow silently.
