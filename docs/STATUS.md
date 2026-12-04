# Status

> **Current milestone: M3.** The P0-a runtime slice (jobs, frame arenas, profiler) has landed on top
> of everything below; see [`M3_PROGRESS.md`](M3_PROGRESS.md) for what changed and what was measured.
> This page still describes the M1.5 packaging state, which remains accurate.

_Milestone 1.5 — a real, installable APK. **An APK now exists and has been verified as a package.**
It has not been installed or launched on a physical device, because no device is reachable from
this environment (see §5)._

## 1. The build

| Fact | Value |
| --- | --- |
| APK | `app/build/outputs/apk/debug/app-debug.apk` |
| Download | <https://github.com/madarauchihaisop53-beep/Burhan-engine/releases> — immutable per-commit `debug-<short-sha>` builds plus rolling `debug-latest` (main), `debug-<branch>-latest` and `debug-pr-<n>-latest` tags. (The size/SHA-256 below describe the historical build from run 46267990927, not whatever `debug-latest` currently carries.) |
| Size | 13,296,806 bytes (12.7 MB) |
| SHA-256 | `5b2a3704190f1a1f8a2212e47df468116900f33d9c24eb805cad21825b55aa46` — identical to the digest GitHub stores for the release asset, so the published file *is* the built file |
| Package | `com.burhan.engine`, versionName `0.1.0`, versionCode `1`, label "BURHAN Engine" |
| Launcher | `com.burhan.engine.MainActivity` (`launchable-activity` in aapt2 badging) |
| SDK | minSdk **26** (Android 8.0), targetSdk 35, compileSdk 35 |
| ABI | `native-code: 'arm64-v8a'` |
| Engine library inside the APK | `lib/arm64-v8a/libburhan_engine.so` — 3,525,280 bytes, **ELF 64-bit LSB shared object, ARM aarch64**, stripped |
| Also packaged | `libc++_shared.so`, `libandroidx.graphics.path.so`, 8 shaders under `assets/shaders/` |
| Built by | GitHub Actions run [46267990927](https://github.com/madarauchihaisop53-beep/Burhan-engine/actions/runs/46267990927) on `ubuntu-24.04` |

Every one of those values is printed by the workflow itself in the pull-request comment, so
they can be re-checked without trusting this file. The debug APK embeds build timestamps, so
its bytes are not bit-reproducible — each build has its own SHA-256.

## 2. What the build proved

These are no longer claims — they ran:

- **Kotlin compiled.** `compileDebugKotlin` is a dependency of both `assembleDebug` and
  `testDebugUnitTest`, and the APK contains `classes.dex`; a Kotlin error would have failed the
  job. 20 app sources.
- **Kotlin unit tests passed.** `testDebugUnitTest` (project management, AI provider defaults).
- **Native engine compiled for arm64-v8a with the real NDK 27** and was packaged as
  `lib/arm64-v8a/libburhan_engine.so` by the CMake external build.
- **Native host suite passed on the runner**: 74/74 at that time (102/102 as of `11576df`, 114/114
  after P0-a, **168/168** after P0.7 — also clean under TSan and ASan/UBSan on the host, with leak
  detection on), including the Android translation-unit type-check.
- **The package is well formed**: aapt2 read the manifest, the ABI directory exists, shaders are
  packaged under `assets/shaders/`.
- **The Gradle wrapper bootstrap works**: `./gradlew --version` succeeded on the runner with the
  pinned Gradle 8.11.1 (the wrapper JAR is not committed).

## 3. Independent ARM64 ABI check (reproducible here)

`./scripts/verify-arm64-abi.sh` cross-compiles all 64 translation units for `aarch64` with clang,
links `libburhan_engine.so` with `-Wl,--no-undefined` and asserts the exported JNI symbols equal
the ones declared in `jni_bridge.cpp` — **10/10, ELF64 `EM_AARCH64` / `ET_DYN`**. It runs without
an NDK, so it can be repeated on any machine; the linked library uses the host C library and is
not installable, it is a compile/link/symbol check.

## 4. Environment limits of this session

The authoring sandbox has **no JDK, Gradle, Android SDK, NDK or Kotlin compiler**, and the hosts
that serve them are unreachable. Building the APK therefore moved to GitHub Actions, where a full
Android toolchain exists. That is why the APK's build evidence comes from CI and not from a local
`./gradlew` run.

## 5. Not verified

1. **Install and launch on a device.** No adb, emulator or phone was available. Expect the first
   manual install to be the first real runtime test — see README for the two-line procedure.
2. On-device rendering, GL ES 3.0 context creation, touch input, landscape layout.
3. Release signing (the APK is a debug build, `minifyEnabled = false`).

## 6. Configuration

- Gradle 8.11.1 (pinned), AGP 8.7.3, Kotlin 2.0.21, NDK `27.0.12077973`, CMake `3.22.1`.
- ABI: **arm64-v8a** by default; `-Pburhan.abis=arm64-v8a,x86_64` adds the emulator ABI.
- `-DANDROID_STL=c++_shared`; the APK carries `libc++_shared.so`.
- Debug and release share the `com.burhan.engine` application id.
- GL ES 3.0 minimum; no Vulkan requirement.

## 7. Known gaps (unchanged by this milestone)

1. Animation (glTF skins) and audio (WAV/OGG) — deliberately not started.
2. Project export/packaging of standalone games.
3. Multi-select, copy/paste, prefab instancing.
4. Performance: no batching or LOD yet.
