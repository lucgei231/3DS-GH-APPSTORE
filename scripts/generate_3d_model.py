#!/usr/bin/env python3
"""Generate a genuine, multi-material 3MF model of the app-store handheld."""

from __future__ import annotations

from pathlib import Path
from xml.etree import ElementTree as ET
from zipfile import ZIP_DEFLATED, ZipFile


ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / "models" / "gh-app-store-handheld.3mf"
NAMESPACE = "http://schemas.microsoft.com/3dmanufacturing/core/2015/02"
REL_NAMESPACE = "http://schemas.openxmlformats.org/package/2006/relationships"
CONTENT_TYPES_NAMESPACE = "http://schemas.openxmlformats.org/package/2006/content-types"
ET.register_namespace("", NAMESPACE)
ET.register_namespace("rel", REL_NAMESPACE)

MATERIALS = [
    ("Deep teal shell", "#176F70FF"),
    ("Mint trim", "#4FDCAAFF"),
    ("Screen glass", "#10283AFF"),
    ("Screen", "#24485AFF"),
    ("Warm white", "#F1F8F5FF"),
    ("Button", "#D5F2E8FF"),
]


def cube_mesh(x0, y0, z0, x1, y1, z1):
    vertices = [
        (x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0),
        (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1),
    ]
    faces = [
        (0, 2, 1), (0, 3, 2),
        (4, 5, 6), (4, 6, 7),
        (0, 1, 5), (0, 5, 4),
        (1, 2, 6), (1, 6, 5),
        (2, 3, 7), (2, 7, 6),
        (3, 0, 4), (3, 4, 7),
    ]
    return vertices, faces


def text_mesh(text, x, y, z, cell_width, cell_height, depth, gap, font):
    vertices = []
    faces = []
    cursor = x
    for character in text:
        rows = font.get(character)
        if rows is None:
            cursor += 2 * cell_width
            continue
        for row, pattern in enumerate(rows):
            for column, pixel in enumerate(pattern):
                if pixel != "1":
                    continue
                block_vertices, block_faces = cube_mesh(
                    cursor + column * cell_width,
                    y + (len(rows) - row - 1) * cell_height,
                    z,
                    cursor + column * cell_width + cell_width * 0.82,
                    y + (len(rows) - row) * cell_height - cell_height * 0.12,
                    z + depth,
                )
                offset = len(vertices)
                vertices.extend(block_vertices)
                faces.extend(tuple(index + offset for index in face) for face in block_faces)
        cursor += (len(rows[0]) * cell_width + gap) if character != " " else 2 * cell_width
    return vertices, faces


def cylinder_x_mesh(x0, x1, cy, cz, radius, sides=24):
    import math

    vertices = []
    for x in (x0, x1):
        for side in range(sides):
            angle = 2 * math.pi * side / sides
            vertices.append((
                x,
                cy + radius * math.cos(angle),
                cz + radius * math.sin(angle),
            ))
    faces = []
    for side in range(sides):
        next_side = (side + 1) % sides
        faces.append((side, next_side, sides + next_side))
        faces.append((side, sides + next_side, sides + side))
        faces.append((0, side, next_side))
        faces.append((sides, sides + next_side, sides + side))
    return vertices, faces


def cylinder_mesh(cx, cy, z0, z1, radius, sides=24):
    import math

    vertices = []
    for z in (z0, z1):
        for side in range(sides):
            angle = 2 * math.pi * side / sides
            vertices.append((
                cx + radius * math.cos(angle),
                cy + radius * math.sin(angle),
                z,
            ))
    faces = []
    for side in range(sides):
        next_side = (side + 1) % sides
        faces.append((side, next_side, sides + next_side))
        faces.append((side, sides + next_side, sides + side))
        faces.append((0, next_side, side))
        faces.append((sides, sides + side, sides + next_side))
    return vertices, faces


