# Agent instructions — BURHAN Engine

BURHAN Engine is a native Android 3D game engine: C++20 engine + OpenGL ES 3.0 renderer, Kotlin
editor shell, JNI bridge, Lua 5.4 scripting, and an AI agent loop that drives the editor through
a permission-checked tool registry.

## Skills

36 curated, unmodified third-party **Agent Skills** are installed in
[`.agents/skills/`](.agents/skills). The index, provenance, licence and adaptation notes are in
[`.agents/README.md`](.agents/README.md); per-skill source, commit and content hash are in
[`.agents/skills-lock.json`](.agents/skills-lock.json).

Use them like this:

1. Read `.agents/README.md` (once) to see what exists and how each skill maps to this project.
2. Choose **only** the skills relevant to the task at hand and read their `SKILL.md` — every skill
   is `<name>/SKILL.md`, with optional `references/` and `assets/` loaded on demand.
3. Never edit files under `.agents/skills/`: they are upstream copies, verified by
   `python3 scripts/verify-skills.py`. Project-specific guidance belongs in `docs/`, not in a skill.

Most useful entry points by task: rendering and lighting → `forge-basic-lighting`,
`forge-cascaded-shadow-maps`, `forge-hdr-tone-mapping`; assets → `forge-asset-pipeline`,
`forge-mesh-loading`; editor → `forge-3d-picking`, `forge-import-settings-editor`; animation →
`forge-skinning-animations`; Android/JNI → `android-jni-security`, `android-profiler`; AI →
`appfunctions`, `litert-runtime`; performance → `performance-optimization`.

## Project constraints that override any skill advice

- **Rendering architecture (owner policy, 2026-12-01).** The engine must use a scalable,
  backend-independent rendering architecture. OpenGL ES 3.0 is the current Android backend, not the
  engine's graphics ceiling. The architecture must accommodate future Vulkan and other rendering
  backends without requiring them to be implemented immediately.
- **Reference hardware (owner policy, 2026-12-01).** Samsung Galaxy A17 5G / Mali-G68 is the minimum
  development and compatibility reference, not the engine's performance or graphics ceiling. The
  engine must scale to more capable hardware.
- **arm64-v8a**, Android 8.0+ (minSdk 26).
- These two policy statements are asserted verbatim by `scripts/verify-agent-policy.py`; changing
  them requires the owner's explicit decision, and `docs/agents/protected-paths.txt` lists this file.
- All GL access goes through the engine's own `GlApi` table — never add direct `<GLES3/gl3.h>` calls.
- Every native change must keep `./scripts/verify-native.sh` green and must not regress the
  native suite (398 cases as of the PR #8-#11 core integration; see `docs/audit/`).

## Build and verify

```bash
./scripts/verify-native.sh                  # host build + native tests + Android type-check
./scripts/verify-arm64-abi.sh               # ARM64 compile, link and JNI export check
python3 scripts/verify-skills.py            # Agent Skills integrity
```

The APK is produced by GitHub Actions (`.github/workflows/android-build.yml`) and published as
per-commit `debug-<short-sha>` prereleases, a rolling `debug-pr-<n>-latest` tag per pull request,
and a rolling per-branch tag (`debug-latest` on `main`); see `docs/CI.md` and `docs/STATUS.md`
for what is and is not verified.
