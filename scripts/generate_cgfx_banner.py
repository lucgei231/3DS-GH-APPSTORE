#!/usr/bin/env python3
"""Convert the 3MF source model to the native CGFX HOME Menu banner format."""

from __future__ import annotations

import argparse
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from xml.etree import ElementTree as ET
from zipfile import ZipFile


ROOT = Path(__file__).resolve().parents[1]
MODEL_3MF = ROOT / "models" / "gh-app-store-handheld.3mf"
OUTPUT = ROOT / "assets" / "banner.cgfx"
NAMESPACE = {"m": "http://schemas.microsoft.com/3dmanufacturing/core/2015/02"}
MODEL_SCALE = 0.22


def align4(data: bytearray) -> None:
    data.extend(b"\0" * (-len(data) % 4))


def convert_geometry(model_3mf: Path, gltf_path: Path) -> None:
    with ZipFile(model_3mf) as archive:
        model = ET.fromstring(archive.read("3D/3dmodel.model"))

    resources = model.find("m:resources", NAMESPACE)
    if resources is None:
        raise ValueError("The 3MF model has no resources.")

    palette_element = resources.find("m:basematerials", NAMESPACE)
    if palette_element is None:
        raise ValueError("The 3MF model has no base-material palette.")
    palette = [
        {
            "name": item.attrib["name"],
            "color": [
                int(item.attrib["displaycolor"][i:i + 2], 16) / 255.0
                for i in (1, 3, 5, 7)
            ],
        }
        for item in palette_element.findall("m:base", NAMESPACE)
    ]

    objects = {}
    for obj in resources.findall("m:object", NAMESPACE):
        mesh = obj.find("m:mesh", NAMESPACE)
        if mesh is None:
            continue
        vertices_element = mesh.find("m:vertices", NAMESPACE)
        triangles_element = mesh.find("m:triangles", NAMESPACE)
        if vertices_element is None or triangles_element is None:
            continue
        vertices = [
            tuple(float(vertex.attrib[axis]) for axis in ("x", "y", "z"))
            for vertex in vertices_element.findall("m:vertex", NAMESPACE)
        ]
        triangles = []
        for triangle in triangles_element.findall("m:triangle", NAMESPACE):
            material = int(triangle.attrib.get("p1", "0"))
            indices = tuple(int(triangle.attrib[f"v{i}"]) for i in (1, 2, 3))
            triangles.append((material, indices))
        objects[obj.attrib["id"]] = (obj.attrib["name"], vertices, triangles)

    binary = bytearray()
    buffer_views = []
    accessors = []

    def append_buffer(payload: bytes, target: int) -> int:
        align4(binary)
        offset = len(binary)
        binary.extend(payload)
        view_id = len(buffer_views)
        buffer_views.append({
            "buffer": 0,
            "byteOffset": offset,
            "byteLength": len(payload),
            "target": target,
        })
        return view_id

    def add_accessor(view_id: int, component_type: int, count: int, kind: str,
                     minimum=None, maximum=None) -> int:
        accessor = {
            "bufferView": view_id,
            "componentType": component_type,
            "count": count,
            "type": kind,
        }
        if minimum is not None:
            accessor["min"] = minimum
            accessor["max"] = maximum
        accessors.append(accessor)
        return len(accessors) - 1

    meshes = []
    nodes = []
    build = model.find("m:build", NAMESPACE)
    if build is None:
        raise ValueError("The 3MF model has no build items.")

    for item in build.findall("m:item", NAMESPACE):
        object_id = item.attrib["objectid"]
        if object_id not in objects:
            continue
        name, vertices, triangles = objects[object_id]
        by_material = {}
        for material, indices in triangles:
            by_material.setdefault(material, []).append(indices)

        primitives = []
        for material, faces in sorted(by_material.items()):
            positions = []
            normals = []
            indices = []
            for face in faces:
                points = [vertices[index] for index in face]
                edge_a = [points[1][i] - points[0][i] for i in range(3)]
                edge_b = [points[2][i] - points[0][i] for i in range(3)]
                normal = [
                    edge_a[1] * edge_b[2] - edge_a[2] * edge_b[1],
                    edge_a[2] * edge_b[0] - edge_a[0] * edge_b[2],
                    edge_a[0] * edge_b[1] - edge_a[1] * edge_b[0],
                ]
                length = math.sqrt(sum(component * component for component in normal))
                if not length:
                    continue
                normal = [component / length for component in normal]
                rotated_normal = (normal[1], -normal[0], normal[2])
                for x, y, z in points:
                    # Turn the model to landscape and fit the native banner view.
                    positions.extend((
                        (y - 42.5) * MODEL_SCALE,
                        -(x - 36.0) * MODEL_SCALE,
                        (z - 10.0) * MODEL_SCALE,
                    ))
                    normals.extend(rotated_normal)
                base_index = len(indices)
                indices.extend((base_index, base_index + 1, base_index + 2))
            if not positions:
                continue
            point_list = list(zip(positions[0::3], positions[1::3], positions[2::3]))
            position_view = append_buffer(
                struct.pack("<" + "f" * len(positions), *positions), 34962
            )
            normal_view = append_buffer(
                struct.pack("<" + "f" * len(normals), *normals), 34962
            )
            index_view = append_buffer(
                struct.pack("<" + "H" * len(indices), *indices), 34963
            )
            position_accessor = add_accessor(
                position_view,
                5126,
                len(positions) // 3,
                "VEC3",
                [min(point[i] for point in point_list) for i in range(3)],
                [max(point[i] for point in point_list) for i in range(3)],
            )
            normal_accessor = add_accessor(normal_view, 5126, len(normals) // 3, "VEC3")
            index_accessor = add_accessor(index_view, 5123, len(indices), "SCALAR")
            primitives.append({
                "attributes": {"POSITION": position_accessor, "NORMAL": normal_accessor},
                "indices": index_accessor,
                "material": material,
                "mode": 4,
            })
        if primitives:
            meshes.append({"name": name, "primitives": primitives})
            nodes.append({"name": name, "mesh": len(meshes) - 1})

    if not nodes:
        raise ValueError("The 3MF model contains no triangle meshes.")

    gltf = {
        "asset": {"version": "2.0", "generator": "GH App Store 3MF converter"},
        "scene": 0,
        "scenes": [{"nodes": list(range(len(nodes)))}],
        "nodes": nodes,
        "meshes": meshes,
        "materials": [
            {
                "name": material["name"],
                "pbrMetallicRoughness": {
                    "baseColorFactor": material["color"],
                    "metallicFactor": 0.05,
                    "roughnessFactor": 0.45,
                },
            }
            for material in palette
        ],
        "buffers": [{"uri": "banner.bin", "byteLength": len(binary)}],
        "bufferViews": buffer_views,
        "accessors": accessors,
    }
    gltf_path.write_text(json.dumps(gltf, separators=(",", ":")), encoding="utf-8")
    gltf_path.with_suffix(".bin").write_bytes(binary)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--pycgfx",
        type=Path,
        default=os.environ.get("PYCGFX_MAIN"),
        help="Path to pycgfx's main.py converter",
    )
    args = parser.parse_args()
    if not args.pycgfx or not args.pycgfx.is_file():
        parser.error("Pass --pycgfx with the path to pycgfx/main.py.")

    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="gh-app-store-cgfx-") as directory:
        gltf_path = Path(directory) / "banner.gltf"
        convert_geometry(MODEL_3MF, gltf_path)
        subprocess.run(
            [sys.executable, str(args.pycgfx), str(gltf_path), str(OUTPUT)],
            check=True,
        )
    size = OUTPUT.stat().st_size
    if size > 512 * 1024:
        raise RuntimeError(f"CGFX banner exceeds the 3DS 512 KiB limit: {size} bytes.")
    print(f"Wrote native 3DS banner model: {OUTPUT} ({size} bytes)")


if __name__ == "__main__":
    main()
