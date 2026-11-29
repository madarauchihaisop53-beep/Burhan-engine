# Khronos GLES 3.0 headers

Verbatim copies from the Khronos registries, used **only** by the host-side constant check:

- `GLES3/gl3.h`, `GLES3/gl3platform.h` — KhronosGroup/OpenGL-Registry `api/GLES3/`
- `KHR/khrplatform.h` — KhronosGroup/EGL-Registry `api/KHR/`

SPDX-License-Identifier: MIT (Khronos Group).

The engine never includes these in a shipped build: on Android the NDK's own `<GLES3/gl3.h>`
is used for the `BURHAN_VERIFY_GL_CONSTANTS` static_asserts. Vendoring them here lets the same
cross-check run on any developer machine and in CI, which is how two invalid ES constants
(`GL_MULTISAMPLE`, `GL_FRAMEBUFFER_SRGB`) were caught before anyone tried a device build.
