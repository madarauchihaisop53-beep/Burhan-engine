# Third-party licences

BURHAN Engine ships third-party code in `third_party/` and links it into the native
library. All of it is permissively licensed and compatible with a closed-source
commercial game export. This file is the authoritative list; add an entry whenever a
dependency is added and keep the upstream licence text next to the code.

| Dependency | Version | Vendor path | Licence | Used for |
| --- | --- | --- | --- | --- |
| GLM | 1.0.1 | `third_party/glm` | MIT | Vector/matrix math |
| nlohmann/json | 3.11.3 | `third_party/nlohmann` | MIT | Scene files, editor/bridge JSON protocol |
| stb_image / stb_image_write | master (vendored) | `third_party/stb` | MIT or Public Domain (dual) | PNG/JPEG/BMP/TGA decoding |
| stb_truetype | master (vendored) | `third_party/stb` | MIT or Public Domain (dual) | Future UI text atlas |
| Lua | 5.4.7 | `third_party/lua` | MIT | Gameplay scripting |
| glslang | 14.3.0 (**build-time only, not vendored**) | — | BSD-3-Clause / Khronos | Offline GLSL ES validation of `app/src/main/assets/shaders` |
| Khronos GLES 3.0 headers | OpenGL-Registry / EGL-Registry main | `third_party/khronos` | MIT (Khronos) | Host-side verification of the engine's GL constants (`BURHAN_VERIFY_GL_CONSTANTS`) |

## Notes

- `third_party/lua` contains the Lua core only (`lua.c` and `luac.c` are excluded, so no
  standalone interpreter is embedded).
- glslang is not shipped or linked; it is used on the build machine to validate shaders
  before they are committed. The Android build only needs the compiled `.vert`/`.frag`
  sources.
- Dear ImGui (planned for the desktop-free in-app editor UI) is MIT. Jolt Physics, if
  adopted over the built-in solver, is MIT. Both will be pinned by tag and recorded here
  before integration.
- No dependency in this repository requires attribution in the shipped game UI. The MIT
  notice must still be reproduced in exported game builds; `docs/EXPORT.md` covers that.
