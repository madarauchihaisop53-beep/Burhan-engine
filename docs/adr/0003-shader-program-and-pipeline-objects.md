# ADR 0003 — Shader programs and pipeline objects behind the RHI

Status: accepted 2026-12-01 (owner approved packet `p0-shader-program-rhi`). Implementation in progress.

## Context: what the audit found

`rendering/shader.hpp` exposes nine uniform setters and a program handle:

```
bool build(const GlApi&, const std::string& vs, const std::string& fs, std::string* error);
void destroy(const GlApi&);
bool valid() const;                     // program_ != 0
void bind(const GlApi&) const;          // glUseProgram
gl::Int uniform(const GlApi&, const char* name) const;   // cached in uniformCache_
void setInt/setFloat/setVec2/setVec3/setVec4/setMat3/setMat4/setVec4Array(const GlApi&, const char*, ...)
```

`gl::Handle compileShaderStage(const GlApi&, gl::Enum, const std::string&, std::string*)` is a free
helper in the same header. `rendering/shader.cpp` holds 48 `gl::`/`GlApi` references: that file is the
largest remaining GL owner outside `rhi/`, and the only one that creates GPU objects.

`rendering/renderer.cpp` holds a `Shader` member per pass (pbr, shadow, unlit, sky) and calls
`shader_.bind(gl)` and `shader_.setMat4/setFloat/setInt/setVec3(gl, ...)` at 44 sites. Uniforms are set
*after* `bind`, which is a GL requirement, not a coincidence of style.

Consequence today: no render pass can run without a GL context, so the null backend cannot drive the
renderer (blocks P0.7), and a pipeline cannot be described as data (blocks P1.1's render graph).

## Decision

Add two objects to the RHI and migrate `Shader` onto them, keeping the renderer's call shape.

### Shader programs

```cpp
struct ShaderTag {};
using ShaderHandle = Handle<ShaderTag>;

struct ShaderProgramDesc {
    const char* vertexSource = nullptr;
    const char* fragmentSource = nullptr;
    const char* debugName = "";        // error messages must say which pass failed to compile
};

// Device
virtual ShaderHandle createShaderProgram(const ShaderProgramDesc&, std::string* error) = 0;
virtual bool destroyShaderProgram(ShaderHandle) = 0;
virtual void bindShaderProgram(ShaderHandle) = 0;
virtual bool setUniform(ShaderHandle, const char* name, UniformValue) = 0;   // see below
```

Uniforms: one entry point with a small tagged union rather than nine virtuals, because the set is
open-ended once matrices and arrays arrive:

```cpp
enum class UniformType : uint8_t { Int, Float, Vec2, Vec3, Vec4, Mat3, Mat4, Vec4Array };
struct UniformValue {
    UniformType type = UniformType::Float;
    int count = 1;            // array length for Vec4Array
    const float* floats = nullptr;   // 1..16 scalars; ints travel in `ints`
    const int* ints = nullptr;
};
```

The GL backend resolves locations once per program (`unordered_map<std::string, int>`), exactly as
`Shader::uniformCache_` does today, and reports an unknown name to the log once instead of every frame.
The null backend records the call (`setUniform <name> <type>`), validates that the program exists, and
does nothing else — it is a validation backend, not a no-op: a null run must still catch a uniform set
on a stale program or an empty source.

### Pipeline objects

```cpp
struct PipelineDesc {
    ShaderHandle shader;
    PipelineState state;      // already exists from P0.2b
};

virtual PipelineHandle createPipeline(const PipelineDesc&, std::string* error) = 0;
virtual bool destroyPipeline(PipelineHandle) = 0;
// CmdList
virtual void bindPipeline(PipelineHandle) = 0;
```

`bindPipeline` binds the program and applies the state. **Order inside the GL implementation: state
calls first, then `glUseProgram`** — that reproduces today's sequence exactly (the shadow pass applies
its state, then binds the shader) and keeps the 40-event frame regression test byte-identical, because
the recording mock does not record `UseProgram`.

## Migration plan (mechanical, in this order)

1. RHI: handle, desc, device virtuals, `bindPipeline`; GL + null implementations; unit tests for the
   null backend's validation (stale handle, empty source) and for pipeline state ordering via the mock.
2. `Shader`: drop `program_`/`uniformCache_`/`GlApi`; hold `rhi::Device*` + `rhi::ShaderHandle`; keep
   `build/bind/set*/destroy` with `rhi::Device&` in place of `const GlApi&`. Call sites in
   `renderer.cpp` change mechanically (`gl` → `*device_`), not structurally.
3. Gate: drop `rendering/shader.cpp` and `rendering/shader.hpp` from `PINNED` in
   `scripts/check-gl-isolation.py`, and re-measure `renderer.cpp` (it must shrink by the shader calls it
   no longer makes directly).
4. Evidence required before this packet is done: 40-event test unchanged, full suite, TSan, ASan+UBSan,
   isolation gate green with `shader.cpp` absent, Android CI green.

## Risks

- **Program lifetime.** `Shader` is copy-deleted but was default-constructible; the handle must reset to
  `{}` on destroy so a double destroy is a refused stale handle rather than a crash (the RHI table
  already guarantees that).
- **Uniform cache invalidation.** Caching per program is safe because the handle generation changes when
  the program is recreated; the cache must live beside the handle, not in a global map keyed by name.
- **Null backend temptation.** It must reject what GL rejects (empty source, stale handle); a null
  backend that accepts everything makes every headless test meaningless.
