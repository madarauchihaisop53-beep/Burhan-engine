# Building the APK in CI

The APK is built by GitHub Actions on a clean Ubuntu runner. This file explains what the
workflow does, how to read a failure, and why the build cannot run on every machine.

Workflow: [`.github/workflows/android-build.yml`](../.github/workflows/android-build.yml)
Runs: [Actions → android-build](https://github.com/madarauchihaisop53-beep/Burhan-engine/actions/workflows/android-build.yml)

## Download the built APK

Every commit and every pull request gets its own downloadable debug APK (the standing rule since
2026-12-02):

| Tag | Meaning |
| --- | --- |
| `debug-<short-sha>` | Immutable build of that exact commit (a prerelease, created on push) |
| `debug-latest` | Rolling latest build of `main` |
| `debug-<branch-slug>-latest` | Rolling latest build of a non-main branch (e.g. `debug-arena-13766739-burhan-engine-latest`) |
| `debug-pr-<n>-latest` | Rolling latest build of pull request `n` (created/updated on PR open, reopen and every push to the branch) |

Download URLs follow the pattern
`https://github.com/madarauchihaisop53-beep/Burhan-engine/releases/download/<tag>/app-debug.apk`.
The same file is attached to the run as the artifact `burhan-engine-debug-apk-<full-sha>`. The
pull request receives a comment with the per-commit and per-PR links, plus the size, SHA-256,
`aapt2 dump badging` output and the list of packaged native libraries, so a build can be audited
without downloading anything.

The workflow triggers on every push to `main` and `arena/**` (documentation-only commits
included) and on `opened`/`reopened` pull-request events — deliberately not on `synchronize`,
because the push to the PR branch already builds that commit. Releases are published only for
same-repository events; fork builds still produce the artifact but no releases.

## What the job does

| Step | Purpose |
| --- | --- |
| Checkout, JDK 17 | Ubuntu 24.04 image, Temurin 17 |
| Install pinned Android SDK packages | `platforms;android-35`, `build-tools;35.0.0`, `ndk;27.0.12077973`, `cmake;3.22.1` — installed explicitly with `sdkmanager --sdk_root`, with a fallback download of the official command-line tools |
| Set up Gradle | `gradle/actions/setup-gradle` pinned to Gradle 8.11.1 |
| Native tests | CMake + Ninja host build of the engine, then the test binary (the full native suite) (also type-checks the Android translation units) |
| Build APK | `gradle assembleDebug testDebugUnitTest --continue` |
| Verify APK contents | asserts the file exists, prints badging, native libraries and packaged shaders |
| Upload APK / publish releases | artifact `burhan-engine-debug-apk-<sha>` + per-commit `debug-<sha>` prerelease, rolling branch tag and rolling `debug-pr-<n>-latest` tag |
| Wrapper bootstrap smoke test | `./gradlew --version` — covers the wrapper bootstrap that ships in the repo (non-blocking) |
| Publish failure diagnostics | on failure, posts the Gradle excerpt and failing test assertions as a pull-request comment and as annotations |

`--continue` means a failing unit test does not prevent the APK from being packaged; the run
still turns red so the failure is not ignored.

## Why not build locally here?

The authoring environment has no JDK, Android SDK, NDK or Kotlin compiler, and the hosts that
serve them (`dl.google.com`, Maven Central) are unreachable. CI is the only Android toolchain
available, so the workflow is also the reference for "what a correct build looks like".

## Reading a failure

The run log itself is served from a host that is not reachable from every environment, so the
workflow republishes what matters: the failing pull-request comment contains the last 150 lines
of Gradle output and every failing test assertion, and the check run carries error annotations.

## Local equivalent

```bash
./gradlew assembleDebug testDebugUnitTest      # needs JDK 17 + SDK 35 + NDK 27 + CMake 3.22.1
./gradlew assembleDebug -Pburhan.abis=arm64-v8a,x86_64   # extra ABI for the emulator
```

## Permissions

The workflow declares `contents: write` (to publish the releases) and `pull-requests: write`
(to post the build report). The `GITHUB_TOKEN` is scoped to the repository; no personal token
is used. Releases are skipped for fork builds, whose token is read-only. The workflow uses one
concurrency group per commit (`cancel-in-progress: false`), so a newer push can never starve or
cancel an older commit's build — every commit keeps its own APK. The rolling branch/PR tags are
last-write-wins when two builds of the same branch land close together.

## Sanitizer gate (`sanitizers.yml`)

A second workflow, deliberately separate from the APK pipeline: `contents: read` only, no secrets, no
artifacts, no PR comments. It runs `scripts/build-host-tests.sh` twice (ThreadSanitizer;
AddressSanitizer + UBSan) plus `scripts/verify-agent-policy.py`, which fails if the owner's two
rendering/hardware policy statements in `AGENTS.md` are altered.

First run: `46658731223` on `a2ed03a` — success (policy, ThreadSanitizer, AddressSanitizer + UBSan).
The APK workflow also passed on the same commit (`46658731143`).

Advisory until it has a stable streak: the checks are not required for merging, because a flaky gate
that blocks merges is worse than the manual runs it replaces.

There are no sanitizer suppressions. On 2026-12-01 the suite was clean under ASan with
`detect_leaks=1`, so no suppression was needed; if one is ever added it must name the exact frame and
live in a committed `.supp` file, never disable detection.
