#!/usr/bin/env python3
"""Writes the synthetic test assets of the Asset tests (deterministic, standard library only).

    python Melaphyre-Tests/Assets/Synthetic/generate.py

Outputs (committed together with this script):
    Images/   PNG (8-bit RGBA, RGB, grey, grey + alpha, 16-bit RGB, a truncated file, a 64x64
              gradient), TGA, BMP, Radiance HDR, a GIF (refused by the importer) and a non-image.
    glTF/     small .gltf files with embedded base64 buffers that cover accessor, topology,
              material, image and hierarchy features, plus malformed files that must fail cleanly.
    FBX/      ASCII FBX 7.4: a Z-up centimetre box, a skinned and animated bar, files with an
              infinite joint translation and a singular bind matrix, malformed files.
Run it again after editing; the tests depend on the exact values written here.
"""

from __future__ import annotations

import base64
import json
import math
import struct
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent
IMAGES = ROOT / "Images"
GLTF = ROOT / "glTF"


# --- Images ------------------------------------------------------------------------------------

def png_chunk(kind: bytes, data: bytes) -> bytes:
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)


def png(width: int, height: int, color_type: int, bit_depth: int, rows: list[bytes]) -> bytes:
    raw = b"".join(b"\x00" + row for row in rows)
    header = struct.pack(">IIBBBBB", width, height, bit_depth, color_type, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + png_chunk(b"IHDR", header) + png_chunk(b"IDAT", zlib.compress(raw, 9)) + png_chunk(b"IEND", b"")


def write_images() -> None:
    IMAGES.mkdir(parents=True, exist_ok=True)
    # 4x2 RGBA: row 0 red, green, blue, white; row 1 grey 128 with alpha 0, 64, 128, 255.
    rgba = [bytes([255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255]),
            bytes([128, 128, 128, 0, 128, 128, 128, 64, 128, 128, 128, 128, 128, 128, 128, 255])]
    rgba_png = png(4, 2, 6, 8, rgba)
    (IMAGES / "rgba8.png").write_bytes(rgba_png)
    (IMAGES / "truncated.png").write_bytes(rgba_png[: len(rgba_png) // 2])
    # 3x3 RGB (odd size), pixel (x, y) = (10x, 10y, 100).
    (IMAGES / "rgb8.png").write_bytes(png(3, 3, 2, 8, [bytes(v for x in range(3) for v in (10 * x, 10 * y, 100)) for y in range(3)]))
    # 2x2 grey: 0, 64 / 128, 255.
    (IMAGES / "grey.png").write_bytes(png(2, 2, 0, 8, [bytes([0, 64]), bytes([128, 255])]))
    # 2x1 grey + alpha: (200, 255), (50, 100).
    (IMAGES / "grey_alpha.png").write_bytes(png(2, 1, 4, 8, [bytes([200, 255, 50, 100])]))
    # 2x2 16-bit RGB: (0, 32768, 65535), (1000, 2000, 3000) / (65535, 65535, 65535), (0, 0, 0).
    pixels16 = [[(0, 32768, 65535), (1000, 2000, 3000)], [(65535, 65535, 65535), (0, 0, 0)]]
    (IMAGES / "rgb16.png").write_bytes(png(2, 2, 2, 16, [b"".join(struct.pack(">HHH", *p) for p in row) for row in pixels16]))
    # 64x64 RGBA gradient for MaxSize downsampling: R = 4x, G = 4y, B = 0, A = 255.
    (IMAGES / "gradient64.png").write_bytes(png(64, 64, 6, 8, [bytes(v for x in range(64) for v in (4 * x, 4 * y, 0, 255)) for y in range(64)]))

    # TGA: 2x2 uncompressed 24-bit BGR, top-left origin (descriptor bit 5).
    # Top row: red, green; bottom row: blue, white.
    tga_header = struct.pack("<BBBHHBHHHHBB", 0, 0, 2, 0, 0, 0, 0, 0, 2, 2, 24, 0x20)
    tga_pixels = bytes([0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255])
    (IMAGES / "image.tga").write_bytes(tga_header + tga_pixels)

    # BMP: 2x2 24-bit, bottom-up rows padded to 4 bytes. Same picture as the TGA.
    bottom = bytes([255, 0, 0, 255, 255, 255]) + b"\x00\x00"  # blue, white (BGR)
    top = bytes([0, 0, 255, 0, 255, 0]) + b"\x00\x00"         # red, green (BGR)
    pixel_data = bottom + top
    info = struct.pack("<IiiHHIIiiII", 40, 2, 2, 1, 24, 0, len(pixel_data), 2835, 2835, 0, 0)
    file_header = struct.pack("<2sIHHI", b"BM", 14 + len(info) + len(pixel_data), 0, 0, 14 + len(info))
    (IMAGES / "image.bmp").write_bytes(file_header + info + pixel_data)

    # Radiance HDR, 8x2 flat RGBE scanlines. Pixel 0 = (1, 0.5, 0.25); pixel 1 = 2^119 (beyond the
    # half-float range, clamped by the importer); the rest 0.
    def rgbe(r: float, g: float, b: float) -> bytes:
        v = max(r, g, b)
        if v < 1e-32:
            return bytes(4)
        mantissa, exponent = math.frexp(v)
        scale = mantissa * 256.0 / v
        return bytes([int(r * scale), int(g * scale), int(b * scale), exponent + 128])
    row0 = rgbe(1.0, 0.5, 0.25) + bytes([128, 128, 128, 255]) + bytes(4 * 6)
    row1 = bytes(4 * 8)
    (IMAGES / "sky.hdr").write_bytes(b"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 8\n" + row0 + row1)

    # A 1x1 GIF (stb_image reads it, the importer refuses it) and a text file named .png.
    gif = (b"GIF89a" + struct.pack("<HHBBB", 1, 1, 0x80, 0, 0) + bytes([0, 0, 0, 255, 255, 255]) +
           b"\x2c" + struct.pack("<HHHHB", 0, 0, 1, 1, 0) + b"\x02\x02\x44\x01\x00\x3b")
    (IMAGES / "image.gif").write_bytes(gif)
    (IMAGES / "not_an_image.png").write_bytes(b"This is not a PNG file.\n")


# --- glTF --------------------------------------------------------------------------------------

FLOAT, UBYTE, USHORT, UINT, BYTE, SHORT = 5126, 5121, 5123, 5125, 5120, 5122
FORMATS = {FLOAT: "f", UBYTE: "B", USHORT: "H", UINT: "I", BYTE: "b", SHORT: "h"}


class Builder:
    """Collects buffer views and accessors into one embedded buffer."""

    def __init__(self) -> None:
        self.data = bytearray()
        self.views: list[dict] = []
        self.accessors: list[dict] = []

    def view(self, payload: bytes, stride: int | None = None, align: int = 4) -> int:
        while len(self.data) % align:
            self.data.append(0)
        view = {"buffer": 0, "byteOffset": len(self.data), "byteLength": len(payload)}
        if stride:
            view["byteStride"] = stride
        self.data.extend(payload)
        self.views.append(view)
        return len(self.views) - 1

    def accessor(self, values: list, component: int, kind: str, normalized: bool = False, view: int | None = None,
                 offset: int = 0, count: int | None = None, minmax: bool = False, sparse: dict | None = None) -> int:
        components = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[kind]
        if view is None and values:
            view = self.view(struct.pack("<" + FORMATS[component] * len(values), *values))
        accessor = {"componentType": component, "type": kind, "count": count if count is not None else len(values) // components}
        if view is not None:
            accessor["bufferView"] = view
        if offset:
            accessor["byteOffset"] = offset
        if normalized:
            accessor["normalized"] = True
        if minmax and values:
            accessor["min"] = [min(values[i::components]) for i in range(components)]
            accessor["max"] = [max(values[i::components]) for i in range(components)]
        if sparse:
            accessor["sparse"] = sparse
        self.accessors.append(accessor)
        return len(self.accessors) - 1

    def document(self, **parts) -> dict:
        document = {"asset": {"version": "2.0", "generator": "Melaphyre test generator"}}
        document.update(parts)
        if self.data:
            document["buffers"] = [{"byteLength": len(self.data),
                                    "uri": "data:application/octet-stream;base64," + base64.b64encode(bytes(self.data)).decode()}]
            document["bufferViews"] = self.views
            document["accessors"] = self.accessors
        return document


def write_json(name: str, document: dict) -> None:
    (GLTF / name).write_text(json.dumps(document, indent=1, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")


QUAD_POSITIONS = [-0.5, -0.5, 0, 0.5, -0.5, 0, 0.5, 0.5, 0, -0.5, 0.5, 0]
QUAD_NORMALS = [0, 0, 1] * 4
QUAD_UVS = [0, 1, 1, 1, 1, 0, 0, 0]
QUAD_INDICES = [0, 1, 2, 0, 2, 3]


def single_mesh(builder: Builder, primitives: list[dict], name: str = "Quad", **extra) -> dict:
    return builder.document(scene=0, scenes=[{"nodes": [0]}], nodes=[{"mesh": 0, "name": "Node"}],
                            meshes=[{"name": name, "primitives": primitives}], **extra)


def write_gltf() -> None:
    GLTF.mkdir(parents=True, exist_ok=True)
    tiny_png = png(2, 2, 6, 8, [bytes([255, 0, 0, 255, 0, 255, 0, 255]), bytes([0, 0, 255, 255, 255, 255, 255, 255])])
    tiny_png_uri = "data:image/png;base64," + base64.b64encode(tiny_png).decode()

    # u8 indices, float attributes, JSON-escaped mesh name.
    b = Builder()
    attributes = {"POSITION": b.accessor(QUAD_POSITIONS, FLOAT, "VEC3", minmax=True), "NORMAL": b.accessor(QUAD_NORMALS, FLOAT, "VEC3"),
                  "TEXCOORD_0": b.accessor(QUAD_UVS, FLOAT, "VEC2")}
    write_json("indices_u8.gltf", single_mesh(b, [{"attributes": attributes, "indices": b.accessor(QUAD_INDICES, UBYTE, "SCALAR")}], name="Café Quad"))

    # KHR_mesh_quantization: SHORT positions, BYTE normalized normals (-128 clamps to -1),
    # UNSIGNED_SHORT normalized UVs, u16 indices.
    b = Builder()
    attributes = {"POSITION": b.accessor([-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, 1, 0], SHORT, "VEC3", minmax=True),
                  "NORMAL": b.accessor([0, 0, -128, 0, 0, -128, 0, 0, -128, 0, 0, -128], BYTE, "VEC3", normalized=True),
                  "TEXCOORD_0": b.accessor([0, 65535, 65535, 65535, 65535, 0, 0, 0], USHORT, "VEC2", normalized=True)}
    write_json("quantized.gltf", single_mesh(b, [{"attributes": attributes, "indices": b.accessor([0, 2, 1, 0, 3, 2], USHORT, "SCALAR")}],
                                             extensionsUsed=["KHR_mesh_quantization"], extensionsRequired=["KHR_mesh_quantization"]))

    # Sparse POSITION over an interleaved base view (position + normal, stride 24); two values
    # replaced: vertex 1 -> (10, 11, 12), vertex 3 -> (13, 14, 15). cgltf 1.15 would read the second
    # sparse value with the base stride.
    b = Builder()
    interleaved = []
    for i in range(4):
        interleaved += QUAD_POSITIONS[i * 3:i * 3 + 3] + QUAD_NORMALS[i * 3:i * 3 + 3]
    base_view = b.view(struct.pack("<24f", *interleaved), stride=24)
    sparse = {"count": 2, "indices": {"bufferView": b.view(struct.pack("<2H", 1, 3)), "componentType": USHORT},
              "values": {"bufferView": b.view(struct.pack("<6f", 10, 11, 12, 13, 14, 15))}}
    position = b.accessor([], FLOAT, "VEC3", view=base_view, count=4, sparse=sparse)
    normal = b.accessor([], FLOAT, "VEC3", view=base_view, offset=12, count=4)
    b.accessors[position].update({"min": [-0.5, -0.5, 0], "max": [13, 14, 15]})
    write_json("sparse_interleaved.gltf", single_mesh(b, [{"attributes": {"POSITION": position, "NORMAL": normal},
                                                           "indices": b.accessor(QUAD_INDICES, UBYTE, "SCALAR")}]))

    # Sparse without a base view: zeros except vertex 1 = (1, 0, 0) and vertex 2 = (0, 2, 0).
    b = Builder()
    sparse = {"count": 2, "indices": {"bufferView": b.view(struct.pack("<2I", 1, 2)), "componentType": UINT},
              "values": {"bufferView": b.view(struct.pack("<6f", 1, 0, 0, 0, 2, 0))}}
    position = b.accessor([], FLOAT, "VEC3", count=3, sparse=sparse)
    b.accessors[position].update({"min": [0, 0, 0], "max": [1, 2, 0]})
    write_json("sparse_no_base.gltf", single_mesh(b, [{"attributes": {"POSITION": position}}]))

    # Sparse indices out of order: the primitive fails, the mesh has an empty submesh plus a good one.
    b = Builder()
    sparse = {"count": 2, "indices": {"bufferView": b.view(struct.pack("<2B", 2, 1)), "componentType": UBYTE},
              "values": {"bufferView": b.view(struct.pack("<6f", 1, 2, 3, 4, 5, 6))}}
    bad = b.accessor(QUAD_POSITIONS[:9], FLOAT, "VEC3", minmax=True, sparse=sparse)
    good = b.accessor(QUAD_POSITIONS[:9], FLOAT, "VEC3", minmax=True)
    write_json("sparse_unsorted.gltf", single_mesh(b, [{"attributes": {"POSITION": bad}}, {"attributes": {"POSITION": good}}]))

    # Topologies: strip (5 vertices -> 3 triangles), fan (5 -> 3), points and lines (skipped).
    b = Builder()
    five = [0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 1, 0, 0, 2, 0]
    fan = [0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, -1, 1, 0]
    strip_position = b.accessor(five, FLOAT, "VEC3", minmax=True)
    fan_position = b.accessor(fan, FLOAT, "VEC3", minmax=True)
    write_json("topology.gltf", single_mesh(b, [{"attributes": {"POSITION": strip_position}, "mode": 5},
                                                {"attributes": {"POSITION": fan_position}, "mode": 6},
                                                {"attributes": {"POSITION": strip_position}, "mode": 0},
                                                {"attributes": {"POSITION": strip_position}, "mode": 1}]))

    # Two UV sets: occlusion samples TEXCOORD_1, the normal map's KHR_texture_transform overrides its
    # texCoord to 1 (tangents then come from UV1). The texture is an embedded data-URI PNG.
    b = Builder()
    attributes = {"POSITION": b.accessor(QUAD_POSITIONS, FLOAT, "VEC3", minmax=True), "NORMAL": b.accessor(QUAD_NORMALS, FLOAT, "VEC3"),
                  "TEXCOORD_0": b.accessor(QUAD_UVS, FLOAT, "VEC2"),
                  "TEXCOORD_1": b.accessor([1, 1, 0, 1, 0, 0, 1, 0], FLOAT, "VEC2")}
    material = {"name": "TwoSets", "occlusionTexture": {"index": 0, "texCoord": 1, "strength": 0.5},
                "normalTexture": {"index": 0, "scale": 2, "extensions": {"KHR_texture_transform": {"texCoord": 1}}}}
    write_json("texcoord1.gltf", single_mesh(b, [{"attributes": attributes, "indices": b.accessor(QUAD_INDICES, UBYTE, "SCALAR"), "material": 0}],
                                             materials=[material], textures=[{"source": 0}], images=[{"uri": tiny_png_uri}],
                                             extensionsUsed=["KHR_texture_transform"]))

    # Image sources: percent-encoded and JSON-escaped relative URIs, a missing file, an escape attempt,
    # a URI scheme.
    (GLTF / "my image.png").write_bytes(tiny_png)
    (GLTF / "sub").mkdir(exist_ok=True)
    (GLTF / "sub" / "escaped.png").write_bytes(tiny_png)
    b = Builder()
    document = b.document(images=[{"uri": "my%20image.png"}, {"uri": "sub/escaped.png"}, {"uri": "missing.png"},
                                  {"uri": "../outside.png"}, {"uri": "http://example.com/x.png"}],
                          textures=[{"source": i} for i in range(5)])
    text = json.dumps(document, indent=1) + "\n"
    (GLTF / "image_uris.gltf").write_text(text.replace("sub/escaped.png", "sub\\/escaped.png"), encoding="utf-8", newline="\n")

    # A required extension the engine does not support.
    b = Builder()
    write_json("draco_required.gltf", single_mesh(b, [{"attributes": {"POSITION": b.accessor(QUAD_POSITIONS, FLOAT, "VEC3", minmax=True)}}],
                                                  extensionsUsed=["KHR_draco_mesh_compression"], extensionsRequired=["KHR_draco_mesh_compression"]))

    # Hierarchy: a matrix node (translation (1, 2, 3), rotation 90 degrees about Y, scale 2) with a TRS
    # child holding the mesh, a perspective camera, a spot light, and a node outside the scene.
    b = Builder()
    mesh = {"name": "Quad", "primitives": [{"attributes": {"POSITION": b.accessor(QUAD_POSITIONS, FLOAT, "VEC3", minmax=True)}, "material": 0}]}
    matrix = [0, 0, -2, 0, 0, 2, 0, 0, 2, 0, 0, 0, 1, 2, 3, 1]
    nodes = [{"name": "Root", "matrix": matrix, "children": [1, 2, 3]},
             {"name": "Child", "translation": [0, 1, 0], "rotation": [0, 0, 0.7071068, 0.7071068], "scale": [1, 1, -1], "mesh": 0},
             {"name": "Camera", "camera": 0},
             {"name": "Light", "extensions": {"KHR_lights_punctual": {"light": 0}}},
             {"name": "Unused", "mesh": 0}]
    document = b.document(scene=0, scenes=[{"nodes": [0]}], nodes=nodes, meshes=[mesh], materials=[{"name": "Red", "pbrMetallicRoughness": {"baseColorFactor": [1, 0, 0, 1]}}],
                          cameras=[{"type": "perspective", "perspective": {"yfov": 0.7853982, "znear": 0.05, "zfar": 500, "aspectRatio": 1.5}}],
                          extensionsUsed=["KHR_lights_punctual"],
                          extensions={"KHR_lights_punctual": {"lights": [{"type": "spot", "color": [1, 0.5, 0], "intensity": 100, "range": 0,
                                                                          "spot": {"innerConeAngle": 0.2, "outerConeAngle": 0.6}}]}})
    write_json("hierarchy.gltf", document)

    # Two material slots: one mesh "Panel" of two quads facing +Z with a gap between them, the left one
    # (x from -1 to -0.05) drawn with "Left" (red), the right one (x from 0.05 to 1) with "Right" (blue).
    b = Builder()
    primitives = []
    for slot, x in enumerate((-1.0, 0.05)):
        positions = [x, -0.5, 0, x + 0.95, -0.5, 0, x + 0.95, 0.5, 0, x, 0.5, 0]
        primitives.append({"attributes": {"POSITION": b.accessor(positions, FLOAT, "VEC3", minmax=True), "NORMAL": b.accessor(QUAD_NORMALS, FLOAT, "VEC3")},
                           "indices": b.accessor(QUAD_INDICES, UBYTE, "SCALAR"), "material": slot})
    materials = [{"name": "Left", "pbrMetallicRoughness": {"baseColorFactor": [1, 0, 0, 1]}},
                 {"name": "Right", "pbrMetallicRoughness": {"baseColorFactor": [0, 0, 1, 1]}}]
    write_json("two_materials.gltf", b.document(scene=0, scenes=[{"nodes": [0]}], nodes=[{"mesh": 0, "name": "Panel"}],
                                                meshes=[{"name": "Panel", "primitives": primitives}], materials=materials))

    # Indexed without normals: flat normals (two triangles folded at 90 degrees share an edge).
    b = Builder()
    positions = [0, 0, 0, 1, 0, 0, 0, 0, -1, 0, 1, 0]
    write_json("no_normals.gltf", single_mesh(b, [{"attributes": {"POSITION": b.accessor(positions, FLOAT, "VEC3", minmax=True)},
                                                   "indices": b.accessor([0, 1, 2, 0, 3, 1], UBYTE, "SCALAR")}]))

    # Materials: defaults without pbrMetallicRoughness; factors (linear 0.5 -> sRGB 0.7353569);
    # emissive strength; mask; double-sided; unlit; the KHR_texture_transform README example.
    b = Builder()
    materials = [
        {"name": "Defaults"},
        {"name": "Factors", "pbrMetallicRoughness": {"baseColorFactor": [0.5, 0.5, 0.5, 0.25], "metallicFactor": 0.25, "roughnessFactor": 0.75},
         "emissiveFactor": [1, 0.5, 0], "alphaMode": "MASK", "alphaCutoff": 0.3, "doubleSided": True,
         "extensions": {"KHR_materials_emissive_strength": {"emissiveStrength": 5}}},
        {"name": "Transformed", "pbrMetallicRoughness": {"baseColorTexture": {"index": 0, "extensions": {"KHR_texture_transform": {"offset": [0, 1], "rotation": 1.5707963, "scale": [0.5, 0.5]}}}},
         "extensions": {"KHR_materials_unlit": {}}},
        {"name": "Blend", "alphaMode": "BLEND", "normalTexture": {"index": 0}, "emissiveTexture": {"index": 0}},
    ]
    write_json("materials.gltf", b.document(materials=materials, textures=[{"source": 0, "sampler": 0}], images=[{"uri": tiny_png_uri}],
                                            samplers=[{"magFilter": 9728, "minFilter": 9729, "wrapS": 33071, "wrapT": 33648}],
                                            extensionsUsed=["KHR_texture_transform", "KHR_materials_emissive_strength", "KHR_materials_unlit"]))

    write_skinned_gltf()

    # Malformed files.
    (GLTF / "invalid_json.gltf").write_text('{"asset": {"version": "2.0"}, "meshes": [ \n', encoding="utf-8", newline="\n")
    (GLTF / "bad_magic.glb").write_bytes(b"glTX" + struct.pack("<II", 2, 20) + bytes(8))
    (GLTF / "truncated.glb").write_bytes(b"glTF" + struct.pack("<II", 2, 1000) + struct.pack("<I", 100) + b"JSON" + b'{"asset":')
    b = Builder()
    accessor = b.accessor(QUAD_POSITIONS, FLOAT, "VEC3", minmax=True)
    b.accessors[accessor]["count"] = 100  # beyond its buffer view
    write_json("accessor_out_of_bounds.gltf", single_mesh(b, [{"attributes": {"POSITION": accessor}}]))
    b = Builder()
    write_json("index_out_of_range.gltf", single_mesh(b, [{"attributes": {"POSITION": b.accessor(QUAD_POSITIONS[:9], FLOAT, "VEC3", minmax=True)},
                                                           "indices": b.accessor([0, 1, 99], UBYTE, "SCALAR")}]))
    b = Builder()
    write_json("node_cycle.gltf", b.document(nodes=[{"children": [1]}, {"children": [0]}]))
    b = Builder()
    huge = b.accessor([], FLOAT, "VEC3", count=1 << 40)
    b.accessors[huge].update({"min": [0, 0, 0], "max": [0, 0, 0]})
    b.view(bytes(4))
    write_json("huge_count.gltf", single_mesh(b, [{"attributes": {"POSITION": huge}}]))
    b = Builder()
    misaligned_view = b.view(bytes(2) + struct.pack("<9f", *QUAD_POSITIONS[:9]))
    write_json("misaligned.gltf", single_mesh(b, [{"attributes": {"POSITION": b.accessor([], FLOAT, "VEC3", view=misaligned_view, offset=2, count=3)}}]))
    write_json("missing_buffer.gltf", {"asset": {"version": "2.0"}, "buffers": [{"byteLength": 36, "uri": "does_not_exist.bin"}]})

    # LOD levels by name (Unity's convention, Docs/Design/Instancing.md): node "Tree" has children Tree_LOD0 (a
    # unit quad), Tree_lod1 (lower case; a quad twice as large), Tree_LOD2 (a group whose child "Leaves" is the
    # large quad 3 m up) and "Label" (no level). The scene's roots Rock_LOD0 and Rock_LOD1 make the model's
    # root entity a group too; "Rock_LODx" is not a level.
    b = Builder()
    small = {"name": "Small", "primitives": [{"attributes": {"POSITION": b.accessor(QUAD_POSITIONS, FLOAT, "VEC3", minmax=True)},
                                              "indices": b.accessor(QUAD_INDICES, UBYTE, "SCALAR")}]}
    large = {"name": "Large", "primitives": [{"attributes": {"POSITION": b.accessor([2 * v for v in QUAD_POSITIONS], FLOAT, "VEC3", minmax=True)},
                                              "indices": b.accessor(QUAD_INDICES, UBYTE, "SCALAR")}]}
    nodes = [{"name": "Tree", "children": [1, 2, 3, 4]},
             {"name": "Tree_LOD0", "mesh": 0},
             {"name": "Tree_lod1", "mesh": 1},
             {"name": "Tree_LOD2", "children": [5]},
             {"name": "Label"},
             {"name": "Leaves", "mesh": 1, "translation": [0, 3, 0]},
             {"name": "Rock_LOD0", "mesh": 0, "translation": [5, 0, 0]},
             {"name": "Rock_LOD1", "mesh": 1, "translation": [5, 0, 0]},
             {"name": "Rock_LODx", "mesh": 0}]
    write_json("lod_levels.gltf", b.document(scene=0, scenes=[{"nodes": [0, 6, 7, 8]}], nodes=nodes, meshes=[small, large]))

    # Nested LOD groups: House_LOD0 holds the walls and a window that has levels of its own; House_LOD1 is one
    # quad. The house's level 0 lists the window (a nested group), not the window's levels.
    b = Builder()
    small = {"name": "Small", "primitives": [{"attributes": {"POSITION": b.accessor(QUAD_POSITIONS, FLOAT, "VEC3", minmax=True)},
                                              "indices": b.accessor(QUAD_INDICES, UBYTE, "SCALAR")}]}
    nodes = [{"name": "House", "children": [1, 5]},
             {"name": "House_LOD0", "children": [2, 3]},
             {"name": "Walls", "mesh": 0},
             {"name": "Window", "children": [4, 6], "translation": [0, 1, 0]},
             {"name": "Window_LOD0", "mesh": 0},
             {"name": "House_LOD1", "mesh": 0},
             {"name": "Window_LOD1", "mesh": 0}]
    write_json("nested_lod.gltf", b.document(scene=0, scenes=[{"nodes": [0]}], nodes=nodes, meshes=[small]))


# --- Skins and animations (Docs/Design/Animation.md) ---------------------------------------------

# A bar from y = 0 to y = 2 skinned to two joints: "Root" at the origin and "Tip" at (0, 1, 0). The
# bottom vertices follow Root, the middle ones both (50 %), the top ones Tip.
BAR_POSITIONS = [-0.1, 0, 0, 0.1, 0, 0, -0.1, 1, 0, 0.1, 1, 0, -0.1, 2, 0, 0.1, 2, 0]
BAR_NORMALS = [0, 0, 1] * 6
BAR_INDICES = [0, 1, 3, 0, 3, 2, 2, 3, 5, 2, 5, 4]
BAR_JOINTS = [0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0]
BAR_WEIGHTS = [1, 0, 0, 0, 1, 0, 0, 0, 0.5, 0.5, 0, 0, 0.5, 0.5, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0]
IDENTITY = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
TIP_INVERSE_BIND = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -1, 0, 1]
QUARTER_Z = [0, 0, 0.7071068, 0.7071068]  # 90 degrees about +Z


def mat4_accessor(b: Builder, values: list[float]) -> int:
    view = b.view(struct.pack("<" + "f" * len(values), *values))
    b.accessors.append({"componentType": FLOAT, "type": "MAT4", "count": len(values) // 16, "bufferView": view})
    return len(b.accessors) - 1


def bar_primitive(b: Builder, joints: list[int] | None = None, joint_type: int = UBYTE, weights: list[float] | None = None,
                  weight_type: int = FLOAT, extra: dict | None = None) -> dict:
    attributes = {"POSITION": b.accessor(BAR_POSITIONS, FLOAT, "VEC3", minmax=True), "NORMAL": b.accessor(BAR_NORMALS, FLOAT, "VEC3"),
                  "JOINTS_0": b.accessor(joints or BAR_JOINTS, joint_type, "VEC4"),
                  "WEIGHTS_0": b.accessor(weights or BAR_WEIGHTS, weight_type, "VEC4", normalized=weight_type != FLOAT)}
    if extra:
        attributes.update(extra)
    return {"attributes": attributes, "indices": b.accessor(BAR_INDICES, UBYTE, "SCALAR")}


def sampler(b: Builder, times: list[float], values: list[float], kind: str, interpolation: str = "LINEAR") -> dict:
    return {"input": b.accessor(times, FLOAT, "SCALAR", minmax=True), "output": b.accessor(values, FLOAT, kind), "interpolation": interpolation}


def animation(name: str, channels: list[tuple[int, str, dict]]) -> dict:
    return {"name": name, "samplers": [c[2] for c in channels],
            "channels": [{"sampler": i, "target": {"node": c[0], "path": c[1]}} for i, c in enumerate(channels)]}


def write_rig(name: str, b: Builder, primitive: dict, animations: list[dict], skin: dict | None = None) -> None:
    nodes = [{"name": "Rig", "children": [1, 3]},
             {"name": "Root", "children": [2]},
             {"name": "Tip", "translation": [0, 1, 0]},
             {"name": "Bar", "mesh": 0, "skin": 0}]
    if skin is None:
        skin = {"name": "BarSkin", "joints": [1, 2], "inverseBindMatrices": mat4_accessor(b, IDENTITY + TIP_INVERSE_BIND)}
    document = b.document(scene=0, scenes=[{"nodes": [0]}], nodes=nodes, meshes=[{"name": "Bar", "primitives": [primitive]}], skins=[skin])
    if animations:
        document["animations"] = animations
    write_json(name, document)


def write_skinned_gltf() -> None:
    # The reference rig with four clips:
    #   Bend:  Tip rotates 0 -> 90 degrees about Z (LINEAR, 1 s), Root moves 0 -> (0, 0, 2) (LINEAR),
    #          Tip's scale steps 1 -> 2 at 0.5 s (STEP).
    #   Cubic: Root CUBICSPLINE translation over 2 s, p0 = 0, out-tangent (1, 0, 0), p1 = (2, 0, 0),
    #          in-tangent 0: x(1 s) = 0.125 * 2 + 0.5 * 2 = 1.25; Tip CUBICSPLINE rotation identity ->
    #          90 degrees about Z with zero tangents: 45 degrees at 1 s.
    #   Late:  Root LINEAR translation keyed at 0.5 s (0) and 1.5 s ((1, 0, 0)).
    b = Builder()
    primitive = bar_primitive(b)
    bend = animation("Bend", [(2, "rotation", sampler(b, [0, 1], [0, 0, 0, 1] + QUARTER_Z, "VEC4")),
                              (1, "translation", sampler(b, [0, 1], [0, 0, 0, 0, 0, 2], "VEC3")),
                              (2, "scale", sampler(b, [0, 0.5], [1, 1, 1, 2, 2, 2], "VEC3", "STEP"))])
    cubic = animation("Cubic", [(1, "translation", sampler(b, [0, 2], [0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0], "VEC3", "CUBICSPLINE")),
                                (2, "rotation", sampler(b, [0, 2], [0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0] + QUARTER_Z + [0, 0, 0, 0], "VEC4", "CUBICSPLINE"))])
    late = animation("Late", [(1, "translation", sampler(b, [0.5, 1.5], [0, 0, 0, 1, 0, 0], "VEC3"))])
    write_rig("skinned.gltf", b, primitive, [bend, cubic, late])

    # Quantized skin data and two influence sets: JOINTS_0 as u16 and WEIGHTS_0 as normalized u8,
    # JOINTS_1/WEIGHTS_1 add a small influence of joint 1 to vertex 0 (merged into its four largest).
    b = Builder()
    weights_u8 = [round(w * 255) for w in BAR_WEIGHTS]
    weights_u8[8:10] = [128, 127]  # 0.5 / 0.5 within one step
    weights_u8[12:14] = [128, 127]
    extra = {"JOINTS_1": b.accessor([1, 0, 0, 0] + [0] * 20, UBYTE, "VEC4"),
             "WEIGHTS_1": b.accessor([0.25, 0, 0, 0] + [0] * 20, FLOAT, "VEC4")}
    primitive = bar_primitive(b, joint_type=USHORT, weights=weights_u8, weight_type=UBYTE, extra=extra)
    write_rig("skinned_quantized.gltf", b, primitive, [])

    # Malformed skins: a joint index beyond the skin's two joints; one inverse bind matrix for two joints.
    b = Builder()
    bad_joints = list(BAR_JOINTS)
    bad_joints[16] = 5
    write_rig("skin_bad_joint.gltf", b, bar_primitive(b, joints=bad_joints), [])
    b = Builder()
    write_rig("skin_ibm_count.gltf", b, bar_primitive(b), [], skin={"joints": [1, 2], "inverseBindMatrices": mat4_accessor(b, IDENTITY)})

    # Malformed animations: unordered times, NaN values, a VEC4 translation, a zero quaternion, and a
    # duplicate target (the second channel is skipped, the first imports).
    b = Builder()
    primitive = bar_primitive(b)
    unordered = animation("Unordered", [(1, "translation", sampler(b, [0, 0.5, 0.25], [0, 0, 0] * 3, "VEC3"))])
    nan = animation("NaN", [(1, "translation", sampler(b, [0, 1], [0, 0, 0, float("nan"), 0, 0], "VEC3"))])
    vec4 = animation("Vec4Translation", [(1, "translation", sampler(b, [0, 1], [0, 0, 0, 0, 1, 0, 0, 0], "VEC4"))])
    zero = animation("ZeroQuaternion", [(2, "rotation", sampler(b, [0, 1], [0, 0, 0, 1, 0, 0, 0, 0], "VEC4"))])
    duplicate = animation("Duplicate", [(1, "translation", sampler(b, [0, 1], [0, 0, 0, 1, 0, 0], "VEC3")),
                                        (1, "translation", sampler(b, [0, 1], [0, 0, 0, 5, 0, 0], "VEC3"))])
    write_rig("anim_malformed.gltf", b, primitive, [unordered, nan, vec4, zero, duplicate])

    # Morph targets are not supported: a quad with one target, animated by a weights channel (skipped)
    # and a translation channel (imported).
    b = Builder()
    attributes = {"POSITION": b.accessor(QUAD_POSITIONS, FLOAT, "VEC3", minmax=True)}
    target = {"POSITION": b.accessor([0, 0, 1] * 4, FLOAT, "VEC3", minmax=True)}
    morph = animation("Morph", [(0, "weights", sampler(b, [0, 1], [0, 1], "SCALAR")),
                                (0, "translation", sampler(b, [0, 1], [0, 0, 0, 0, 3, 0], "VEC3"))])
    write_json("morph.gltf", b.document(scene=0, scenes=[{"nodes": [0]}], nodes=[{"name": "Quad", "mesh": 0}],
                                        meshes=[{"name": "Quad", "primitives": [{"attributes": attributes, "targets": [target]}], "weights": [0]}],
                                        animations=[morph]))

    # A count mismatch between keys and values fails cgltf's validation: the whole file is refused.
    b = Builder()
    primitive = bar_primitive(b)
    mismatch = animation("Mismatch", [(1, "translation", sampler(b, [0, 1], [0, 0, 0], "VEC3"))])
    write_rig("anim_count_mismatch.gltf", b, primitive, [mismatch])

    # Decoded-size limits. Accessors without a buffer view read as zeros, so these files stay tiny while
    # asking for huge amounts of memory; the importer must refuse them before decoding.
    # Nine influence sets (the limit is eight).
    b = Builder()
    sets = {}
    for s in range(9):
        sets[f"JOINTS_{s}"] = b.accessor([0, 0, 0, 0] * 6, UBYTE, "VEC4")
        sets[f"WEIGHTS_{s}"] = b.accessor([1, 0, 0, 0] * 6, FLOAT, "VEC4")
    write_rig("skin_many_sets.gltf", b, bar_primitive(b, extra=sets), [])
    # 12 million skinned vertices: within the limit without skin data, beyond it with.
    b = Builder()
    count = 12_000_000
    position = b.accessor([], FLOAT, "VEC3", count=count)
    b.accessors[position].update({"min": [0, 0, 0], "max": [0, 0, 0]})
    huge_primitive = {"attributes": {"POSITION": position, "JOINTS_0": b.accessor([], UBYTE, "VEC4", count=count),
                                     "WEIGHTS_0": b.accessor([], FLOAT, "VEC4", count=count)}}
    b.view(bytes(4))
    write_rig("skin_huge_bufferless.gltf", b, huge_primitive, [])
    # Four channels share one sampler of 16 million keys: each is 320 MB once read, the clip more than
    # its 1 GiB limit at the fourth channel.
    b = Builder()
    primitive = bar_primitive(b)
    keys = 16_000_000
    times = b.accessor([], FLOAT, "SCALAR", count=keys)
    b.accessors[times].update({"min": [0], "max": [0]})
    shared = {"input": times, "output": b.accessor([], FLOAT, "VEC3", count=keys), "interpolation": "LINEAR"}
    channels = [{"sampler": 0, "target": {"node": node, "path": path}} for node in (1, 2) for path in ("translation", "scale")]
    write_rig("anim_shared_huge_sampler.gltf", b, primitive, [{"name": "Huge", "samplers": [shared], "channels": channels}])
    # A chain of 1,100 nodes: a channel on its deepest node is beyond the 1,024 levels channels may
    # target (skipped), one on its second node imports.
    b = Builder()
    depth = 1100
    nodes = [{"name": f"N{i}", "children": [i + 1]} for i in range(depth - 1)] + [{"name": f"N{depth - 1}"}]
    deep = animation("Deep", [(depth - 1, "translation", sampler(b, [0, 1], [0, 0, 0, 1, 0, 0], "VEC3")),
                              (1, "translation", sampler(b, [0, 1], [0, 0, 0, 2, 0, 0], "VEC3"))])
    write_json("anim_deep_chain.gltf", b.document(scene=0, scenes=[{"nodes": [0]}], nodes=nodes, animations=[deep]))


# --- FBX ---------------------------------------------------------------------------------------------
# ASCII FBX 7.4 written by hand: only the nodes ufbx needs (geometry, models, materials, a skin and its
# clusters, an animation stack with curves, connections).

FBX = ROOT / "FBX"
FBX_TICKS_PER_SECOND = 46186158000


def fbx_array(name: str, values: list, indent: str = "\t\t") -> str:
    text = ",".join(f"{v:g}" if isinstance(v, float) else str(v) for v in values)
    return f"{indent}{name}: *{len(values)} {{\n{indent}\ta: {text}\n{indent}}}\n"


def fbx_global_settings(up_axis: int, up_sign: int, front_axis: int, front_sign: int, unit_scale: float) -> str:
    return (
        "GlobalSettings:  {\n\tVersion: 1000\n\tProperties70:  {\n"
        f'\t\tP: "UpAxis", "int", "Integer", "",{up_axis}\n'
        f'\t\tP: "UpAxisSign", "int", "Integer", "",{up_sign}\n'
        f'\t\tP: "FrontAxis", "int", "Integer", "",{front_axis}\n'
        f'\t\tP: "FrontAxisSign", "int", "Integer", "",{front_sign}\n'
        '\t\tP: "CoordAxis", "int", "Integer", "",0\n'
        '\t\tP: "CoordAxisSign", "int", "Integer", "",1\n'
        f'\t\tP: "UnitScaleFactor", "double", "Number", "",{unit_scale:g}\n'
        '\t\tP: "OriginalUnitScaleFactor", "double", "Number", "",1\n'
        "\t}\n}\n"
    )


def fbx_header() -> str:
    return "; FBX 7.4.0 project file\nFBXHeaderExtension:  {\n\tFBXHeaderVersion: 1003\n\tFBXVersion: 7400\n}\n"


def fbx_polygons(polygons: list[list[int]]) -> list[int]:
    # The last index of each polygon is stored as -(index + 1).
    indices = []
    for polygon in polygons:
        indices += polygon[:-1] + [-(polygon[-1] + 1)]
    return indices


def fbx_geometry(uid: int, name: str, positions: list[float], polygons: list[list[int]], uvs: list[float] | None = None) -> str:
    text = f'\tGeometry: {uid}, "Geometry::{name}", "Mesh" {{\n'
    text += fbx_array("Vertices", positions)
    text += fbx_array("PolygonVertexIndex", fbx_polygons(polygons))
    if uvs is not None:
        corners = [index for polygon in polygons for index in polygon]
        text += ('\t\tLayerElementUV: 0 {\n\t\t\tVersion: 101\n\t\t\tName: "UVMap"\n\t\t\tMappingInformationType: "ByPolygonVertex"\n'
                 '\t\t\tReferenceInformationType: "IndexToDirect"\n')
        text += fbx_array("UV", uvs, "\t\t\t")
        text += fbx_array("UVIndex", corners, "\t\t\t")
        text += "\t\t}\n"
    text += ('\t\tLayerElementMaterial: 0 {\n\t\t\tVersion: 101\n\t\t\tName: ""\n\t\t\tMappingInformationType: "AllSame"\n'
             '\t\t\tReferenceInformationType: "IndexToDirect"\n')
    text += fbx_array("Materials", [0], "\t\t\t")
    text += "\t\t}\n\t\tLayer: 0 {\n\t\t\tVersion: 100\n"
    if uvs is not None:
        text += '\t\t\tLayerElement:  {\n\t\t\t\tType: "LayerElementUV"\n\t\t\t\tTypedIndex: 0\n\t\t\t}\n'
    text += '\t\t\tLayerElement:  {\n\t\t\t\tType: "LayerElementMaterial"\n\t\t\t\tTypedIndex: 0\n\t\t\t}\n\t\t}\n\t}\n'
    return text


def fbx_model(uid: int, name: str, kind: str, translation: tuple = (0, 0, 0), rotation: tuple = (0, 0, 0)) -> str:
    return (f'\tModel: {uid}, "Model::{name}", "{kind}" {{\n\t\tVersion: 232\n\t\tProperties70:  {{\n'
            f'\t\t\tP: "Lcl Translation", "Lcl Translation", "", "A",{translation[0]:g},{translation[1]:g},{translation[2]:g}\n'
            f'\t\t\tP: "Lcl Rotation", "Lcl Rotation", "", "A",{rotation[0]:g},{rotation[1]:g},{rotation[2]:g}\n'
            '\t\t}\n\t}\n')


def fbx_material(uid: int, name: str, color: tuple) -> str:
    return (f'\tMaterial: {uid}, "Material::{name}", "" {{\n\t\tVersion: 102\n\t\tShadingModel: "phong"\n\t\tProperties70:  {{\n'
            f'\t\t\tP: "DiffuseColor", "Color", "", "A",{color[0]:g},{color[1]:g},{color[2]:g}\n'
            '\t\t\tP: "DiffuseFactor", "Number", "", "A",1\n\t\t}\n\t}\n')


def fbx_document(settings: str, objects: str, connections: list[str]) -> str:
    return fbx_header() + settings + "Objects:  {\n" + objects + "}\nConnections:  {\n" + "".join(f"\t{c}\n" for c in connections) + "}\n"


def translation_matrix(x: float, y: float, z: float) -> list[float]:
    return [1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, x, y, z, 1.0]


def fbx_curve(uid: int, times: list[float], values: list[float]) -> str:
    text = f'\tAnimationCurve: {uid}, "AnimCurve::", "" {{\n\t\tDefault: 0\n\t\tKeyVer: 4009\n'
    text += fbx_array("KeyTime", [int(round(t * FBX_TICKS_PER_SECOND)) for t in times])
    text += fbx_array("KeyValueFloat", [float(v) for v in values])
    text += fbx_array("KeyAttrFlags", [24840])  # linear interpolation, constant tangents
    text += fbx_array("KeyAttrDataFloat", [0.0, 0.0, 0.0, 0.0])
    text += fbx_array("KeyAttrRefCount", [len(times)])
    return text + "\t}\n"


def write_fbx() -> None:
    FBX.mkdir(exist_ok=True)

    # A 2 x 4 x 6 m box authored Z-up in centimetres (3ds Max style), a quad per face: 6 m tall.
    corners = [(-100, -200, -300), (100, -200, -300), (100, 200, -300), (-100, 200, -300),
               (-100, -200, 300), (100, -200, 300), (100, 200, 300), (-100, 200, 300)]
    faces = [[0, 3, 2, 1], [4, 5, 6, 7], [0, 1, 5, 4], [2, 3, 7, 6], [1, 2, 6, 5], [0, 4, 7, 3]]
    positions = [float(c) for corner in corners for c in corner]
    objects = fbx_geometry(1001, "Cube", positions, faces)
    # Placed 1 m along +X and 0.5 m up (Z), so a turn about +Y (FlipFacing) shows.
    objects += fbx_model(2001, "Cube", "Mesh", (100, 0, 50))
    objects += fbx_material(3001, "Red", (1.0, 0.0, 0.0))
    document = fbx_document(fbx_global_settings(2, 1, 1, -1, 1.0), objects, ['C: "OO",2001,0', 'C: "OO",1001,2001', 'C: "OO",3001,2001'])
    (FBX / "cube_zup_cm.fbx").write_text(document, encoding="ascii", newline="\n")

    # The box with a diffuse image that is not embedded: the importer looks for its RelativeFilename
    # (Textures/Wood.png) first, then for its absolute FileName's name next to the model (Wood.png).
    texture = ('\tTexture: 5001, "Texture::Wood", "" {\n\t\tType: "TextureVideoClip"\n\t\tVersion: 202\n'
               '\t\tTextureName: "Texture::Wood"\n\t\tFileName: "C:/Art/Wood.png"\n\t\tRelativeFilename: "Textures/Wood.png"\n\t}\n')
    document = fbx_document(fbx_global_settings(2, 1, 1, -1, 1.0), objects + texture,
                            ['C: "OO",2001,0', 'C: "OO",1001,2001', 'C: "OO",3001,2001', 'C: "OP",5001,3001, "DiffuseColor"'])
    (FBX / "textured_cube.fbx").write_text(document, encoding="ascii", newline="\n")
    # The same written on Windows: backslashes in both names (ufbx converts them in `filename` only).
    windows = document.replace('"C:/Art/Wood.png"', '"C:\\Art\\Wood.png"').replace('"Textures/Wood.png"', '"Textures\\Wood.png"')
    assert windows.count("\\") == 3
    (FBX / "textured_cube_windows.fbx").write_text(windows, encoding="ascii", newline="\n")

    # A 2 m bar authored Y-up in metres, skinned to Root (y = 0) and Tip (y = 1); clips Bend (Tip turns
    # 90 degrees about Z in 1 s) and Lift (Root rises 1 m in 0.5 s).
    bar = []
    for level in range(5):
        y = level * 0.5
        bar += [-0.1, y, 0.0, 0.1, y, 0.0]
    quads = [[2 * l, 2 * l + 1, 2 * l + 3, 2 * l + 2] for l in range(4)]
    uvs = []
    for level in range(5):
        uvs += [0.0, level / 4.0, 1.0, level / 4.0]
    objects = fbx_geometry(1001, "Bar", bar, quads, uvs)
    objects += fbx_model(2001, "Bar", "Mesh")
    objects += fbx_model(2002, "Root", "LimbNode")
    objects += fbx_model(2003, "Tip", "LimbNode", (0, 1, 0))
    objects += '\tNodeAttribute: 4001, "NodeAttribute::Root", "LimbNode" {\n\t\tTypeFlags: "Skeleton"\n\t}\n'
    objects += '\tNodeAttribute: 4002, "NodeAttribute::Tip", "LimbNode" {\n\t\tTypeFlags: "Skeleton"\n\t}\n'
    objects += fbx_material(3001, "Gray", (0.5, 0.5, 0.5))
    # Vertices at or below y = 1 follow Root, the ones above Tip; the middle row is shared.
    root_vertices = [0, 1, 2, 3, 4, 5]
    root_weights = [1.0, 1.0, 1.0, 1.0, 0.5, 0.5]
    tip_vertices = [4, 5, 6, 7, 8, 9]
    tip_weights = [0.5, 0.5, 1.0, 1.0, 1.0, 1.0]
    objects += '\tDeformer: 5001, "Deformer::Skin", "Skin" {\n\t\tVersion: 101\n\t\tLink_DeformAcuracy: 50\n\t}\n'
    for uid, name, vertices, weights, link in ((5002, "Root", root_vertices, root_weights, translation_matrix(0.0, 0.0, 0.0)),
                                              (5003, "Tip", tip_vertices, tip_weights, translation_matrix(0.0, 1.0, 0.0))):
        objects += f'\tDeformer: {uid}, "SubDeformer::{name}", "Cluster" {{\n\t\tVersion: 100\n'
        objects += fbx_array("Indexes", vertices)
        objects += fbx_array("Weights", weights)
        # Transform is geometry-to-bone (the inverse of the link for a mesh at the origin), TransformLink
        # the bone's world transform at bind time.
        objects += fbx_array("Transform", [-v if i in (12, 13, 14) else v for i, v in enumerate(link)])
        objects += fbx_array("TransformLink", link)
        objects += "\t}\n"
    # Animations: stack -> layer -> curve node (property) -> curves (components).
    objects += '\tAnimationStack: 6001, "AnimStack::Bend", "" {\n\t\tProperties70:  {\n\t\t\tP: "LocalStop", "KTime", "Time", "",46186158000\n\t\t}\n\t}\n'
    objects += '\tAnimationLayer: 6002, "AnimLayer::Bend", "" {\n\t}\n'
    objects += '\tAnimationCurveNode: 6003, "AnimCurveNode::R", "" {\n\t\tProperties70:  {\n\t\t\tP: "d|X", "Number", "", "A",0\n\t\t\tP: "d|Y", "Number", "", "A",0\n\t\t\tP: "d|Z", "Number", "", "A",0\n\t\t}\n\t}\n'
    objects += fbx_curve(6004, [0.0, 1.0], [0.0, 90.0])
    objects += '\tAnimationStack: 7001, "AnimStack::Lift", "" {\n\t\tProperties70:  {\n\t\t\tP: "LocalStop", "KTime", "Time", "",23093079000\n\t\t}\n\t}\n'
    objects += '\tAnimationLayer: 7002, "AnimLayer::Lift", "" {\n\t}\n'
    objects += '\tAnimationCurveNode: 7003, "AnimCurveNode::T", "" {\n\t\tProperties70:  {\n\t\t\tP: "d|X", "Number", "", "A",0\n\t\t\tP: "d|Y", "Number", "", "A",0\n\t\t\tP: "d|Z", "Number", "", "A",0\n\t\t}\n\t}\n'
    objects += fbx_curve(7004, [0.0, 0.5], [0.0, 1.0])
    connections = [
        'C: "OO",2001,0', 'C: "OO",2002,0', 'C: "OO",2003,2002', 'C: "OO",4001,2002', 'C: "OO",4002,2003',
        'C: "OO",1001,2001', 'C: "OO",3001,2001', 'C: "OO",5001,1001', 'C: "OO",5002,5001', 'C: "OO",5003,5001',
        'C: "OO",2002,5002', 'C: "OO",2003,5003',
        'C: "OO",6002,6001', 'C: "OO",6003,6002', 'C: "OP",6003,2003, "Lcl Rotation"', 'C: "OP",6004,6003, "d|Z"',
        'C: "OO",7002,7001', 'C: "OO",7003,7002', 'C: "OP",7003,2002, "Lcl Translation"', 'C: "OP",7004,7003, "d|Y"',
    ]
    document = fbx_document(fbx_global_settings(1, 1, 2, 1, 100.0), objects, connections)
    (FBX / "skinned.fbx").write_text(document, encoding="ascii", newline="\n")

    # Values the importer must refuse: a joint translation beyond float's range (finite as a double), an
    # overflowing (infinite) one, a singular bind matrix.
    tip_translation = '"Lcl Translation", "Lcl Translation", "", "A",0,1,0'
    tip_link = "a: 1,0,0,0,0,1,0,0,0,0,1,0,0,1,0,1"
    assert document.count(tip_translation) == 1 and document.count(tip_link) == 1
    (FBX / "huge_joint.fbx").write_text(document.replace(tip_translation, tip_translation.replace("0,1,0", "0,1e300,0")), encoding="ascii", newline="\n")
    (FBX / "infinite_joint.fbx").write_text(document.replace(tip_translation, tip_translation.replace("0,1,0", "0,1e400,0")), encoding="ascii", newline="\n")
    (FBX / "singular_bind.fbx").write_text(document.replace(tip_link, "a: 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0"), encoding="ascii", newline="\n")

    # LOD levels by name: a null "Crate" with children Crate_LOD0 (a 1 m quad) and Crate_LOD1 (a 2 m quad), Y-up
    # metres.
    quad = [-0.5, -0.5, 0.0, 0.5, -0.5, 0.0, 0.5, 0.5, 0.0, -0.5, 0.5, 0.0]
    objects = fbx_geometry(1001, "Small", quad, [[0, 1, 2, 3]])
    objects += fbx_geometry(1002, "Large", [2 * v for v in quad], [[0, 1, 2, 3]])
    objects += fbx_model(2001, "Crate", "Null", (0, 1, 0))
    objects += fbx_model(2002, "Crate_LOD0", "Mesh")
    objects += fbx_model(2003, "Crate_LOD1", "Mesh")
    objects += fbx_material(3001, "Wood", (0.6, 0.4, 0.2))
    connections = ['C: "OO",2001,0', 'C: "OO",2002,2001', 'C: "OO",2003,2001', 'C: "OO",1001,2002', 'C: "OO",1002,2003',
                   'C: "OO",3001,2002', 'C: "OO",3001,2003']
    (FBX / "lod_levels.fbx").write_text(fbx_document(fbx_global_settings(1, 1, 2, 1, 100.0), objects, connections), encoding="ascii", newline="\n")

    # Malformed: not an FBX file, a binary header with garbage after it, an ASCII file cut in half.
    (FBX / "not_fbx.fbx").write_bytes(b"this is not an FBX file\n")
    (FBX / "bad_binary.fbx").write_bytes(b"Kaydara FBX Binary  \x00\x1a\x00" + struct.pack("<I", 7400) + bytes(range(256)) * 4)
    (FBX / "truncated.fbx").write_text(document[: len(document) // 2], encoding="ascii", newline="\n")


if __name__ == "__main__":
    write_images()
    write_gltf()
    write_fbx()
