# Working protocol — one coordinator, no sub-agents

This repo is developed by **one agent (a coordinator) working one task at a time**. There is no
sub-agent runtime here: no parallel contexts, no independent specialists, no agent-to-agent messages.
This document describes what replaces that, and it is deliberately written so that every claim in it
can be checked from the repository.

Read this before planning work. The ledger in [`backlog.json`](backlog.json) is the memory that
survives between turns; the coordinator's context does not.

## 1. What is actually real

| Thing | Real | Notes |
| --- | --- | --- |
| Independent agents with their own context | **No** | Not available in this environment. Never plan around it. |
| Parallel compute (builds, tests, sanitizers, benchmarks) | **Yes** | Background processes; genuinely concurrent. |
| Isolated trees (`git worktree`, detached) | **Yes** | Used to stage work without disturbing the branch; patches are applied back serially. |
| Independent review compute (GitHub Actions) | **Yes** | CI builds, runs the suite and builds the APK on another machine. It reviews; it does not author. |
| Parallel authorship | **No** | One context writes one file at a time. Speed comes from not serialising *verification*. |

## 2. The loop (every turn that changes code)

1. **Intake** — is the work in the ledger? If not, add a packet (proposed). Nothing starts as prose.
2. **Plan** — `python3 scripts/agent-task.py plan`. It refuses on path collisions and unmet
   dependencies; it prints what is ready.
3. **Start** — `… start <id>` takes the ownership lease (only one packet in progress at a time).
4. **Execute** — smallest change that satisfies the objective; tests and docs in the same packet.
5. **Verify** — `… check <id> --run` runs the packet's acceptance commands *and* proves the diff only
   touched owned paths. A failure means in_progress, never done.
6. **Review** — the checklist in §5. Recorded, not implied.
7. **Integrate** — applied to this branch; the full suite runs again after the merge, not only before.
8. **Record** — `… done <id> --verified "what was run and what it showed"` appends to
   [`INTEGRATION_LOG.md`](INTEGRATION_LOG.md).

## 3. Disciplines are labels on work, not people

`area` is a routing field. It says which architecture documents and `.agents/skills` entries the
packet must be read against, and what "done" means for that kind of change. It never means a separate
agent, and two packets in the same area are not "one team" — they are two rows in one ledger.

| `area` | Read first | Done means |
| --- | --- | --- |
| `graphics` | `docs/M3_TARGET_ARCHITECTURE.md` §rendering, `docs/M3_ROADMAP.md` P1/P8; skills `forge-*` (tone mapping, shadows, SSAO, volumetrics) | a visual feature with a tier toggle, a measured budget and a test/golden reference |
| `rendering` | `docs/adr/0002-render-hardware-interface.md`, assessment R1–R11 | no new direct `GlApi` call outside an approved abstraction; pass structure documented |
| `engine` | `docs/ARCHITECTURE.md` core runtime, `docs/adr/0005` | deterministic behaviour, sanitizer-clean, no per-frame allocation added |
| `editor` | `docs/adr/0004`, `docs/ARCHITECTURE.md` command bridge | every edit is an undoable engine command; zero duplicated engine logic in Kotlin |
| `assets` | `docs/M2_ASSET_AUDIT.md`, `forge-asset-pipeline` | import is reproducible, budgets measured, failures reported honestly |
| `qa` | `docs/CI.md`, `scripts/verify-*.sh` | a gate that fails when the thing it protects breaks |

## 4. Hard rules

- **One packet in progress.** Ownership is a lease over `owned_paths`; `start`, `plan` and `check`
  all enforce it. Two packets may only overlap if one of them is not in progress.
- **Protected paths need the owner, not the coordinator.** See
  [`protected-paths.txt`](protected-paths.txt): build system, public core headers, scene format,
  command protocol, ADRs, CI workflows, `AGENTS.md`. A packet may *propose* a change there; it may not
  land one. The coordinator asks, in plain text, and waits.
- **Acceptance is a command, not an opinion.** Each packet lists commands that must exit 0. Numbers
  quoted in docs must come from a recorded run in this session — never from memory.
- **Tests and docs ship with the code.** A packet without both is not done.
- **No merge, no rewrite, no reversal of an approved decision** without explicit approval. Merging a
  PR is the owner's action, or an explicitly approved one.

