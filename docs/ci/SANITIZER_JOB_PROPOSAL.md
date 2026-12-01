# Proposal: sanitizer CI job (packet `qa-ci-sanitizer-job`)

**Status: proposed — nothing in `.github/workflows/` has been modified.** This page exists so the
decision is made against a concrete diff instead of a description.

## Why

The TSan run in the P0-a slice found a real use-after-scope in `JobSystem::parallelFor` that no test
had caught. Today that class of bug is only found when someone remembers to run the sanitizer by
hand — twice in this project the hand-run happened *after* the commit. A gate that runs on every push
turns "we ran it once" into "it cannot regress".

## Proposed diff (new file, no existing workflow touched)

```diff
--- /dev/null
+++ b/.github/workflows/sanitizers.yml
@@ -0,0 +1,58 @@
+# BURHAN Engine — host sanitizer gate.
+#
+# Builds the host test suite twice (ThreadSanitizer, Address+UndefinedBehaviorSanitizer) and fails on
+# any report. Deliberately separate from android-build.yml: a sanitizer regression should be readable
+# as its own check, and the APK pipeline should not get slower or flakier because of it.
+name: sanitizers
+
+on:
+  workflow_dispatch:
+  push:
+    branches: ["main", "arena/**"]
+    paths-ignore: ["docs/**", "**.md", "LICENSE*", "LICENSES.md"]
+
+permissions:
+  contents: read          # the whole job only reads the repository
+
+env:
+  CC: gcc
+  CXX: g++
+
+jobs:
+  tsan:
+    name: ThreadSanitizer
+    runs-on: ubuntu-24.04
+    timeout-minutes: 45
+    steps:
+      - uses: actions/checkout@v4
+      - name: Configure
+        run: cmake -S app/src/main/cpp -B build-tsan -DCMAKE_BUILD_TYPE=RelWithDebInfo
+               -DBURHAN_BUILD_TESTS=ON -DCMAKE_CXX_FLAGS="-fsanitize=thread -g"
+               -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread"
+      - name: Build
+        run: cmake --build build-tsan -j"$(nproc)"
+      - name: Run
+        env:
+          TSAN_OPTIONS: halt_on_error=1
+        run: ./build-tsan/tests/burhan_tests
+
+  asan-ubsan:
+    name: AddressSanitizer + UBSan
+    runs-on: ubuntu-24.04
+    timeout-minutes: 45
+    steps:
+      - uses: actions/checkout@v4
+      - name: Configure
+        run: cmake -S app/src/main/cpp -B build-asan -DCMAKE_BUILD_TYPE=RelWithDebInfo
+               -DBURHAN_BUILD_TESTS=ON
+               -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -g"
+               -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
+      - name: Build
+        run: cmake --build build-asan -j"$(nproc)"
+      - name: Run
+        env:
+          ASAN_OPTIONS: detect_leaks=1:halt_on_error=1
+          UBSAN_OPTIONS: print_stacktrace=1:halt_on_error=1
+        run: ./build-asan/tests/burhan_tests
```

## Permissions

| Workflow | `contents` | `pull-requests` | Secrets | Used for |
| --- | --- | --- | --- | --- |
| `android-build.yml` (existing) | **write** | **write** | none | publishes the release asset and comments the APK facts on the PR |
| `sanitizers.yml` (proposed) | **read** | none | none | compile + run only |

The proposed job is strictly less privileged than what already exists. It cannot push, cannot publish,
cannot comment, and holds no credentials. `actions/checkout@v4` is the only third-party step; if the
project prefers immutable pins it should be pinned by commit SHA in the same change.

## Impact on the existing pipeline

- **No change to `android-build.yml`**: same triggers, same permissions, same artefact. The APK job
  and the release link are untouched.
- **New required-check candidate**: two extra check names (`ThreadSanitizer`, `AddressSanitizer +
  UBSan`). They should be *advisory* until the suite has been stable for a few runs; a flaky gate that
  blocks merges is worse than a manual one.
- **Cost**: roughly 8–12 minutes of two-core runner time per push (the suite is 124 cases and runs in
  under a second; the build dominates). Roughly double the current per-push CI minutes.
- **Failure mode is informative**: a report names the file and line, and the job fails at the first
  report (`halt_on_error=1`), rather than producing a wall of linked warnings.

## Security notes

- The job runs code from the branch it is triggered on — the same trust model as the existing APK
  job. Fork PRs get a read-only token from GitHub, and this job needs nothing more.
- No artifacts are uploaded, so no untrusted binary leaves the runner under the project's name.
- `detect_leaks=1` in ASan may report the profiler's intentionally leaked registry (ADR 0005). If it
  does, the fix is a suppression file committed next to the workflow — **not** disabling leak
  detection, which would hide real leaks in the engine.

## What happens on approval

1. Add `.github/workflows/sanitizers.yml` exactly as above (this is the protected change).
2. Run it once and record the run id in `docs/CI.md`.
3. Mark `qa-ci-sanitizer-job` done in the ledger with that run id as evidence.
4. Only then consider making the checks required, after a stable streak.
