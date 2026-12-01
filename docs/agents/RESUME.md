# Resume here — state at the end of the 2026-12-01 session

Read this first, then `docs/agents/COORDINATOR.md`, then `docs/M3_MASTER_CHECKLIST.md`.
The ledger (`backlog.json`) is the queue; this page is the shortest path back into the work.

## Where things stand

- Branch `arena/79a9944e-burhan-engine`, PR #2 open. HEAD `dc517fb`.
- **123/123 host cases**, `-Wall -Wextra -Wpedantic`, clean rebuild. TSan and ASan/UBSan were clean
  at 121/121 (P0.2a); the last two renderer cases have not been through a sanitizer run yet.
- Landed this session: **P0.2a** (`rhi/` resource layer + GL and null backends, 7 tests),
  **P1.5** (shadow caster culling + visible-set light fit, 2 tests, measured 12%/23% casters skipped).
- Everything under `docs/M3_MASTER_CHECKLIST.md` still marked ✲/◐ is genuinely not done.

## First task next session (in order, no approval needed)

1. **Finish the sanitizer gate for the new tests**: rebuild with
   `JOBS=3 /tmp/build_all.sh /tmp/bo/san_tsan thread` (script is *not* in the repo — it is a
   throwaway; recreate it from `docs/agents/COORDINATOR.md` §2 or rewrite the g++ command from
   `git log -1 --stat` of the P0-a commit). Record the result in §16 of the checklist.
2. **P0.2b — RHI command list**: `rhi/cmd_list` (viewport, clear, pipeline state: depth/blend/cull,
   bind texture, bind mesh buffers, draw), GL implementation over `GlApi`, null implementation that
   records, and a test that the shadow pass emits the same call sequence through the RHI as it does
   today. Owned paths: `rhi/**`, `tests/test_rhi.cpp`, `rendering/renderer.cpp`.
3. **P0.2c — move resource creation behind the RHI**: `rendering/texture.cpp`, `shadow_map.cpp`,
   `mesh.cpp` create through `rhi::Device`; then add the test that greps engine sources for `gl::`
   outside `rhi/gl*` and fails. That test is the acceptance criterion in ADR 0002.
4. **P1.6 — real spot lights** (packet `graphics-spot-lights`): cone + attenuation in `pbr.frag`,
   parameters through `Renderer`, test that a spot differs from a point. Blocked-by nothing now;
   it was serialised behind P1.5 only because both touch `renderer.cpp`.

## Traps that cost time this session

- **Changing a struct in a public header requires a full rebuild.** Adding `shadowCulled` to
  `RenderStats` and relinking stale objects produced a segfault that looked like a logic bug.
  `build_all.sh` does `rm -rf` first; use it, never the incremental linker.
- **`/tmp` does not survive between sessions.** The build/bench scripts, the ASan trees and the
  bench binaries are all gone. Only the repository persists.
- **`git` state drifts** between turns in this sandbox: `HEAD` was at `fb1f0df Initial commit` while
  the tree held newer code. `git fetch origin && git reset --hard origin/arena/79a9944e-burhan-engine`
  before committing — after backing up uncommitted files, which are not in the reset.
- **Light-box fitting is the real lever for shadow cost**, not the cull loop: while the fit covered
  every caster, the cull could never fire. If cascades (P1.4) land, revisit both together.
- Mock GL counts texture/buffer/draw calls now (`tests/mock_gl.hpp`); use those counters rather than
  asserting on behaviour you cannot see.

## Open decisions for the owner (do not act unilaterally)

- `qa-ci-sanitizer-job` touches `.github/workflows` — protected, needs a yes.
- P1.2 (HDR/RGBA16F) adds a GL constant and a new target format; it is the first real visual change
  and cannot be verified here. Plan for a device checklist before merging it.
- P2.1 world storage (flecs vs in-house) is still the owner's call, deferred to P2 by the roadmap.
