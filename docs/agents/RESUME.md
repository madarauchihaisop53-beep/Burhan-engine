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

## Current phase: P0, one task at a time

Reconciled 2026-12-01 (see `docs/M3_MASTER_CHECKLIST.md` §17): live docs now say 123 cases. Two
`AGENTS.md` policy lines still contradict approved direction and are **waiting on the owner** — a
count fix was applied, a constraint rewrite was not.

P0 remaining, in order, each one finished and verified before the next starts:

| # | Task | Ledger id | State |
| --- | --- | --- | --- |
| 1 | Command list, pipeline state, draw calls; shadow pass moved onto it with its GL sequence asserted | `p0b-rhi-commands` | **approved, next** |
| 2 | Resource creation behind the RHI + the `gl::`-free gate test | `p0b-rhi-migration` | approved, blocked by #1 |
| 3 | Reflection registry | `p0-reflection` | proposed (needs owner: owns `core/*.hpp`) |
| 4 | Binary scene format v2 | `p0-binary-serialization` | proposed (needs owner: saved format) |
| 5 | Allocation counters / zero-alloc render path | `p0-alloc-counters` | proposed (needs owner: owns `core/*.hpp`) |
| 6 | Capability tiers | `p0-capability-tiers` | proposed |
| 7 | Renderer tests on the null backend | `p0-headless-renderer-tests` | proposed |

`python3 scripts/agent-task.py plan` prints this from the ledger; the table is a snapshot.

## Next action, exactly

P0.2c is done. The next packet (`p0-reflection`) is **proposed and needs owner approval**; do not
start it unprompted.

```
python3 scripts/agent-task.py plan
```

P0.2c: move `GpuTexture` / `ShadowMap` / `GpuMesh` creation onto `rhi::Device`, then add the test that
fails if `gl::` appears outside `rhi/gl*` — the gate is the deliverable, the migration is what makes it
pass. Resource handles must be freed through the device (no raw `glDelete*` left in `rendering/`).

Then, in this order: write `rhi/cmd_list.hpp` + `rhi/gl_cmd_list.*` + `rhi/null_cmd_list.*`, move
`drawShadowPass` onto the command list **without changing its GL call sequence**, and add a test that
asserts the recorded sequence matches the pre-change one (capture it first from the recording mock).
Finish with: clean rebuild, full suite, TSan, ASan, ledger `check`/`done`, checklist row, log entry.

## Traps that cost time

- **A struct change in a public header requires a full rebuild.** Adding a field to `RenderStats` and
  relinking stale objects produced a segfault that looked like a logic bug. `build_all.sh` starts with
  `rm -rf`; never link incrementally across a header change.
- **`/tmp` does not survive between sessions.** Build/bench/sanitizer scripts are throwaway.
- **`git` drifts** in this sandbox (HEAD was back at `fb1f0df` a third time on 2026-12-01). Always
  `git fetch origin && git reset --hard origin/arena/79a9944e-burhan-engine` **before working**, not
  before committing. A commit made after drift has `fb1f0df` as parent and contains the whole tree;
  rebasing it conflicts. Recovery that works: `git rebase --abort`, then
  `git reset --soft origin/arena/79a9944e-burhan-engine` and commit — the working tree is still the
  real current state, so the resulting diff is exactly the work done since the last push.
- **Fitting beats culling.** Caster culling only became effective once the light box followed the
  visible set; if cascades (P1.4) land, revisit both together.
- Mock GL counts texture/buffer/draw calls (`tests/mock_gl.hpp`) — assert on counters, not on hope.

## Open decisions for the owner (do not act unilaterally)

- Two `AGENTS.md` policy lines ("no Vulkan requirement", "reference device A17").
- `qa-ci-sanitizer-job` touches `.github/workflows`.
- The two pending P0 packets that own protected paths: reflection and binary format.
- Merging PR #2 or publishing a release — explicitly reserved.
