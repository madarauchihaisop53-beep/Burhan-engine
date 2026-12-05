# BURHAN ENGINE — Independent Review Tracker (Session 5)

Maintained by the independent architecture auditor / quality gate (Session 5).
Statuses: NOT REVIEWED · REVIEW IN PROGRESS · FINDINGS IDENTIFIED · FIX REQUIRED ·
FIX IN PROGRESS · FIX VERIFIED · APPROVED · BLOCKED

Rule: an item is never marked FIX VERIFIED until its correction and the relevant
tests have been re-run, and never APPROVED while a CRITICAL or HIGH finding is open.

---

## Audit index

| Audit ID | Date (UTC) | Scope | Status |
| --- | --- | --- | --- |
| S5-AUD-001 | 2026-12-05 | Integration audit of PR #8–#11 core architecture | COMPLETE — see `AUDIT_2026-12-05.md` |
| S5-AUD-002 | — | (next audit) | NOT REVIEWED |

---

## Reviewed heads (as observed 2026-12-05)

| Ref | Commit | Meaning |
| --- | --- | --- |
| `origin/main` | `3089ce6` | merge of PR #7; BART 2.1 + 2.2 only |
| Session 5 branch `arena/d376f252-burhan-engine` | `e08e98c` | PR #8 head + integration audit doc |
| PR #8 `arena/7d296173-burhan-engine` | `e08e98c` | = S5 branch head |
| PR #9 `arena/58330837-burhan-engine` | `ee7e169` | ModuleHost only (1 commit on `08b67a4`) |
| PR #10 `arena/a158c979-burhan-engine` | `e9b4837` | **unified integration** (Lifecycle + ModuleHost + Config + Reflect + Events + Errors) |
| PR #11 `arena/1cd998f6-burhan-engine` | `ed1fcdd` | Events + Errors + duplicate reflect |

---

## Findings register

| ID | Severity | Title | File | Status | Owner decision needed |
| --- | --- | --- | --- | --- | --- |
| S5-001 | CRITICAL | EventBus dispatch continues over destroyed subscribers (use-after-free) | `core/event.cpp` | **FIX VERIFIED** — probe clean, 398/398 ASan+UBSan+TSan | applied by S5 (approval sought in audit) |
| S5-002 | HIGH | `Logger::minLevel_` data race via config listener | `core/log.hpp` | **FIX VERIFIED** — TSan probe 0 warnings, regression test added | not needed |
| S5-003 | MEDIUM | `EventBus::~EventBus` waits on recursive mutex during destruction | `core/event.cpp` | **FIX VERIFIED** — lock removed, contract documented | not needed |
| S5-004 | MEDIUM | `Result<T>` is a second result type on new public APIs | `core/error.hpp` | **FIX VERIFIED** — reduced to thin adapter; monadic API removed; static_assert guards | reported (API signatures unchanged) |
| S5-005 | MEDIUM | `ConfigRegistry::save` non-atomic truncating write can corrupt config | `platform/file_system.cpp` | **FIX VERIFIED** — temp+rename; crash-simulation probe intact | not needed |
| S5-006 | MEDIUM | Release artefacts during BART CI never exercise the integrated core | `.github/workflows/sanitizers.yml` | **FIX VERIFIED** — `pull_request` trigger added; CI sanitizers run **success** | not needed (no permission change) |
| S5-007 | LOW | `EventBus::shutdown()` never called by `Engine::shutdown()` | `runtime/engine.cpp`, `core/event.*` | **FIX VERIFIED** — shutdown()+reopen() lifecycle; 3 tests | not needed |
| S5-008 | LOW | Tests assert `const Event&` lifetime only; missed the destroy-during-dispatch class | `tests/test_event.cpp` | **FIX VERIFIED** — old test corrected, destroy-during-dispatch + reopen tests added | not needed |
| S5-009 | LOW | PR #8 title describes only BART although it also carries Core Task 1 | PR metadata | FINDINGS IDENTIFIED | yes (PR change) |
| S5-010 | LOW | Integration docs describe a superseded plan; `AGENTS.md` said 152 tests | `docs/integration/`, `AGENTS.md` | **PARTIAL** — AGENTS.md corrected to 398; PR8-11 note left intact for provenance | not needed |

---

## Architectural decision compliance (owner decisions §4)

| Decision | Verified fact | Status |
| --- | --- | --- |
| A. PR #10 reflection canonical; #11 duplicate removed | PR #10 tree has only `burhan::reflect::TypeRegistry`; config + scene reflection use it | COMPLIANT (on PR #10) |
| B. Keep `Status`/`Expected`; `Result<T>` removed or thin adapter | `Result<T>` is now a thin adapter over `Expected<T>`; monadic API removed; explicit conversions only | **COMPLIANT** |
| C. ModuleHost owns modules; EngineLifecycle owns state; no competing InitGraph | `InitGraph` gone from PR #10; `ModuleHost` used; `OperationGate`/`EngineLifecycle`/`HandleRegistry` preserved | COMPLIANT (on PR #10) |
| D. BART preserved; Task 1 separated from BART-only #8 | BART byte-identical; BART 2.1/2.2 already merged via PR #7, so PR #8's net diff is Task-1-only. Retitle awaits owner | **COMPLIANT in net diff** (S5-009 needs PR edit) |

---

## Test evidence summary (independently executed)

### Before the fixes (audit baseline)

| Check | Where | Result |
| --- | --- | --- |
| Host suite | branch `e08e98c` | 293 / 0 failures |
| Host suite | PR #10 `e9b4837` | 393 / 0 failures |
| ASan + UBSan (leak detection on) | PR #10 `e9b4837` | 393 / 0, no reports |
| TSan | PR #10 `e9b4837` | 393 / 0, no reports |
| **UAF probe (S5-001)** | PR #10 `e9b4837` | **ASan heap-use-after-free; release SIGSEGV (139)** |
| **Race probe (S5-002)** | PR #10 `e9b4837` | **TSan data race confirmed** |

### After the fixes (commit `9f9f132`)

| Check | Result |
| --- | --- |
| Host suite, `-O2` | **398 / 0 failures** |
| ASan + UBSan, `detect_leaks=1` | **398 / 0**, no reports |
| TSan | **398 / 0**, no reports |
| UAF probe (ASan+UBSan) | passes (was heap-use-after-free) |
| UAF probe (release `-O2`) | exit 0 (was 139 SIGSEGV) |
| Race probe (TSan) | 0 warnings, 399 listener fires |
| Config crash-simulation probe | destination intact, no `.tmp` left |
| `verify-agent-policy.py`, `check-gl-isolation.py` | pass |
| CMake sources/tests vs disk | 21/21 test files, 0 missing |

### GitHub CI on `9f9f132` (reported by GitHub, not run locally)

| Workflow | Run | Conclusion |
| --- | --- | --- |
| sanitizers | 47547070528 | **success** (TSan, ASan+UBSan, policy) |
| android-build | 47547070502 | **success** (native tests, Build APK, Verify APK) |

### Not executed — stated plainly

- **Physical-device validation: none.** No phone was involved in this session.
- Android ARM64/APK was built **by CI**, not by me locally; I verified the source
  and test registration that CI consumes, and CI passed.
- Gradle JVM unit tests ran in CI only.
