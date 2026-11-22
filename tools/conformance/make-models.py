#!/usr/bin/env python3
"""Writes the model-3d micro-scene: two small compiled models, their materials and shader, and
the scene that places them in front of a perspective camera.

The model files are written by this script (a box and a plate; the container layout is simple
enough to write by hand); nothing here comes from Wallpaper Engine. Run it again after changing
the shapes.
"""
import json
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parent / "micro" / "model-3d"
POSITION, NORMAL, TEXCOORD = 1, 2, 8


def box(half):
    """A box centred on the origin: 24 vertices (position, normal, texture coordinate), faces
    wound anticlockwise seen from outside."""
    vertices, indices = [], []
    faces = [  # normal, then the two axes that span the face (u x v = normal)
        ((1, 0, 0), (0, 0, -1), (0, 1, 0)), ((-1, 0, 0), (0, 0, 1), (0, 1, 0)),
        ((0, 1, 0), (1, 0, 0), (0, 0, -1)), ((0, -1, 0), (1, 0, 0), (0, 0, 1)),
        ((0, 0, 1), (1, 0, 0), (0, 1, 0)), ((0, 0, -1), (-1, 0, 0), (0, 1, 0)),
    ]
    for normal, u, v in faces:
        base = len(vertices)
        for su, sv in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
            position = [half[i] * (normal[i] + su * u[i] + sv * v[i]) for i in range(3)]
            vertices.append((*position, *normal, (su + 1) / 2, (sv + 1) / 2))
        indices += [base, base + 1, base + 2, base, base + 2, base + 3]
    return vertices, indices


def mesh_bytes(vertices, indices):
    return (b"".join(struct.pack("<8f", *vertex) for vertex in vertices),
            struct.pack(f"<{len(indices)}H", *indices))


def blob(data):
    return struct.pack("<I", len(data)) + data


def write_v14(path, meshes):
    """Version 14: every mesh has the vertex layout the file's header names."""
    out = b"MDLV0014\0" + struct.pack("<III", POSITION | NORMAL | TEXCOORD, len(meshes[0][0]), len(meshes))
    for materials, vertices, indices in meshes:
        out += b"".join(name.encode() + b"\0" for name in materials)
        out += struct.pack("<I", 0)
        vertex_data, index_data = mesh_bytes(vertices, indices)
        out += blob(vertex_data) + blob(index_data)
    path.write_bytes(out + b"\0")


def write_v23(path, meshes):
    """Version 23: every mesh has its own bounds and vertex layout, and room for a skeleton."""
    out = b"MDLV0023\0" + struct.pack("<III", 0, len(meshes[0][0]), len(meshes))
    for materials, vertices, indices in meshes:
        out += b"".join(name.encode() + b"\0" for name in materials)
        out += struct.pack("<I", 0)
        lows = [min(vertex[i] for vertex in vertices) for i in range(3)]
        highs = [max(vertex[i] for vertex in vertices) for i in range(3)]
        out += struct.pack("<6f", *lows, *highs)
        out += struct.pack("<I", POSITION | NORMAL | TEXCOORD)
        vertex_data, index_data = mesh_bytes(vertices, indices)
        out += blob(vertex_data) + blob(index_data)
        out += struct.pack("<BBI", 0, 0, 0)
    path.write_bytes(out + b"\0")


def material(name, values, **state):
    path = ROOT / "materials" / f"{name}.json"
    path.write_text(json.dumps({"passes": [{"shader": "microlit", "constantshadervalues": values, **state}]},
                               indent="\t") + "\n")


VERTEX = """// Conformance probe: a lit model. Written for this project.
uniform mat4 g_ModelMatrix;
uniform mat4 g_ViewProjectionMatrix;

attribute vec3 a_Position;
attribute vec3 a_Normal;
attribute vec2 a_TexCoord;

varying vec3 v_Normal;
varying vec3 v_World;
varying vec2 v_TexCoord;

void main() {
	vec4 world = mul(vec4(a_Position, 1.0), g_ModelMatrix);
	gl_Position = mul(world, g_ViewProjectionMatrix);
	v_Normal = mul(a_Normal, CAST3X3(g_ModelMatrix));
	v_World = world.xyz;
	v_TexCoord = a_TexCoord;
}
"""