## 5. Review checklist (the coordinator reviews itself, against written criteria)

1. Does the diff do only what the packet says? (Scope creep → split into a new packet.)
2. Do the tests fail if the change is reverted? (A test that cannot fail is decoration.)
3. Is anything marked complete that is only partly done, or only verified on the host?
4. Are the quoted numbers from a run in this session, with the machine's characteristics stated?
5. Do sanitizer runs still pass (TSan for threading, ASan/UBSan for memory)?
6. Does any other packet's owned paths intersect this diff? If so, integration is not finished.
7. Is the documentation true after the change (counts, contracts, "not done" lists)?

## 6. Integration and conflict resolution

Applied serially to `arena/79a9944e-burhan-engine`, then the full suite re-runs.

- **Path collision** — prevented up front by `plan`; if two proposed packets must touch one file, they
  are ordered, not merged.
- **Semantic conflict** (both compile, one invalidates the other's assumption) — the later packet is
  re-done against the new context; the log records what was discarded and why.
- **Failed acceptance** — the packet returns to `in_progress` with the failing output recorded, or is
  abandoned with a note. It never becomes `done` by editing the ledger.
- **A protected change is required** — stop and ask. That is the only correct resolution.

## 7. What this is not

- Not parallel agents. Wall-clock wins come from concurrent builds/tests, not concurrent thinking.
- Not autonomous. The coordinator cannot approve its own protected change, close a PR, or re-scope an
  approved phase.
- Not a substitute for device verification. A packet touching rendering is host-verified at best until
  it runs on a phone; that limitation must be stated in its packet, not hidden in a summary.

## Execution protocol, revised 2026-12-01 (owner directive: continuous autonomous progress)

Approval is requested **only** for the four architectural decisions that cannot be reversed cheaply:

1. changing the saved scene/project format (compatibility with existing files),
2. replacing an existing subsystem rather than extending it,
3. anything that alters `.github/workflows/` permissions or publishing behaviour,
4. merging a PR or publishing a release.

Everything else — new packets that extend `rhi/`, `rendering/`, `assets/`, `scene/`, `tests/`, new ADRs,
ledger changes, documentation — proceeds without waiting, packet by packet, with the full verification
gate (clean build, suite, TSan, ASan+UBSan, isolation gate, Android CI) before the packet is marked done.

A packet is never "done" because its document exists. A packet is done when its acceptance commands pass
on a committed tree and the commit hash plus CI run ids are recorded in the ledger and progress log.

## Queue, in dependency order

| # | Packet | Depends on | Approval needed |
| --- | --- | --- | --- |
| 1 | `p0-headless-renderer-tests` | nothing now (shader RHI landed) | none |
| 2 | `p0-reflection` | nothing | none (extends `core/`) |
| 3 | `p0-binary-serialization` | 2 | **owner** — changes the saved format |
| 4 | P1.1 render graph + HDR target | 1 | none |

## P0.7 work list, measured 2026-12-01

`Renderer` still makes 35 direct GL calls, which is exactly what blocks a null-backend run:

- `renderer.cpp:57` viewport, and the frame's `ClearColor`/`Clear` pair;
- sky pass `renderer.cpp:254-267` (depth writes off, culling off, then restored);
- opaque pass `renderer.cpp:349-354` (depth/cull/blend block already expressible as `PipelineState`);
- `renderer.cpp:396` `ActiveTexture` + `BindTexture` for the shadow sampler (move to `bindTexture`);
- overlay/gizmo/debug passes `renderer.cpp:430-434` need `BlendFunc(SrcAlpha, OneMinusSrcAlpha)`, which
  `PipelineState` cannot express today — adding blend factors is the *only* new RHI concept P0.7 needs;
- `renderer.cpp:62-65` entry-point completeness check, which is a GL-only concept and belongs in the
  GL device's `initialize`, not in the renderer.

Order: extend `PipelineState` with blend factors (and `CmdList::clearColor`), replace those 35 call sites,
change `Renderer::initialize` to take `rhi::Device&` with the existing `const GlApi&` overload building a
`GlDevice` so the engine and APK path are unaffected, then add the headless tests over `NullDevice`.
