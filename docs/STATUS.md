# Status

_Milestone 1.5 — Android build readiness. No APK has been produced yet; the reason is a
credential limitation on the build machine, documented below and in [`CI.md`](CI.md)._

## 1. Environment audit (the machine this milestone ran on)

| Component | Available | Notes |
| --- | --- | --- |
| Host C++ compiler | ✅ | GCC 12.2.0 (Debian 12) |
| CMake / Ninja | ✅ | installed from PyPI (4.4.5 / 1.13.2) into a temporary prefix |
| clang (ARM64) | ✅ | `pip install ziglang` → clang 21 cross-compiler for `aarch64-linux-gnu` |
| GLSL ES validator | ✅ | glslang 14.3.0 built from a pinned source tarball |
| **JDK** | ❌ | no `java`/`javac`; JDK distributions live on hosts blocked here |
| **Gradle** | ❌ | — |
| **Android SDK / platform / build-tools** | ❌ | `dl.google.com` and Maven are unreachable |
| **Android NDK** | ❌ | `dl.google.com` |
| **Kotlin compiler** | ❌ | ships via Gradle/Maven |
| adb / emulator / device | ❌ | no physical device attached |

Logical consequence: the native engine can be built and tested here, the Android app cannot.
Rather than claim otherwise, milestone 1.5 maximises what *can* be proven and prepares a
one-click path to the APK.

## 2. Verified in this milestone

| Check | Result |
| --- | --- |
| Native test suite | **74 / 74 passing** (`./scripts/verify-native.sh`) |
| Android sources type-check (`-D__ANDROID__` + NDK/JNI shim) | pass |
| GL constants vs real Khronos `GLES3/gl3.h` | pass (2 invalid constants found and fixed earlier) |
| **ARM64 cross-compile** | **64 translation units** (engine C++ + Lua 5.4 + JNI/EGL sources) compile for `aarch64` with clang |
| **ARM64 shared-library link** | `libburhan_engine.so` links with `-Wl,--no-undefined`; ELF `EM_AARCH64` / `ET_DYN`; **10 JNI exports** match `jni_bridge.cpp` exactly |
| Shader validation | 8 / 8 compile for GL ES 3.0 (glslang 14.3.0) |

Reproduce the ARM64 check (needs only Python + `pip install ziglang`):

```bash
ZIG=$(python3 -c "import ziglang,os;print(os.path.join(os.path.dirname(ziglang.__file__),'zig'))") \
  ./scripts/verify-arm64-abi.sh
```

**Caveat, stated plainly:** that library links against the host C library, not Android's
bionic, so it is *not installable*. It proves the source compiles for the device architecture,
links with no missing internal symbols, and exposes the exact JNI surface Kotlin expects — it
does not prove on-device behaviour.

## 3. What is blocked, and exactly why

`./gradlew assembleDebug` cannot run here: there is no JDK, no Android SDK and no NDK.

The intended substitute is GitHub Actions. Creating `.github/workflows/android-build.yml` is
refused:

```
! [remote rejected] (refusing to allow a GitHub App to create or update workflow
`.github/workflows/android-build.yml` without `workflows` permission)
PUT /repos/.../contents/.github/workflows/... → 403 Resource not accessible by integration
```

The App installation used for this session has no **Workflows** permission, so no branch, no
API call and no repository setting available to this session can create a workflow file.
Two ways to unblock, both under a minute — see [`CI.md`](CI.md):

1. add the file manually (contents are ready in `ci/android-build.yml`), or
2. grant the App *Repository permissions → Workflows: Read and write*.

Once the workflow exists it builds the APK, prints `aapt2 dump badging` and the packaged
`lib/` entries, and uploads `burhan-engine-debug-apk`.

## 4. Not verified yet (needs CI or a local machine)

- Kotlin compilation (20 app sources + 2 unit-test sources).
- APK packaging, signing, install and launch.
- On-device rendering, touch input, landscape layout, GL ES 3.0 context creation.

## 5. Ready for the build

- Gradle 8.11.1 (pinned via `gradle/wrapper/gradle-wrapper.properties`), AGP 8.7.3, Kotlin 2.0.21.
- `gradlew` bootstraps that exact distribution when the wrapper JAR is absent.
- NDK `27.0.12077973`, CMake `3.22.1` (pinned in `app/build.gradle.kts`).
- `compileSdk`/`targetSdk` 35, **`minSdk` 26 (Android 8.0)**.
- AABI default `arm64-v8a`; `-Pburhan.abis=arm64-v8a,x86_64` adds the emulator ABI.
- JVM unit tests for project management and AI provider configuration.
- Release/debug share the `com.burhan.engine` application id.

## 6. Known gaps (unchanged by this milestone)

1. Animation (glTF skins) and audio (WAV/OGG) — not started, deliberately.
2. Project export/packaging of standalone games.
3. Multi-select, copy/paste, prefab instancing.
4. Performance: no batching or LOD yet.