def add_mesh(resources, object_id, name, material_id, vertices, faces):
    obj = ET.SubElement(resources, f"{{{NAMESPACE}}}object", {
        "id": str(object_id),
        "name": name,
        "type": "model",
    })
    mesh = ET.SubElement(obj, f"{{{NAMESPACE}}}mesh")
    vertex_list = ET.SubElement(mesh, f"{{{NAMESPACE}}}vertices")
    for x, y, z in vertices:
        ET.SubElement(vertex_list, f"{{{NAMESPACE}}}vertex", {
            "x": f"{x:.4f}",
            "y": f"{y:.4f}",
            "z": f"{z:.4f}",
        })
    triangle_list = ET.SubElement(mesh, f"{{{NAMESPACE}}}triangles")
    for a, b, c in faces:
        ET.SubElement(triangle_list, f"{{{NAMESPACE}}}triangle", {
            "v1": str(a),
            "v2": str(b),
            "v3": str(c),
            "pid": "1",
            "p1": str(material_id),
        })


def create_model():
    model = ET.Element(f"{{{NAMESPACE}}}model", {
        "unit": "millimeter",
        "xml:lang": "en-US",
    })
    metadata = [
        ("Title", "GH App Store Handheld"),
        ("Designer", "GH App Store"),
        ("Description", "A multi-material 3D model of a handheld game console and app-store screen."),
    ]
    for name, value in metadata:
        ET.SubElement(model, f"{{{NAMESPACE}}}metadata", {"name": name}).text = value

    resources = ET.SubElement(model, f"{{{NAMESPACE}}}resources")
    palette = ET.SubElement(resources, f"{{{NAMESPACE}}}basematerials", {"id": "1"})
    for name, color in MATERIALS:
        ET.SubElement(palette, f"{{{NAMESPACE}}}base", {
            "name": name,
            "displaycolor": color,
        })

    pixel_font = {
        "A": ("010", "101", "111", "101", "101"),
        "E": ("111", "100", "110", "100", "111"),
        "G": ("011", "100", "101", "101", "011"),
        "H": ("101", "101", "111", "101", "101"),
        "O": ("010", "101", "101", "101", "010"),
        "P": ("110", "101", "110", "100", "100"),
        "R": ("110", "101", "110", "101", "101"),
        "S": ("011", "100", "010", "001", "110"),
        "T": ("111", "010", "010", "010", "010"),
    }

    parts = [
        ("Deep lower console shell", 0, cube_mesh(0, 0, 0, 72, 20, 18)),
        ("Deep upper display shell", 0, cube_mesh(9, 23, 0, 63, 85, 18)),
        ("Screen bezel", 1, cube_mesh(13, 27, 18, 59, 81, 20)),
        ("Display glass", 2, cube_mesh(16, 31, 20, 56, 77, 20.8)),
        ("Display surface", 3, cube_mesh(18, 33, 20.8, 54, 75, 21)),
        ("App tile", 4, cube_mesh(25, 45, 21, 47, 64, 22)),
        ("App tile icon", 1, cube_mesh(28, 54, 22, 36, 61, 22.8)),
        ("App tile label", 0, cube_mesh(28, 48, 22, 43, 50, 22.8)),
        ("Raised GH display lettering", 1,
         text_mesh("GH", 31.7, 34.8, 21, 1.15, 1.2, 0.55, 0.45, pixel_font)),
        ("Raised APP STORE display lettering", 4,
         text_mesh("APP STORE", 25.9, 40.1, 21, 0.64, 0.85, 0.55, 0.24, pixel_font)),
        ("Center hinge core", 0, cube_mesh(24, 18, -1, 48, 25, 15)),
        ("Left hinge barrel", 1, cylinder_x_mesh(8, 22, 21, 9, 3.0)),
        ("Right hinge barrel", 1, cylinder_x_mesh(50, 64, 21, 9, 3.0)),
        ("Left shoulder trigger", 5, cube_mesh(2, 20, 11, 13, 24, 18)),
        ("Right shoulder trigger", 5, cube_mesh(59, 20, 11, 70, 24, 18)),
        ("Control faceplate", 1, cube_mesh(4, 3, 18, 68, 17, 19)),
        ("Directional pad horizontal", 5, cube_mesh(13, 7, 19, 25, 10, 20)),
        ("Directional pad vertical", 5, cube_mesh(17, 4, 19, 21, 13, 20)),
        ("Action button A", 5, cylinder_mesh(53, 12, 19, 21, 2.2)),
        ("Action button B", 5, cylinder_mesh(59, 8, 19, 21, 2.2)),
        ("Left analog pad", 0, cylinder_mesh(9, 15, 19, 21, 3.2)),
        ("Menu button", 4, cube_mesh(31, 5, 19, 41, 7, 20)),
        ("Lower speaker grille left", 2, cube_mesh(25, 2, 18, 34, 3, 18.5)),
        ("Lower speaker grille right", 2, cube_mesh(38, 2, 18, 47, 3, 18.5)),
        ("Cartridge slot", 2, cube_mesh(30, -0.8, 7, 42, 0, 12)),
        ("Left side rail", 0, cube_mesh(-1.5, 5, 4, 0, 18, 14)),
        ("Right side rail", 0, cube_mesh(72, 5, 4, 73.5, 18, 14)),
        ("Rear camera left", 2, cylinder_mesh(29, 77, -1.2, 0, 2.0)),
        ("Rear camera right", 2, cylinder_mesh(37, 77, -1.2, 0, 2.0)),
        ("Rear camera glass left", 3, cylinder_mesh(29, 77, -1.5, -1.2, 1.1)),
        ("Rear camera glass right", 3, cylinder_mesh(37, 77, -1.5, -1.2, 1.1)),
        ("Rear nameplate", 0, cube_mesh(18, 43, -1.4, 54, 57, -1)),
        ("Rear GH lettering", 1,
         text_mesh("GH", 34.3, 48, -1.8, 1.3, 1.4, 0.4, 0.4, pixel_font)),
        ("Rear APP STORE lettering", 4,
         text_mesh("APP STORE", 23.6, 45, -1.8, 0.72, 0.9, 0.4, 0.26, pixel_font)),
        ("Rear cover", 0, cube_mesh(4, 2, -1, 68, 18, 0)),
        ("Rear cover upper panel", 0, cube_mesh(12, 29, -1, 60, 80, 0)),
    ]

    build = ET.SubElement(model, f"{{{NAMESPACE}}}build")
    for object_id, (name, material_id, (vertices, faces)) in enumerate(parts, 2):
        add_mesh(resources, object_id, name, material_id, vertices, faces)
        ET.SubElement(build, f"{{{NAMESPACE}}}item", {"objectid": str(object_id)})

    return ET.tostring(model, encoding="utf-8", xml_declaration=True)


