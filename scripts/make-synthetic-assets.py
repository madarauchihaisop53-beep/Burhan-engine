#!/usr/bin/env python3
"""Generate the synthetic GLB sample assets used by the Milestone 2 asset tests.

The real world asset (a plate-armour knight exported from Blender) cannot be attached to this
repository, so every automated asset check runs on files produced here instead. They are
deliberately small and boring: one primitive per case, no animation, no skinning, no compression
extensions. What they *do* cover is each input the importer and the PBR shader depend on:

  unit-cube.glb             baseline dielectric geometry
  group-scaled-cm-cube.glb  the same mesh under a 0.01 group node (unit conversion)
  metal-smooth.glb          metallic 1.0, roughness 0.15 (metal response)
  dielectric-rough.glb      metallic 0.0, roughness 0.9 (diffuse response)
  mr-textured.glb           embedded base colour + metallicRoughness PNGs
  normal-mapped.glb         plane with authored TANGENTs and an embedded normal map
  two-scales.glb            two instances of one mesh at scale 1.0 and 0.1

Output is byte-for-byte deterministic: no timestamps, no version counters, JSON keys emitted in a
fixed order. Run `python3 scripts/make-synthetic-assets.py` after changing anything here and commit
the regenerated files.

Usage: python3 scripts/make-synthetic-assets.py [--check]

  --check   regenerate in memory and fail if the committed files differ (CI guard).
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import struct
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT_DIR = ROOT / "app" / "src" / "main" / "assets" / "samples" / "m2"


# ---------------------------------------------------------------------------- geometry


class Mesh:
    """Accumulates float and index data, then reports glTF accessors for it."""

    def __init__(self) -> None:
        self.float_bytes = bytearray()
        self.index_bytes = bytearray()
        self.accessors: list[dict] = []
        self.views: list[dict] = []
        self.attributes: dict[str, int] = {}
        self.indices = -1

    def add_floats(self, values: list[float], comps: int, kind: str, semantic: str | None = None) -> int:
        blob = struct.pack(f"<{len(values)}f", *values)
        offset = len(self.float_bytes)
        self.float_bytes += blob
        while len(self.float_bytes) % 4:
            self.float_bytes.append(0)
        self.views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(blob), "target": 34962})
        types = {1: "SCALAR", 2: "VEC2", 3: "VEC3", 4: "VEC4"}
        accessor = {
            "bufferView": len(self.views) - 1,
            "componentType": 5126,
            "count": len(values) // comps,
            "type": types[comps],
        }
        if kind == "positions":
            xs = values[0::3]
            ys = values[1::3]
            zs = values[2::3]
            accessor["min"] = [min(xs), min(ys), min(zs)]
            accessor["max"] = [max(xs), max(ys), max(zs)]
        self.accessors.append(accessor)
        index = len(self.accessors) - 1
        if semantic is not None:
            self.attributes[semantic] = index
        return index

    def add_indices(self, values: list[int]) -> int:
        blob = struct.pack(f"<{len(values)}I", *values)
        offset = len(self.index_bytes)
        self.index_bytes += blob
        while len(self.index_bytes) % 4:
            self.index_bytes.append(0)
        # Buffer view offsets are patched when the two blobs are concatenated.
        self.views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(blob), "target": 34963})
        self.accessors.append(
            {"bufferView": len(self.views) - 1, "componentType": 5125, "count": len(values), "type": "SCALAR"}
        )
        self.indices = len(self.accessors) - 1
        return self.indices

    def finish(self) -> tuple[bytes, list[dict], list[dict], dict]:
        """Returns (binary blob, bufferViews, accessors, attributes)."""
        base = len(self.float_bytes)
        blob = bytes(self.float_bytes) + bytes(self.index_bytes)
        views = [dict(v) for v in self.views]
        for view in views:
            if view["target"] == 34963:
                view["byteOffset"] += base
        return blob, views, self.accessors, dict(self.attributes)


def cube_mesh(size: float = 1.0) -> Mesh:
    mesh = Mesh()
    h = size * 0.5
    faces = [
        ((0, 0, 1), [( -h, -h, h), (h, -h, h), (h, h, h), (-h, h, h)]),
        ((0, 0, -1), [(h, -h, -h), (-h, -h, -h), (-h, h, -h), (h, h, -h)]),
        ((1, 0, 0), [(h, -h, h), (h, -h, -h), (h, h, -h), (h, h, h)]),
        ((-1, 0, 0), [(-h, -h, -h), (-h, -h, h), (-h, h, h), (-h, h, -h)]),
        ((0, 1, 0), [(-h, h, h), (h, h, h), (h, h, -h), (-h, h, -h)]),
        ((0, -1, 0), [(-h, -h, -h), (h, -h, -h), (h, -h, h), (-h, -h, h)]),
    ]
    positions: list[float] = []
    normals: list[float] = []
    uvs: list[float] = []
    tangents: list[float] = []
    indices: list[int] = []
    for normal, corners in faces:
        base = len(positions) // 3
        for corner in corners:
            positions.extend(corner)
            normals.extend(normal)
        uvs.extend([0.0, 1.0, 1.0, 1.0, 1.0, 0.0, 0.0, 0.0])
        # Tangent along +X projected on the face plane, handedness +1.
        tangent = (1.0, 0.0, 0.0) if abs(normal[1]) < 0.9 else (1.0, 0.0, 0.0)
        for _ in range(4):
            tangents.extend([tangent[0], tangent[1], tangent[2], 1.0])
        indices.extend([base, base + 1, base + 2, base, base + 2, base + 3])
    mesh.add_floats(positions, 3, "positions", "POSITION")
    mesh.add_floats(normals, 3, "normals", "NORMAL")
    mesh.add_floats(uvs, 2, "uvs", "TEXCOORD_0")
    mesh.add_floats(tangents, 4, "tangents", "TANGENT")
    mesh.add_indices(indices)
    return mesh


def plane_mesh(size: float = 1.0, subdivisions: int = 1) -> Mesh:
    mesh = Mesh()
    h = size * 0.5
    step = size / subdivisions
    positions: list[float] = []
    normals: list[float] = []
    uvs: list[float] = []
    tangents: list[float] = []
    indices: list[int] = []
    for row in range(subdivisions + 1):
        for col in range(subdivisions + 1):
            x = -h + col * step
            z = -h + row * step
            positions.extend([x, 0.0, z])
            normals.extend([0.0, 1.0, 0.0])
            uvs.extend([col / subdivisions, row / subdivisions])
            tangents.extend([1.0, 0.0, 0.0, 1.0])
    for row in range(subdivisions):
        for col in range(subdivisions):
            a = row * (subdivisions + 1) + col
            b = a + 1
            c = a + (subdivisions + 1)
            d = c + 1
            indices.extend([a, c, b, b, c, d])
    mesh.add_floats(positions, 3, "positions", "POSITION")
    mesh.add_floats(normals, 3, "normals", "NORMAL")
    mesh.add_floats(uvs, 2, "uvs", "TEXCOORD_0")
    mesh.add_floats(tangents, 4, "tangents", "TANGENT")
    mesh.add_indices(indices)
    return mesh


# ---------------------------------------------------------------------------- images


def png(width: int, height: int, pixel) -> bytes:
    """Encodes an 8-bit RGB PNG. pixel(x, y) -> (r, g, b) in 0..255."""
    raw = bytearray()
    for y in range(height):
        raw.append(0)  # filter type 0 for every scanline
        for x in range(width):
            raw.extend(pixel(x, y))

    def chunk(tag: bytes, payload: bytes) -> bytes:
        return (
            struct.pack(">I", len(payload))
            + tag
            + payload
            + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)
        )

    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", header)
        + chunk(b"IDAT", zlib.compress(bytes(raw), 9))
        + chunk(b"IEND", b"")
    )


def base_color_png() -> bytes:
    def pixel(x: int, y: int):
        checker = ((x // 8) + (y // 8)) % 2 == 0
        return (214, 178, 122) if checker else (150, 120, 84)

    return png(64, 64, pixel)


def metallic_roughness_png() -> bytes:
    """Left half: metallic 1.0 / roughness 0.15. Right half: dielectric / roughness 0.9."""

    def pixel(x: int, y: int):
        del y
        if x < 32:
            return (0, int(0.15 * 255), 255)
        return (0, int(0.9 * 255), 0)

    return png(64, 64, pixel)


def normal_map_png() -> bytes:
    """A gently tilted normal map: +X tilt on the left half, -X tilt on the right half."""

    def pixel(x: int, y: int):
        del y
        tilt = 0.55 if x < 32 else -0.55
        nx = tilt
        ny = 0.0
        nz = math.sqrt(max(0.0, 1.0 - nx * nx - ny * ny))
        normal = (nx * 0.5 + 0.5, ny * 0.5 + 0.5, nz * 0.5 + 0.5)
        return tuple(int(round(c * 255)) for c in normal)

    return png(64, 64, pixel)


# ---------------------------------------------------------------------------- GLB assembly


def glb(doc: dict, blob: bytes) -> bytes:
    json_chunk = json.dumps(doc, separators=(",", ":")).encode("utf-8")
    while len(json_chunk) % 4:
        json_chunk += b" "
    binary = blob + b"\x00" * ((4 - len(blob) % 4) % 4)
    total = 12 + 8 + len(json_chunk) + 8 + len(binary)
    out = bytearray()
    out += struct.pack("<III", 0x46546C67, 2, total)
    out += struct.pack("<II", len(json_chunk), 0x4E4F534A) + json_chunk
    out += struct.pack("<II", len(binary), 0x004E4942) + binary
    return bytes(out)


def document(nodes: list[dict], meshes: list[dict], materials: list[dict], images: list[dict],
             views: list[dict], accessors: list[dict], blob_length: int) -> dict:
    return {
        "asset": {"version": "2.0", "generator": "burhan make-synthetic-assets.py"},
        "scene": 0,
        "scenes": [{"nodes": [node["index"] for node in nodes if node.get("root", True)]}],
        "nodes": [{k: v for k, v in node.items() if k not in ("index", "root")} for node in nodes],
        "meshes": meshes,
        "materials": materials,
        "images": images,
        "samplers": [{"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 10497}],
        "textures": [{"sampler": 0, "source": i} for i in range(len(images))],
        "accessors": accessors,
        "bufferViews": views,
        "buffers": [{"byteLength": blob_length}],
    }


def simple_scene(mesh_name: str, mesh: Mesh, material: dict, nodes: list[dict]) -> bytes:
    blob, views, accessors, attributes = mesh.finish()
    primitives = [{"attributes": attributes, "indices": mesh.indices, "material": 0}]
    doc = document(
        nodes,
        [{"name": mesh_name, "primitives": primitives}],
        [material],
        [],
        views,
        accessors,
        len(blob),
    )
    return glb(doc, blob)


def build_all() -> dict[str, bytes]:
    assets: dict[str, bytes] = {}

    grey = {"name": "GreyDielectric", "pbrMetallicRoughness": {"baseColorFactor": [0.62, 0.62, 0.62, 1.0],
                                                               "metallicFactor": 0.0, "roughnessFactor": 0.55}}

    assets["unit-cube.glb"] = simple_scene(
        "UnitCube", cube_mesh(1.0), grey, [{"index": 0, "name": "UnitCube", "mesh": 0}]
    )

    assets["group-scaled-cm-cube.glb"] = simple_scene(
        "CentimetreCube",
        cube_mesh(1.0),
        grey,
        [
            {"index": 0, "name": "UnitConversion_cm", "scale": [0.01, 0.01, 0.01], "children": [1]},
            {"index": 1, "name": "CubeMesh", "mesh": 0, "root": False},
        ],
    )

    assets["metal-smooth.glb"] = simple_scene(
        "SmoothMetal",
        cube_mesh(1.0),
        {"name": "Gold", "pbrMetallicRoughness": {"baseColorFactor": [0.944, 0.776, 0.373, 1.0],
                                                  "metallicFactor": 1.0, "roughnessFactor": 0.15}},
        [{"index": 0, "name": "SmoothMetal", "mesh": 0}],
    )

    assets["dielectric-rough.glb"] = simple_scene(
        "RoughDielectric",
        cube_mesh(1.0),
        {"name": "RoughPlastic", "pbrMetallicRoughness": {"baseColorFactor": [0.85, 0.85, 0.85, 1.0],
                                                          "metallicFactor": 0.0, "roughnessFactor": 0.9}},
        [{"index": 0, "name": "RoughDielectric", "mesh": 0}],
    )

    # --- metallic/roughness + base colour textures, embedded in the binary chunk -------------
    mesh = cube_mesh(1.0)
    blob, views, accessors, attributes = mesh.finish()
    images = [
        {"name": "BaseColor", "mimeType": "image/png"},
        {"name": "MetallicRoughness", "mimeType": "image/png"},
    ]
    extra_views: list[dict] = []
    extra_accessors: list[dict] = []
    payload = bytearray(blob)
    for image, data in zip(images, [base_color_png(), metallic_roughness_png()]):
        while len(payload) % 4:
            payload.append(0)
        offset = len(payload)
        payload += data
        extra_views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(data)})
        image["bufferView"] = len(views) + len(extra_views) - 1
    material = {
        "name": "TexturedMR",
        "pbrMetallicRoughness": {
            "baseColorFactor": [1.0, 1.0, 1.0, 1.0],
            "baseColorTexture": {"index": 0},
            "metallicFactor": 1.0,
            "roughnessFactor": 1.0,
            "metallicRoughnessTexture": {"index": 1},
        },
    }
    doc = document(
        [{"index": 0, "name": "TexturedCube", "mesh": 0}],
        [{"name": "TexturedCube", "primitives": [{"attributes": attributes, "indices": mesh.indices,
                                                  "material": 0}]}],
        [material],
        images,
        list(views) + extra_views,
        accessors,
        len(payload),
    )
    assets["mr-textured.glb"] = glb(doc, bytes(payload))

    # --- normal mapped plane -----------------------------------------------------------------
    mesh = plane_mesh(2.0, 2)
    blob, views, accessors, attributes = mesh.finish()
    normal_png = normal_map_png()
    payload = bytearray(blob)
    while len(payload) % 4:
        payload.append(0)
    image_offset = len(payload)
    payload += normal_png
    image_views = [{"buffer": 0, "byteOffset": image_offset, "byteLength": len(normal_png)}]
    material = {
        "name": "NormalMappedSlate",
        "pbrMetallicRoughness": {
            "baseColorFactor": [0.45, 0.47, 0.5, 1.0],
            "metallicFactor": 0.0,
            "roughnessFactor": 0.45,
            "baseColorTexture": {"index": 0},
        },
        "normalTexture": {"index": 0, "scale": 1.0},
    }
    doc = document(
        [{"index": 0, "name": "NormalMappedPlane", "mesh": 0}],
        [{"name": "NormalMappedPlane", "primitives": [{"attributes": attributes, "indices": mesh.indices,
                                                       "material": 0}]}],
        [material],
        [{"name": "NormalMap", "mimeType": "image/png", "bufferView": len(views)}],
        list(views) + image_views,
        accessors,
        len(payload),
    )
    assets["normal-mapped.glb"] = glb(doc, bytes(payload))

    # --- two instances of one mesh at different scales ---------------------------------------
    assets["two-scales.glb"] = simple_scene(
        "TwoScales",
        cube_mesh(1.0),
        grey,
        [
            {"index": 0, "name": "Large", "mesh": 0, "translation": [-1.2, 0.0, 0.0]},
            {"index": 1, "name": "Small", "mesh": 0, "scale": [0.1, 0.1, 0.1], "translation": [1.2, 0.0, 0.0]},
        ],
    )

    return assets


# ---------------------------------------------------------------------------- entry point


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="verify committed files are up to date")
    args = parser.parse_args()

    assets = build_all()
    if args.check:
        failures = 0
        for name, data in sorted(assets.items()):
            path = OUT_DIR / name
            if not path.exists():
                print(f"missing  {path.relative_to(ROOT)}")
                failures += 1
                continue
            if path.read_bytes() != data:
                print(f"stale    {path.relative_to(ROOT)}")
                failures += 1
        if failures:
            print(f"{failures} sample asset(s) out of date: run python3 scripts/make-synthetic-assets.py")
            return 1
        print(f"all {len(assets)} sample assets match the generator")
        return 0

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    for name, data in sorted(assets.items()):
        (OUT_DIR / name).write_bytes(data)
        digest = hashlib.sha256(data).hexdigest()[:16]
        print(f"{len(data):7d} B  sha256:{digest}  {name}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
