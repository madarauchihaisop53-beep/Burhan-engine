# Building the APK in CI (and what is blocked today)

## The blocker, precisely

Pushing `.github/workflows/android-build.yml` from this session fails with:

```
! [remote rejected] ... (refusing to allow a GitHub App to create or update workflow
`.github/workflows/android-build.yml` without `workflows` permission)
```

The same operation through the REST API (`PUT /repos/:owner/:repo/contents/.github/workflows/...`)
returns `403 Resource not accessible by integration`.

That is not a rate limit or a misconfiguration of this repository: the **GitHub App installation
used for this session was granted repository permissions without `Workflows`**. GitHub refuses
any write to `.github/workflows/**` from such a token, on every branch, including the default
branch. No repository setting can lift it, and changing account-level App permissions is
something this session must not do without the owner's authorisation.

## What is needed

Either of these unblocks the build, both are one-time and take under a minute:

1. **Add the file manually (fastest, no permission changes).**
   GitHub → repository → *Add file* → *Create new file* → set the path to
   `.github/workflows/android-build.yml` → paste the contents of `ci/android-build.yml`
   → commit.
   Any push after that (or *Actions → android-build → Run workflow*) builds the APK.

2. **Grant the App the permission.**
   GitHub → *Settings* → *Applications* → *Installed GitHub Apps* → the App used by this
   session → *Configure* → *Repository permissions* → set **Workflows: Read and write** → save.
   Then this session can push the workflow itself.

## What the workflow does

1. `actions/checkout`, JDK 17 (Temurin), `android-actions/setup-android`.
2. Installs the pinned toolchain from `sdkmanager`: `platforms;android-35`,
   `build-tools;35.0.0`, `ndk;27.0.12077973`, `cmake;3.22.1`.
3. Builds and runs the native suite on the runner (74 cases) — the Android sources are also
   type-checked here against the shim and the real Khronos GL headers.
4. `./gradlew assembleDebug testDebugUnitTest`.
5. Prints `aapt2 dump badging`, the packaged `lib/` entries and the shader assets.
6. Uploads `app-debug.apk` as the artifact `burhan-engine-debug-apk`.

Artifact download: *Actions → android-build → (latest run) → Artifacts →
burhan-engine-debug-apk*.

## Building locally instead

```
./gradlew assembleDebug          # gradlew bootstraps Gradle 8.11.1 if the wrapper JAR is absent
adb install -r app/build/outputs/apk/debug/app-debug.apk
```

Requires JDK 17, Android SDK 35, NDK 27.0.12077973 and CMake 3.22.1, or simply open the project
in Android Studio.