def write_3mf():
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    content_types = ET.Element(f"{{{CONTENT_TYPES_NAMESPACE}}}Types")
    ET.SubElement(content_types, f"{{{CONTENT_TYPES_NAMESPACE}}}Default", {
        "Extension": "rels",
        "ContentType": "application/vnd.openxmlformats-package.relationships+xml",
    })
    ET.SubElement(content_types, f"{{{CONTENT_TYPES_NAMESPACE}}}Default", {
        "Extension": "model",
        "ContentType": "application/vnd.ms-package.3dmanufacturing-3dmodel+xml",
    })

    relationships = ET.Element(f"{{{REL_NAMESPACE}}}Relationships")
    ET.SubElement(relationships, f"{{{REL_NAMESPACE}}}Relationship", {
        "Target": "/3D/3dmodel.model",
        "Id": "rel0",
        "Type": "http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel",
    })

    with ZipFile(OUTPUT, "w", ZIP_DEFLATED) as archive:
        archive.writestr("[Content_Types].xml", ET.tostring(
            content_types, encoding="utf-8", xml_declaration=True
        ))
        archive.writestr("_rels/.rels", ET.tostring(
            relationships, encoding="utf-8", xml_declaration=True
        ))
        archive.writestr("3D/3dmodel.model", create_model())
    print(f"Wrote {OUTPUT}")


if __name__ == "__main__":
    write_3mf()
