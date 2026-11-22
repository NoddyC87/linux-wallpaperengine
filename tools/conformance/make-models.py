#!/usr/bin/env python3
"""Writes the 3D micro-scenes (model-3d, camera-path, camera-layer): small compiled models, their
materials and shaders, and the scenes that place them in front of a perspective camera.

The model files are written by this script (a box and a plate; the container layout is simple
enough to write by hand); nothing here comes from Wallpaper Engine. Run it again after changing
the shapes.
"""
import json
import struct
from pathlib import Path

MICRO = Path(__file__).resolve().parent / "micro"
ROOT = MICRO / "model-3d"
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


def material(name, values, shader="microlit", **state):
    path = ROOT / "materials" / f"{name}.json"
    path.write_text(json.dumps({"passes": [{"shader": shader, "constantshadervalues": values, **state}]},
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
#if FOG_DIST
uniform vec3 g_FogDistanceColor;
uniform vec4 g_FogDistanceParams;
#endif
#if FOG_HEIGHT
uniform vec3 g_FogHeightColor;
uniform vec4 g_FogHeightParams;
#endif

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
	vec3 colour = g_Tint * checker * light;
#if FOG_HEIGHT
	float high = saturate((v_World.y - g_FogHeightParams.x) / g_FogHeightParams.y);
	colour = mix(colour, g_FogHeightColor, g_FogHeightParams.z + g_FogHeightParams.w * high * high);
#endif
#if FOG_DIST
	float far = saturate((length(g_EyePosition - v_World) - g_FogDistanceParams.x) / g_FogDistanceParams.y);
	colour = mix(colour, g_FogDistanceColor, g_FogDistanceParams.z + g_FogDistanceParams.w * far * far);
#endif
	gl_FragColor = vec4(colour, g_Opacity);
}
"""


SPRITE_VERTEX = """// Conformance probe: a sprite that faces the camera. Written for this project.
uniform mat4 g_ModelViewProjectionMatrix;
uniform vec3 g_ViewUp;
uniform vec3 g_ViewRight;

attribute vec3 a_Position;
attribute vec2 a_TexCoord;

varying vec2 v_TexCoord;

void main() {
	vec3 position = a_Position + (g_ViewRight * (a_TexCoord.x - 0.5) + g_ViewUp * (a_TexCoord.y - 0.5)) * 0.5;
	gl_Position = mul(vec4(position, 1.0), g_ModelViewProjectionMatrix);
	v_TexCoord = a_TexCoord;
}
"""

SPRITE_FRAGMENT = """// Conformance probe: a disc as strong as the layer's alpha. Written for this project.
uniform float g_Alpha;

varying vec2 v_TexCoord;

void main() {
	float disc = step(length(v_TexCoord - 0.5), 0.5);
	gl_FragColor = vec4(1.0, 0.85, 0.3, disc * g_Alpha);
}
"""


def write_assets():
    """The models, materials and shaders every 3D micro-scene uses, into ROOT."""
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
    write_v14(ROOT / "models" / "pane.mdl",
              [(["materials/glass.json", "materials/amber.json"], *box((0.9, 0.6, 0.01)))])

    material("red", {"tint": "0.9 0.25 0.2"})
    material("blue", {"tint": "0.2 0.4 0.95"})
    material("grey", {"tint": "0.7 0.7 0.7"})
    material("green", {"tint": "0.3 0.8 0.35"})
    # blended: it is tested against depth but never writes it
    material("glass", {"tint": "0.6 0.9 1.0", "opacity": 0.45}, blending="translucent", cullmode="nocull")
    material("amber", {"tint": "1.0 0.6 0.1", "opacity": 0.6}, blending="translucent", cullmode="nocull")
    material("disc", {}, shader="microsprite", blending="translucent", depthtest="disabled",
             depthwrite="disabled", cullmode="nocull")

    (ROOT / "shaders" / "microlit.vert").write_text(VERTEX)
    (ROOT / "shaders" / "microlit.frag").write_text(FRAGMENT)
    (ROOT / "shaders" / "microsprite.vert").write_text(SPRITE_VERTEX)
    (ROOT / "shaders" / "microsprite.frag").write_text(SPRITE_FRAGMENT)


LIGHTS = [
    {"id": 1, "name": "warm light", "light": "point", "origin": "2 3 2.5", "color": "1 0.9 0.75",
     "intensity": 1.6, "radius": 9, "visible": True},
    {"id": 2, "name": "cool light", "light": "point", "origin": "-3 1.5 1", "color": "0.3 0.5 1",
     "intensity": 1.2, "radius": 7, "visible": True},
]


def general(**more):
    return {
        "ambientcolor": "0.12 0.12 0.16", "bloom": False, "clearcolor": "0.03 0.04 0.07",
        "fov": 45, "nearz": 0.1, "farz": 100, "orthogonalprojection": None,
        "skylightcolor": "0.12 0.12 0.16", **more,
    }


def write_scene(scene, title):
    (ROOT / "scene.json").write_text(json.dumps(scene, indent="\t") + "\n")
    (ROOT / "project.json").write_text(json.dumps({
        "file": "scene.json", "general": {"properties": {}}, "title": title, "type": "scene",
    }, indent="\t") + "\n")


def model_scene():
    write_assets()
    write_scene({
        "camera": {"center": "0 0.35 0", "eye": "2.6 2.0 4.2", "up": "0 1 0"},
        "general": general(),
        "objects": LIGHTS + [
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
    }, "Conformance: models, lights and depth in a 3D scene")


def path_scene():
    """A camera that follows two paths, fog, panes sorted by distance and a sprite half hidden."""
    write_assets()
    (ROOT / "scripts").mkdir(exist_ok=True)
    (ROOT / "scripts" / "camera.json").write_text(json.dumps({"paths": [
        {"duration": 4, "name": "round the front", "transforms": [
            {"timestamp": 0, "eye": "-3 1.5 4.5", "center": "0 0.4 0", "up": "0 1 0"},
            {"timestamp": 4, "eye": "3 2.5 4.5", "center": "0 0.4 0", "up": "0 1 0"},
        ]},
        {"duration": 3, "name": "from above, three places", "transforms": [
            {"timestamp": 0, "eye": "0 5 3", "center": "0 0 0", "up": "0 1 0"},
            {"timestamp": 1, "eye": "1 5 2", "center": "0.3 0 0", "up": "0 1 0"},
            {"timestamp": 3, "eye": "2 3 1", "center": "0.3 0.3 0", "up": "0.2 1 0"},
        ]},
    ]}, indent="\t") + "\n")
    write_scene({
        # not used: the paths place the camera
        "camera": {"center": "0 0 0", "eye": "0 0 20", "up": "0 1 0", "paths": ["scripts/camera.json"]},
        "general": general(
            camerafade=True, transparentsorting=True,
            fogdistance=True, fogdistancecolor="0.5 0.55 0.7", fogdistancestart=4, fogdistanceend=9,
            fogdistancestartdensity=0, fogdistanceenddensity=0.9,
            fogheight=True, fogheightcolor="0.9 0.5 0.2", fogheightstart=0.9, fogheightend=1.6,
            fogheightstartdensity=0, fogheightenddensity=0.7,
        ),
        "objects": LIGHTS + [
            # the near pane is listed before the far one: sorting draws the far one first
            {"id": 20, "name": "near pane", "model": "models/pane.mdl", "origin": "0.2 0.7 1.6", "visible": True},
            {"id": 21, "name": "far pane", "model": "models/pane.mdl", "skin": 1, "origin": "-0.2 0.7 -1.4",
             "visible": True},
            {"id": 10, "name": "red box", "model": "models/box.mdl", "origin": "-0.3 0.52 0.2",
             "angles": "0 0.5 0", "visible": True},
            {"id": 12, "name": "table", "model": "models/table.mdl", "origin": "0 0 0", "visible": True},
            {"id": 22, "name": "tall box, far away in the fog", "model": "models/box.mdl", "skin": 1,
             "origin": "-1 1 -5", "scale": "1 2 1", "visible": True},
            {"id": 30, "name": "sprite behind the red box's edge", "sprite": "materials/disc.json",
             "origin": "-0.8 0.9 -0.6", "scale": "1.5 1.5 1.5", "visible": True},
            {"id": 31, "name": "sprite in the open", "sprite": "materials/disc.json", "origin": "1.6 1.3 0",
             "visible": True},
        ],
    }, "Conformance: camera paths, fade, fog, sorted panes and sprites")


def layer_scene():
    """A camera layer takes the camera over; another, hidden one, does not."""
    write_assets()
    write_scene({
        "camera": {"center": "0 0 0", "eye": "0 0 20", "up": "0 1 0"},
        "general": general(),
        "objects": LIGHTS + [
            {"id": 10, "name": "red box", "model": "models/box.mdl", "origin": "-0.3 0.52 0.2",
             "angles": "0 0.5 0", "visible": True},
            {"id": 12, "name": "table", "model": "models/table.mdl", "origin": "0 0 0", "visible": True},
            {"id": 40, "name": "rig", "origin": "0 0 0", "angles": "0 0.6 0", "visible": True},
            # looks down its own -z: from above and behind the rig's turn, tilted down, a wide view
            {"id": 41, "name": "camera on the rig", "camera": "", "parent": 40, "origin": "0 2.2 4",
             "angles": "-0.45 0 0.1", "fov": 70, "visible": True},
            {"id": 42, "name": "hidden camera, listed later", "camera": "", "origin": "0 10 0",
             "angles": "-1.57 0 0", "fov": 20, "visible": False},
        ],
    }, "Conformance: a camera layer")


def main():
    global ROOT
    for name, build in (("model-3d", model_scene), ("camera-path", path_scene), ("camera-layer", layer_scene)):
        ROOT = MICRO / name
        build()


if __name__ == "__main__":
    main()
