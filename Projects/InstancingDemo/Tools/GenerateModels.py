#!/usr/bin/env python3
"""Writes the InstancingDemo's models (deterministic, standard library only):

    python Projects/InstancingDemo/Tools/GenerateModels.py

Assets/Models/Tree.gltf and Assets/Models/Rock.gltf: low-poly models with three levels of detail each, as
the scene's root nodes "<Name>_LOD0", "_LOD1" and "_LOD2", so instantiating a model gives the entity made for
the file a LODGroup (Docs/Design/Instancing.md §5.4). The buffers are embedded as base64 data URIs. Run it
again after editing, then re-create the prefabs (README.md).
"""

from __future__ import annotations

import base64
import json
import math
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MODELS = ROOT / "Assets" / "Models"

FLOAT = 5126
USHORT = 5123
ARRAY_BUFFER = 34962
ELEMENT_ARRAY_BUFFER = 34963


class Mesh:
    """Triangles with flat-shaded vertices (each face its own normal)."""

    def __init__(self) -> None:
        self.positions: list[float] = []
        self.normals: list[float] = []
        self.indices: list[int] = []

    def triangle(self, a: tuple, b: tuple, c: tuple) -> None:
        u = [b[i] - a[i] for i in range(3)]
        v = [c[i] - a[i] for i in range(3)]
        n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]]
        length = math.sqrt(sum(x * x for x in n)) or 1.0
        n = [x / length for x in n]
        base = len(self.positions) // 3
        for p in (a, b, c):
            self.positions += [round(p[0], 5), round(p[1], 5), round(p[2], 5)]
            self.normals += [round(n[0], 5), round(n[1], 5), round(n[2], 5)]
        self.indices += [base, base + 1, base + 2]


def cylinder(mesh: Mesh, segments: int, radius_bottom: float, radius_top: float, y0: float, y1: float) -> None:
    for i in range(segments):
        a0 = 2.0 * math.pi * i / segments
        a1 = 2.0 * math.pi * (i + 1) / segments
        b0 = (radius_bottom * math.cos(a0), y0, radius_bottom * math.sin(a0))
        b1 = (radius_bottom * math.cos(a1), y0, radius_bottom * math.sin(a1))
        t0 = (radius_top * math.cos(a0), y1, radius_top * math.sin(a0))
        t1 = (radius_top * math.cos(a1), y1, radius_top * math.sin(a1))
        # Counter-clockwise seen from outside (glTF front faces).
        mesh.triangle(b0, t1, b1)
        mesh.triangle(b0, t0, t1)


def cone(mesh: Mesh, segments: int, radius: float, y0: float, y1: float) -> None:
    apex = (0.0, y1, 0.0)
    centre = (0.0, y0, 0.0)
    for i in range(segments):
        a0 = 2.0 * math.pi * i / segments
        a1 = 2.0 * math.pi * (i + 1) / segments
        p0 = (radius * math.cos(a0), y0, radius * math.sin(a0))
        p1 = (radius * math.cos(a1), y0, radius * math.sin(a1))
        mesh.triangle(p0, apex, p1)
        mesh.triangle(p0, p1, centre)


def icosphere(mesh: Mesh, subdivisions: int, radius: float, centre: tuple, squash: float = 1.0, seed: int = 0) -> None:
    t = (1.0 + math.sqrt(5.0)) / 2.0
    vertices = [(-1, t, 0), (1, t, 0), (-1, -t, 0), (1, -t, 0), (0, -1, t), (0, 1, t), (0, -1, -t), (0, 1, -t),
                (t, 0, -1), (t, 0, 1), (-t, 0, -1), (-t, 0, 1)]
    vertices = [tuple(c / math.sqrt(sum(x * x for x in v)) for c in v) for v in vertices]
    faces = [(0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11), (1, 5, 9), (5, 11, 4), (11, 10, 2), (10, 7, 6), (7, 1, 8),
             (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8), (3, 8, 9), (4, 9, 5), (2, 4, 11), (6, 2, 10), (8, 6, 7), (9, 8, 1)]
    for _ in range(subdivisions):
        cache: dict = {}

        def midpoint(i: int, j: int) -> int:
            key = (min(i, j), max(i, j))
            if key not in cache:
                m = [(vertices[i][k] + vertices[j][k]) / 2 for k in range(3)]
                length = math.sqrt(sum(x * x for x in m))
                vertices.append(tuple(x / length for x in m))
                cache[key] = len(vertices) - 1
            return cache[key]

        next_faces = []
        for a, b, c in faces:
            ab, bc, ca = midpoint(a, b), midpoint(b, c), midpoint(c, a)
            next_faces += [(a, ab, ca), (b, bc, ab), (c, ca, bc), (ab, bc, ca)]
        faces = next_faces

    def place(index: int) -> tuple:
        v = vertices[index]
        # A deterministic wobble so the shape looks hand-made (rocks, leaves).
        wobble = 1.0 + 0.08 * math.sin(7.0 * v[0] + 3.0 * v[2] + seed) * math.cos(5.0 * v[1] + seed)
        return (centre[0] + radius * wobble * v[0], centre[1] + radius * wobble * squash * v[1], centre[2] + radius * wobble * v[2])

    # The icosahedron's faces are counter-clockwise seen from outside (glTF front faces).
    for a, b, c in faces:
        mesh.triangle(place(a), place(b), place(c))


