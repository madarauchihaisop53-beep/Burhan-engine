# Building the APK in CI

The APK is built by GitHub Actions on a clean Ubuntu runner. This file explains what the
workflow does, how to read a failure, and why the build cannot run on every machine.

Workflow: [`.github/workflows/android-build.yml`](../.github/workflows/android-build.yml)
Runs: [Actions → android-build](https://github.com/madarauchihaisop53-beep/Burhan-engine/actions/workflows/android-build.yml)

## Download the built APK

Every successful build refreshes one rolling release:

**https://github.com/madarauchihaisop53-beep/Burhan-engine/releases/download/debug-latest/app-debug.apk**

The same file is attached to the run as the artifact `burhan-engine-debug-apk`. The pull
request receives a comment with its size, SHA-256, `aapt2 dump badging` output and the list of
packaged native libraries, so a build can be audited without downloading anything.

## What the job does

| Step | Purpose |
| --- | --- |
| Checkout, JDK 17 | Ubuntu 24.04 image, Temurin 17 |
| Install pinned Android SDK packages | `platforms;android-35`, `build-tools;35.0.0`, `ndk;27.0.12077973`, `cmake;3.22.1` — installed explicitly with `sdkmanager --sdk_root`, with a fallback download of the official command-line tools |
| Set up Gradle | `gradle/actions/setup-gradle` pinned to Gradle 8.11.1 |
| Native tests | CMake + Ninja host build of the engine, then the test binary (123 cases today) (also type-checks the Android translation units) |
| Build APK | `gradle assembleDebug testDebugUnitTest --continue` |
| Verify APK contents | asserts the file exists, prints badging, native libraries and packaged shaders |
| Upload APK / publish release | artifact + rolling `debug-latest` release |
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

The workflow declares `contents: write` (to publish the release) and `pull-requests: write`
(to post the build report). The `GITHUB_TOKEN` is scoped to the repository; no personal token
is used.
