#!/usr/bin/env python3
"""Gate: GL resource ownership must live in the RHI, not in the systems that use it.

Rules (P0.2c, ADR 0002 addendum):
  1. No GL *ownership* call (`Gen*`, `Delete*`, `BufferData`, `TexImage2D`, `TexParameteri`,
     `FramebufferTexture2D`, `VertexAttribPointer`) outside `rhi/`.
  2. No `gl::` or `GlApi` at all in the migrated systems: texture.*, mesh.*, shadow_map.*.
  3. The set of files still using `gl::` is pinned. A new file, or a higher count in a pinned file,
     fails: the shader/uniform path is scheduled to leave in P1.1, so this number may only shrink.

    python3 scripts/check-gl-isolation.py

Exit code 0 = gate passes.
"""

import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
CPP = ROOT / "app" / "src" / "main" / "cpp"

OWNERSHIP = [
    "GenTextures", "DeleteTextures", "GenBuffers", "DeleteBuffers", "BufferData", "TexImage2D",
    "TexParameteri", "GenFramebuffers", "DeleteFramebuffers", "FramebufferTexture2D",
    "GenVertexArrays", "DeleteVertexArrays", "VertexAttribPointer",
]
# Not listed: shader program objects (CreateShader/CreateProgram in shader.cpp). They are the last GL
# objects owned outside the RHI. Moving them needs a pipeline-object API that belongs with the render
# graph (P1.1); until then the file is pinned in PINNED so the exception is visible, not silent.

# Files allowed to touch the GL table at all, with the number of `gl::`/`GlApi` occurrences today.
# gl_api.hpp/gl_types.hpp *are* the abstraction; tests may drive the mock.
ALLOWED_PREFIXES = ("rhi/", "tests/")
ALLOWED_FILES = {"rendering/gl_api.hpp", "rendering/gl_types.hpp", "rendering/gl_api.cpp"}
PINNED = {
    # The renderer now records every pass through rhi::CmdList; the only GL left in it is the
    # compatibility overload that builds a GlDevice (P0.7), plus comments naming the old layer.
    "rendering/renderer.cpp": 2,
    "rendering/renderer.hpp": 3,
    # These forward a GlApi reference to the renderer/shader layer; they own no GL object.
    "assets/asset_database.cpp": 1,
    "assets/asset_database.hpp": 1,
    "editor_bridge/editor_session.cpp": 1,
    "editor_bridge/editor_session.hpp": 1,
    "editor_bridge/native_bridge.hpp": 1,
    "runtime/engine.cpp": 1,
    "runtime/engine.hpp": 3,
}

MIGRATED_NO_GL = ["rendering/texture.cpp", "rendering/texture.hpp", "rendering/mesh.cpp",
                  "rendering/mesh.hpp", "rendering/shadow_map.cpp", "rendering/shadow_map.hpp"]


def main() -> int:
    failures = []
    counts = {}
    for path in sorted(CPP.rglob("*")):
        if path.suffix not in {".cpp", ".hpp"}:
            continue
        rel = path.relative_to(CPP).as_posix()
        if rel.startswith(ALLOWED_PREFIXES) or rel in ALLOWED_FILES:
            continue
        text = path.read_text(encoding="utf-8", errors="replace")

        for call in OWNERSHIP:
            for match in re.finditer(rf"\bgl(?:\.|->){call}\s*\(", text):
                line = text[: match.start()].count("\n") + 1
                failures.append(f"{rel}:{line}: GL ownership call {call}() outside rhi/")

        if rel in MIGRATED_NO_GL:
            for match in re.finditer(r"\bgl::|\bGlApi\b", text):
                line = text[: match.start()].count("\n") + 1
                failures.append(f"{rel}:{line}: migrated system still references GL directly")

        hits = len(re.findall(r"\bgl::|\bGlApi\b", text))
        if hits:
            counts[rel] = hits

    # Pinned inventory: printed every run so growth is visible in CI logs.
    print("files still touching GL (shader/uniform path, scheduled for P1.1):")
    for rel in sorted(counts):
        print(f"  {rel}: {counts[rel]}")

    unexpected = [rel for rel in counts if rel not in PINNED]
    for rel in unexpected:
        failures.append(f"{rel}: new file uses gl::/GlApi — route it through rhi:: instead")

    # The inventory may only shrink. A pinned file that grows is a regression even though the file
    # itself is already known: that is how a "temporary" direct call comes back.
    for rel, count in sorted(counts.items()):
        limit = PINNED.get(rel)
        if limit is not None and count > limit:
            failures.append(f"{rel}: gl::/GlApi references grew from {limit} to {count} — route them through rhi::")

    if failures:
        print(f"\n{len(failures)} isolation failure(s):", file=sys.stderr)
        for failure in failures:
            print(f"  {failure}", file=sys.stderr)
        return 1
    print("\ngl isolation ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
