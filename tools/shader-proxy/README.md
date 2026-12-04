# Shader proxy validator (P2-BART-2.4)

A **proxy** GLSL check for `app/src/main/assets/shaders/*.{vert,frag}`, used because the host has no
`glslangValidator`, `glslc` or `spirv-val`, and the PyPI glslang wheels are unavailable.

It compiles each shader with glslang (WebAssembly, via the `@webgpu/glslang` npm package, dev-only)
after applying these mechanical, semantics-preserving rewrites:

1. `#version 300 es` becomes `#version 310 es` (glslang emits SPIR-V only for ES >= 3.10);
2. `layout(location = N)` is added to every user `in`/`out`;
3. `layout(binding = N)` is added to every sampler and uniform block;
4. loose non-opaque uniforms (including arrays) are wrapped in a `std140` block with the same member name.

## What it proves, and what it does not

- Proves: syntax, types, and most semantic errors of the GLSL ES 3.00 source are caught by a real compiler.
  A negative control (`float bad = vec3`) is rejected at the correct line.
- Does **not** prove: that a GLES 3.00 driver (Mali-G68 / Adreno / PowerVR) accepts the shader. Driver
  compilation, precision, and linking are only checked on device.

## Run

```sh
mkdir -p /tmp/glsl-check && cd /tmp/glsl-check && npm install --no-audit --no-fund @webgpu/glslang@0.0.15
cp <repo>/tools/shader-proxy/validate.mjs . && node validate.mjs <repo>/app/src/main/assets/shaders $(cd <repo>/app/src/main/assets/shaders && ls *.vert *.frag)
```

Exit code is 0 only when every shader compiles. Last run: 16/16 OK (see `docs/BART_P2_IMPLEMENTATION.md`).

Dependency note: `@webgpu/glslang` is a dev-only tool, not shipped in the APK. It is a new external
dependency and is listed for owner review.