FRAGMENT = """// Conformance probe: a lit model. Written for this project.
// The scene's four lights with a linear falloff, a highlight towards the camera, and a checker
// from the texture coordinates.
uniform vec3 g_LightsPosition[4];
uniform vec4 g_LightsColorRadius[4];
uniform vec3 g_LightAmbientColor;
uniform vec3 g_EyePosition;
uniform vec3 g_Tint; // {"material":"tint","default":"1 1 1"}
uniform float g_Opacity; // {"material":"opacity","default":1}

varying vec3 v_Normal;
varying vec3 v_World;
varying vec2 v_TexCoord;

void main() {
	vec3 normal = normalize(v_Normal);
	vec3 view = normalize(g_EyePosition - v_World);
	vec3 light = g_LightAmbientColor;
	for (int i = 0; i < 4; i++) {
		vec3 to = g_LightsPosition[i] - v_World;
		float distance = length(to);
		float reach = saturate(1.0 - distance / max(g_LightsColorRadius[i].w, 0.001));
		vec3 direction = to / max(distance, 0.001);
		float diffuse = saturate(dot(normal, direction));
		float highlight = pow(saturate(dot(normal, normalize(direction + view))), 24.0);
		light += g_LightsColorRadius[i].rgb * reach * (diffuse + highlight);
	}
	vec2 cell = floor(v_TexCoord * 4.0);
	float checker = mix(0.7, 1.0, mod(cell.x + cell.y, 2.0));
	gl_FragColor = vec4(g_Tint * checker * light, g_Opacity);
}
"""


def main():
    for folder in ("models", "materials", "shaders"):
        (ROOT / folder).mkdir(parents=True, exist_ok=True)

    cube = box((0.5, 0.5, 0.5))
    plate = box((1.2, 0.02, 0.8))
    post = box((0.08, 0.6, 0.08))
    write_v14(ROOT / "models" / "box.mdl", [(["materials/red.json", "materials/blue.json"], *cube)])
    write_v23(ROOT / "models" / "table.mdl", [
        (["materials/grey.json"], *plate),
        (["materials/green.json"], *post),
    ])
    write_v14(ROOT / "models" / "pane.mdl", [(["materials/glass.json"], *box((0.9, 0.6, 0.01)))])

    material("red", {"tint": "0.9 0.25 0.2"})
    material("blue", {"tint": "0.2 0.4 0.95"})
    material("grey", {"tint": "0.7 0.7 0.7"})
    material("green", {"tint": "0.3 0.8 0.35"})
    # blended: it is tested against depth but never writes it
    material("glass", {"tint": "0.6 0.9 1.0", "opacity": 0.45}, blending="translucent", cullmode="nocull")

    (ROOT / "shaders" / "microlit.vert").write_text(VERTEX)
    (ROOT / "shaders" / "microlit.frag").write_text(FRAGMENT)

    scene = {
        "camera": {"center": "0 0.35 0", "eye": "2.6 2.0 4.2", "up": "0 1 0"},
        "general": {
            "ambientcolor": "0.12 0.12 0.16", "bloom": False, "clearcolor": "0.03 0.04 0.07",
            "fov": 45, "nearz": 0.1, "farz": 100, "orthogonalprojection": None,
            "skylightcolor": "0.12 0.12 0.16",
        },
        "objects": [
            {"id": 1, "name": "warm light", "light": "point", "origin": "2 3 2.5", "color": "1 0.9 0.75",
             "intensity": 1.6, "radius": 9, "visible": True},
            {"id": 2, "name": "cool light", "light": "point", "origin": "-3 1.5 1", "color": "0.3 0.5 1",
             "intensity": 1.2, "radius": 7, "visible": True},
            {"id": 3, "name": "hidden light", "light": "point", "origin": "0 2 0", "color": "0 1 0",
             "intensity": 5, "radius": 20, "visible": False},
            # listed before the table it stands on and the box behind it: depth, not order, decides
            {"id": 10, "name": "red box", "model": "models/box.mdl", "origin": "-0.3 0.52 0.2",
             "angles": "0 0.5 0", "scale": "1 1 1", "visible": True},
            {"id": 11, "name": "blue box (second skin), behind", "model": "models/box.mdl", "skin": 1,
             "origin": "0.5 0.42 -0.5", "angles": "0 -0.3 0", "scale": "0.8 0.8 0.8", "visible": True},
            {"id": 12, "name": "table", "model": "models/table.mdl", "origin": "0 0 0", "visible": True},
            {"id": 13, "name": "small box on the red one", "model": "models/box.mdl", "skin": 1, "parent": 10,
             "origin": "0 0.75 0", "angles": "0.4 0.4 0", "scale": "0.4 0.4 0.4", "visible": True},
            {"id": 14, "name": "hidden box", "model": "models/box.mdl", "origin": "0 2 0", "visible": False},
            {"id": 15, "name": "pane in front", "model": "models/pane.mdl", "origin": "0.9 0.7 1.2",
             "angles": "0 0.35 0", "visible": True},
            {"id": 16, "name": "missing model: a group", "model": "models/none.mdl", "origin": "0 0 0",
             "visible": True},
        ],
    }
    (ROOT / "scene.json").write_text(json.dumps(scene, indent="\t") + "\n")
    (ROOT / "project.json").write_text(json.dumps({
        "file": "scene.json", "general": {"properties": {}},
        "title": "Conformance: models, lights and depth in a 3D scene", "type": "scene",
    }, indent="\t") + "\n")


if __name__ == "__main__":
    main()