class Document:
    def __init__(self) -> None:
        self.data = bytearray()
        self.views: list[dict] = []
        self.accessors: list[dict] = []
        self.meshes: list[dict] = []

    def _view(self, payload: bytes, target: int) -> int:
        while len(self.data) % 4:
            self.data.append(0)
        self.views.append({"buffer": 0, "byteOffset": len(self.data), "byteLength": len(payload), "target": target})
        self.data += payload
        return len(self.views) - 1

    def primitive(self, mesh: Mesh, material: int) -> dict:
        count = len(mesh.positions) // 3
        minimum = [min(mesh.positions[i::3]) for i in range(3)]
        maximum = [max(mesh.positions[i::3]) for i in range(3)]
        position = self._view(struct.pack(f"<{len(mesh.positions)}f", *mesh.positions), ARRAY_BUFFER)
        normal = self._view(struct.pack(f"<{len(mesh.normals)}f", *mesh.normals), ARRAY_BUFFER)
        index = self._view(struct.pack(f"<{len(mesh.indices)}H", *mesh.indices), ELEMENT_ARRAY_BUFFER)
        self.accessors.append({"bufferView": position, "componentType": FLOAT, "count": count, "type": "VEC3", "min": minimum, "max": maximum})
        self.accessors.append({"bufferView": normal, "componentType": FLOAT, "count": count, "type": "VEC3"})
        self.accessors.append({"bufferView": index, "componentType": USHORT, "count": len(mesh.indices), "type": "SCALAR"})
        base = len(self.accessors) - 3
        return {"attributes": {"POSITION": base, "NORMAL": base + 1}, "indices": base + 2, "material": material}

    def mesh(self, name: str, primitives: list[dict]) -> int:
        self.meshes.append({"name": name, "primitives": primitives})
        return len(self.meshes) - 1

    def write(self, path: Path, root: str, levels: list[int], materials: list[dict]) -> None:
        nodes = [{"name": f"{root}_LOD{level}", "mesh": mesh} for level, mesh in enumerate(levels)]
        document = {
            "asset": {"version": "2.0", "generator": "Melaphyre InstancingDemo GenerateModels.py"},
            "scene": 0,
            "scenes": [{"nodes": list(range(len(nodes)))}],
            "nodes": nodes,
            "meshes": self.meshes,
            "materials": materials,
            "accessors": self.accessors,
            "bufferViews": self.views,
            "buffers": [{"byteLength": len(self.data), "uri": "data:application/octet-stream;base64," + base64.b64encode(bytes(self.data)).decode()}],
        }
        path.write_text(json.dumps(document, indent=1) + "\n", encoding="utf-8", newline="\n")


def material(name: str, color: list[float], roughness: float) -> dict:
    return {"name": name, "pbrMetallicRoughness": {"baseColorFactor": color, "metallicFactor": 0.0, "roughnessFactor": roughness}}


def write_tree() -> None:
    document = Document()
    levels = []
    # LOD0: a twelve-sided trunk and a crown of two subdivided spheres; LOD1: six sides and one sphere; LOD2: a
    # three-sided trunk and a cone.
    for level, (trunk_sides, crown) in enumerate([(12, 2), (6, 1), (3, 0)]):
        trunk = Mesh()
        cylinder(trunk, trunk_sides, 0.18, 0.12, 0.0, 1.4)
        leaves = Mesh()
        if crown > 0:
            icosphere(leaves, crown, 0.9, (0.0, 1.9, 0.0), 1.1, seed=1)
            if level == 0:
                icosphere(leaves, crown, 0.6, (0.15, 2.65, 0.05), 1.0, seed=2)
        else:
            cone(leaves, 6, 0.95, 1.0, 3.1)
        levels.append(document.mesh(f"Tree LOD{level}", [document.primitive(trunk, 0), document.primitive(leaves, 1)]))
    document.write(MODELS / "Tree.gltf", "Tree", levels, [material("Bark", [0.36, 0.24, 0.15, 1.0], 0.9), material("Leaves", [0.22, 0.52, 0.2, 1.0], 0.8)])


def write_rock() -> None:
    document = Document()
    levels = []
    for level, subdivisions in enumerate([2, 1, 0]):
        rock = Mesh()
        icosphere(rock, subdivisions, 0.6, (0.0, 0.3, 0.0), 0.6, seed=3)
        levels.append(document.mesh(f"Rock LOD{level}", [document.primitive(rock, 0)]))
    document.write(MODELS / "Rock.gltf", "Rock", levels, [material("Stone", [0.5, 0.5, 0.52, 1.0], 0.85)])


def main() -> None:
    MODELS.mkdir(parents=True, exist_ok=True)
    write_tree()
    write_rock()


if __name__ == "__main__":
    main()
