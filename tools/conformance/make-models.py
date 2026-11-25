#!/usr/bin/env python3
"""Writes the 3D micro-scenes (model-3d, camera-path, camera-layer, cursor-3d, script-model): small compiled models, their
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


CURSOR_BOX = """'use strict';
// the box under the pointer turns yellow and puts a marker where the pointer meets it
export function cursorEnter(event) {
	thisLayer.setMaterialProperty('tint', new Vec3(1, 0.9, 0.1));
	thisScene.getLayer('marker').origin = event.worldPosition;
}
export function update(value) { return value; }
"""

CURSOR_OTHER = """'use strict';
// not under the pointer: it must stay as it is
export function cursorEnter(event) { thisLayer.setMaterialProperty('tint', new Vec3(0, 1, 0)); }
export function update(value) { return value; }
"""

CURSOR_SCENE = """'use strict';
// the scene file leaves the camera far away: the script puts it in its place
export function init(value) {
	const camera = thisScene.getCameraTransforms();
	camera.eye = new Vec3(2.6, 2.0, 4.2);
	camera.center = new Vec3(0, 0.35, 0);
	thisScene.setCameraTransforms(camera);
	return value;
}
"""


def cursor_scene():
    """Cursor events in a 3D scene: the box the line of sight through the pointer meets."""
    write_assets()
    write_scene({
        "camera": {"center": "0 0 0", "eye": "0 0 20", "up": "0 1 0"},
        "general": general(camerashakespeed={"script": CURSOR_SCENE, "value": 3}),
        "objects": LIGHTS + [
            {"id": 10, "name": "red box", "model": "models/box.mdl", "origin": "-0.3 0.52 0.2",
             "angles": "0 0.5 0", "visible": {"script": CURSOR_BOX, "value": True}, "solid": True},
            {"id": 11, "name": "blue box", "model": "models/box.mdl", "skin": 1, "origin": "1.1 0.42 -0.5",
             "scale": "0.8 0.8 0.8", "visible": {"script": CURSOR_OTHER, "value": True}, "solid": True},
            {"id": 12, "name": "table", "model": "models/table.mdl", "origin": "0 0 0", "visible": True,
             "solid": False},
            {"id": 13, "name": "marker", "model": "models/box.mdl", "skin": 1, "origin": "0 -5 0",
             "scale": "0.12 0.12 0.12", "visible": True, "solid": False},
        ],
    }, "Conformance: cursor events in a 3D scene")


FLAT_VERTEX = """// Conformance probe: a model shaded by which way its faces look. Written for this project.
uniform mat4 g_ModelMatrix;
uniform mat4 g_ViewProjectionMatrix;

attribute vec3 a_Position;
attribute vec3 a_Normal;
attribute vec2 a_TexCoord;

varying vec3 v_Normal;
varying vec2 v_TexCoord;

void main() {
	gl_Position = mul(mul(vec4(a_Position, 1.0), g_ModelMatrix), g_ViewProjectionMatrix);
	v_Normal = a_Normal;
	v_TexCoord = a_TexCoord;
}
"""

FLAT_FRAGMENT = """// Conformance probe: a model shaded by which way its faces look. Written for this project.
uniform vec3 g_Tint; // {"material":"tint","default":"1 1 1"}

varying vec3 v_Normal;
varying vec2 v_TexCoord;

void main() {
	float shade = 0.55 + 0.45 * dot(normalize(v_Normal), normalize(vec3(0.5, 0.3, 0.8)));
	vec2 cell = floor(v_TexCoord * 4.0);
	float checker = mix(0.75, 1.0, mod(cell.x + cell.y, 2.0));
	gl_FragColor = vec4(g_Tint * shade * checker, 1.0);
}
"""

SCRIPT_MODEL = """'use strict';
// models built by a script: one shown twice (with depth and without), one whose numbers change
// every frame, one replaced by other shapes after half a second
const red = engine.registerAsset('materials/paintred.json', true);
const blue = engine.registerAsset('materials/paintblue.json', true);
const green = engine.registerAsset('materials/paintgreen.json', true);

// a pyramid: every vertex as texture coordinate, position, normal
function pyramid(s, h) {
	const tip = [0, h, 0];
	const base = [[-s, 0, s], [s, 0, s], [s, 0, -s], [-s, 0, -s]];
	const out = [];
	const face = (a, b, c, normal) => {
		[[a, 0, 0], [b, 1, 0], [c, 0.5, 1]].forEach(([p, u, v]) => out.push(u, v, p[0], p[1], p[2], ...normal));
	};
	const slope = s / Math.hypot(s, h), rise = h / Math.hypot(s, h);
	face(base[0], base[1], tip, [0, slope, rise]);
	face(base[1], base[2], tip, [rise, slope, 0]);
	face(base[2], base[3], tip, [0, slope, -rise]);
	face(base[3], base[0], tip, [-rise, slope, 0]);
	face(base[0], base[2], base[1], [0, -1, 0]);
	face(base[0], base[3], base[2], [0, -1, 0]);
	return new Float32Array(out);
}

const BARS = 5;
const barNumbers = new Float32Array(BARS * 4 * 8);
function bars(time) {
	for (let i = 0; i < BARS; i++) {
		const x = (i - BARS / 2) * 50, height = 90 + 70 * Math.sin(time * 3 + i);
		[[x, 0, 0, 0], [x + 40, 0, 1, 0], [x + 40, height, 1, 1], [x, height, 0, 1]].forEach(([px, py, u, v], corner) => {
			barNumbers.set([px, py, 0, 0, 0, 1, u, v], (i * 4 + corner) * 8);
		});
	}
	return barNumbers;
}

let pyramidModel, turning, barModel, swapModel, failures = '';
export function init(value) {
	pyramidModel = thisScene.createModelData({
		shapes: [{
			vertexBuffer: pyramid(110, 190),
			vertexFormat: [IModelData.UV, IModelData.POSITION, IModelData.NORMAL],
			material: red
		}],
		boundingBoxMins: new Vec3(-110, 0, -110),
		boundingBoxMaxs: new Vec3(110, 190, 110)
	});
	turning = thisScene.createLayer({ name: 'pyramid with depth', model: pyramidModel, origin: new Vec3(260, 120, 0), perspective: true });
	turning.angles = new Vec3(25, 30, 0);
	const flat = thisScene.createLayer({ name: 'pyramid without depth', model: pyramidModel, origin: '260 420 0' });
	flat.angles = new Vec3(25, 30, 0);

	const indices = new Uint16Array(BARS * 6);
	for (let i = 0; i < BARS; i++) {
		indices.set([i * 4, i * 4 + 1, i * 4 + 2, i * 4, i * 4 + 2, i * 4 + 3], i * 6);
	}
	barModel = thisScene.createModelData({
		shapes: [{
			vertexBuffer: bars(0), indexBuffer: indices,
			vertexFormat: [IModelData.POSITION, IModelData.NORMAL, IModelData.UV],
			material: green, isVertexBufferDynamic: true
		}]
	});
	thisScene.createLayer({ name: 'bars', model: barModel, origin: '660 200 0' });

	// a triangle of three plain vertices...
	swapModel = thisScene.createModelData({
		vertexBuffer: new Float32Array([-100, -80, 0, 0, 0, 1, 0, 0, 100, -80, 0, 0, 0, 1, 1, 0, 0, 100, 0, 0, 0, 1, 0.5, 1]),
		vertexFormat: [IModelData.POSITION, IModelData.NORMAL, IModelData.UV],
		material: blue
	});
	thisScene.createLayer({ name: 'replaced', model: swapModel, origin: '1040 360 0' });
	// ...that becomes a square and a smaller triangle of another colour
	engine.setTimeout(() => {
		swapModel.replaceData([
			{
				vertexBuffer: new Float32Array([-90, -90, 0, 0, 0, 1, 0, 0, 90, -90, 0, 0, 0, 1, 1, 0, 90, 90, 0, 0, 0, 1, 1, 1, -90, 90, 0, 0, 0, 1, 0, 1]),
				indexBuffer: new Uint16Array([0, 1, 2, 0, 2, 3])
			},
			{
				vertexBuffer: new Float32Array([-60, 110, 0, 0, 0, 1, 0, 0, 60, 110, 0, 0, 0, 1, 1, 0, 0, 200, 0, 0, 0, 1, 0.5, 1]),
				vertexFormat: [IModelData.POSITION, IModelData.NORMAL, IModelData.UV],
				material: red
			}
		]);
	}, 500);

	// what must be refused
	try { swapModel.applyData({ vertexBuffer: new Float32Array(24) }); failures += 'static '; } catch (error) { }
	try { barModel.applyData({ vertexBuffer: new Float32Array(BARS * 4 * 8 + 8) }); failures += 'grown '; } catch (error) { }
	try { thisScene.createModelData({ vertexBuffer: new Float32Array(7), vertexFormat: [IModelData.POSITION], material: red }); failures += 'ragged '; } catch (error) { }
	if (failures !== '') {
		console.error('accepted what it should refuse: ' + failures);
	}
	return value;
}

export function update(value) {
	barModel.applyData({ vertexBuffer: bars(engine.runtime) });
	return value;
}

// the pointer rests on the pyramid with depth: it turns yellow
export function cursorEnter(event) {
	turning.getMaterial(0).tint = failures === '' ? new Vec3(1, 0.85, 0.1) : new Vec3(1, 0, 1);
}
"""


def script_scene():
    """A flat scene whose script builds its models."""
    for folder in ("materials", "shaders"):
        (ROOT / folder).mkdir(parents=True, exist_ok=True)
    (ROOT / "shaders" / "microflat.vert").write_text(FLAT_VERTEX)
    (ROOT / "shaders" / "microflat.frag").write_text(FLAT_FRAGMENT)
    for name, tint in (("paintred", "0.9 0.3 0.25"), ("paintblue", "0.25 0.45 0.95"), ("paintgreen", "0.3 0.8 0.4")):
        material(name, {"tint": tint}, shader="microflat", cullmode="normal")
    write_scene({
        "camera": {"center": "0 0 -1", "eye": "0 0 0", "up": "0 1 0"},
        "general": {
            "ambientcolor": "0.3 0.3 0.3", "bloom": False, "clearcolor": "0.05 0.06 0.1",
            "cameraparallax": False, "camerashakespeed": {"script": SCRIPT_MODEL, "value": 3},
            "perspectiveoverridefov": 50,
            "orthogonalprojection": {"width": 1280, "height": 720}, "skylightcolor": "0.3 0.3 0.3",
        },
        "objects": [
            # two squares turned about the vertical: the first is drawn with depth, the second flat
            {"id": 1, "name": "square with depth", "image": "models/util/solidlayer.json", "size": "150 150",
             "origin": "900 620 0", "angles": "0 1.0 0", "color": "0.85 0.6 0.2", "perspective": True,
             "visible": True, "solid": False},
            {"id": 2, "name": "square without depth", "image": "models/util/solidlayer.json", "size": "150 150",
             "origin": "1120 620 0", "angles": "0 1.0 0", "color": "0.85 0.6 0.2", "visible": True,
             "solid": False},
        ],
    }, "Conformance: models built by a script")


def lights_scene():
    """The newer lights (point, spot, tube, directional) on Wallpaper Engine's own lit material."""
    write_assets()
    # the shader is Wallpaper Engine's, read from its install when the scene runs
    for name, tint, rough, metal in (("litgrey", "0.75 0.75 0.75", 0.6, 0), ("litred", "0.9 0.3 0.25", 0.35, 0),
                                     ("litmetal", "0.9 0.75 0.4", 0.3, 1)):
        (ROOT / "materials" / f"{name}.json").write_text(json.dumps({"passes": [{
            "shader": "generic4", "combos": {"LIGHTING": 1},
            "constantshadervalues": {"color": tint, "roughness": rough, "metallic": metal},
            "textures": [None],
        }]}, indent="\t") + "\n")
    write_v23(ROOT / "models" / "floor.mdl", [(["materials/litgrey.json"], *box((3.0, 0.02, 2.2)))])
    write_v14(ROOT / "models" / "litbox.mdl", [(["materials/litred.json", "materials/litmetal.json"], *box((0.4, 0.4, 0.4)))])
    write_scene({
        "camera": {"center": "0 0.3 0", "eye": "0.5 3.4 5.2", "up": "0 1 0"},
        "general": general(
            ambientcolor="0.03 0.03 0.04", skylightcolor="0.05 0.05 0.07",
            # room for two point lights: the third, farthest one is left out
            lightconfig={"point": 2, "spot": 1, "tube": 1, "directional": 1},
        ),
        "objects": [
            {"id": 1, "name": "point, warm", "light": "lpoint", "origin": "-2 0.8 1.2", "color": "1 0.6 0.2",
             "intensity": 3, "radius": 3, "exponent": 2, "visible": True},
            {"id": 2, "name": "point, far away: left out", "light": "lpoint", "origin": "0 1 -30",
             "color": "0 1 0", "intensity": 50, "radius": 60, "visible": True},
            {"id": 3, "name": "point, blue", "light": "lpoint", "origin": "2.2 0.6 1.4", "color": "0.2 0.4 1",
             "intensity": 3, "radius": 2.5, "exponent": 1, "visible": True},
            {"id": 4, "name": "point, hidden", "light": "lpoint", "origin": "0 1 1", "color": "1 0 1",
             "intensity": 9, "radius": 9, "visible": False},
            # shines straight down (its own -z turned to -y) onto the floor behind the boxes
            {"id": 5, "name": "spot", "light": "lspot", "origin": "0 2.5 -1", "angles": "-1.5708 0 0",
             "color": "1 1 1", "intensity": 4, "radius": 6, "innercone": 18, "outercone": 30, "visible": True},
            {"id": 6, "name": "tube along the front", "light": "ltube", "origin": "-1.2 0.25 1.9",
             "controlpoint": "2.4 0 0", "color": "0.3 1 0.5", "intensity": 2, "radius": 1.6, "visible": True},
            # from the upper right, faint
            {"id": 7, "name": "directional", "light": "ldirectional", "origin": "0 5 0",
             "angles": "-0.9 0.8 0", "color": "0.6 0.6 0.8", "intensity": 1.5, "visible": True},
            {"id": 10, "name": "floor", "model": "models/floor.mdl", "origin": "0 0 0", "visible": True},
            {"id": 11, "name": "red box", "model": "models/litbox.mdl", "origin": "-1.1 0.42 0",
             "angles": "0 0.4 0", "visible": True},
            {"id": 12, "name": "metal box", "model": "models/litbox.mdl", "skin": 1, "origin": "1.1 0.42 0",
             "angles": "0 -0.5 0", "visible": True},
        ],
    }, "Conformance: point, spot, tube and directional lights")


def lit_assets():
    """A floor and boxes with Wallpaper Engine's own lit material (read from its install)."""
    write_assets()
    for name, tint, rough, metal in (("litgrey", "0.75 0.75 0.75", 0.6, 0), ("litred", "0.9 0.3 0.25", 0.35, 0),
                                     ("litmetal", "0.9 0.75 0.4", 0.3, 1)):
        (ROOT / "materials" / f"{name}.json").write_text(json.dumps({"passes": [{
            "shader": "generic4", "combos": {"LIGHTING": 1},
            "constantshadervalues": {"color": tint, "roughness": rough, "metallic": metal},
            "textures": [None],
        }]}, indent="\t") + "\n")
    write_v23(ROOT / "models" / "floor.mdl", [(["materials/litgrey.json"], *box((3.0, 0.02, 2.2)))])
    write_v14(ROOT / "models" / "litbox.mdl", [(["materials/litred.json", "materials/litmetal.json"], *box((0.4, 0.4, 0.4)))])


SHADOW_OBJECTS = [
    {"id": 10, "name": "floor", "model": "models/floor.mdl", "origin": "0 0 0", "visible": True},
    {"id": 11, "name": "red box", "model": "models/litbox.mdl", "origin": "-1.1 0.42 0", "angles": "0 0.4 0",
     "visible": True},
    {"id": 12, "name": "metal box", "model": "models/litbox.mdl", "skin": 1, "origin": "1.1 0.42 0",
     "angles": "0 -0.5 0", "visible": True},
    {"id": 13, "name": "box in the air that casts no shadow", "model": "models/litbox.mdl", "origin": "0 1.5 0.6",
     "scale": "0.5 0.5 0.5", "castshadow": False, "visible": True},
    {"id": 14, "name": "small box in the air", "model": "models/litbox.mdl", "skin": 1, "origin": "0 1.1 -0.6",
     "scale": "0.5 0.5 0.5", "visible": True},
]


def shadow_scene(lightconfig, lights, title):
    lit_assets()
    write_scene({
        "camera": {"center": "0 0.3 0", "eye": "0.5 3.4 5.2", "up": "0 1 0"},
        "general": general(ambientcolor="0.04 0.04 0.05", skylightcolor="0.06 0.06 0.08", lightconfig=lightconfig),
        "objects": lights + SHADOW_OBJECTS,
    }, title)


def spot_shadow_scene():
    """A spot light with a shadow from the left, and one that shines a picture onto the floor."""
    shadow_scene({"spot": 2, "spotshadow": 1, "spotcookie": 1}, [
        {"id": 1, "name": "spot with a shadow", "light": "lspot", "origin": "-3.5 3 1.5",
         "angles": "-0.75 -1.1 0", "color": "1 0.95 0.85", "intensity": 6, "radius": 12, "innercone": 25,
         "outercone": 35, "castshadow": True, "visible": True},
        {"id": 2, "name": "spot with a cookie, straight down", "light": "lspot", "origin": "1.6 2.5 1.2",
         "angles": "-1.5708 0 0", "color": "0.4 0.7 1", "intensity": 8, "radius": 6, "innercone": 20,
         "outercone": 28, "usecookie": True, "cookie": "cookie/flashlight1", "visible": True},
    ], "Conformance: a spot light's shadow and a spot light's cookie")


def sun_shadow_scene():
    """A directional light with shadows in three ranges."""
    shadow_scene({"directional": 1, "directionalshadow": 1}, [
        {"id": 1, "name": "sun from the upper right", "light": "ldirectional", "origin": "0 5 0",
         "angles": "-0.9 0.8 0", "color": "1 0.95 0.9", "intensity": 2.5, "castshadow": True,
         "cascadedistance0": 3, "cascadedistance1": 8, "cascadedistance2": 30, "visible": True},
    ], "Conformance: a directional light's shadows")


def point_shadow_scene():
    """A point light between the boxes: shadows on every side."""
    shadow_scene({"point": 2, "pointshadow": 1}, [
        {"id": 1, "name": "point with shadows", "light": "lpoint", "origin": "0 0.9 0.3", "color": "1 0.9 0.7",
         "intensity": 5, "radius": 7, "castshadow": True, "visible": True},
        {"id": 2, "name": "point without", "light": "lpoint", "origin": "0 2.5 3", "color": "0.2 0.3 0.6",
         "intensity": 2, "radius": 8, "visible": True},
    ], "Conformance: a point light's shadows")


def volumetrics_scene():
    """Lights that show in the air: a spot light whose beam the boxes cut into, and a point light."""
    shadow_scene({"spot": 1, "spotshadow": 1, "point": 1, "pointshadow": 1}, [
        {"id": 1, "name": "beam from the left", "light": "lspot", "origin": "-3.5 3 1.5",
         "angles": "-0.75 -1.1 0", "color": "1 0.9 0.7", "intensity": 5, "radius": 9, "innercone": 14,
         "outercone": 22, "castshadow": True, "castvolumetrics": True, "density": 6,
         "volumetricsexponent": 1, "visible": True},
        {"id": 2, "name": "glowing point on the right", "light": "lpoint", "origin": "1.9 0.7 1.3",
         "color": "0.3 0.6 1", "intensity": 3, "radius": 2.2, "castshadow": True, "castvolumetrics": True,
         "density": 4, "volumetricsexponent": 2, "visible": True},
    ], "Conformance: lights that show in the air")


def reflection_scene():
    """A floor that mirrors what stands on it."""
    lit_assets()
    (ROOT / "materials" / "mirror.json").write_text(json.dumps({"passes": [{
        "shader": "generic4", "combos": {"LIGHTING": 1, "REFLECTION": 1},
        "constantshadervalues": {"color": "0.35 0.35 0.4", "roughness": 0.15, "metallic": 0.6, "reflectivity": 1},
        "textures": [None],
    }]}, indent="\t") + "\n")
    write_v23(ROOT / "models" / "mirrorfloor.mdl", [(["materials/mirror.json"], *box((3.0, 0.02, 2.2)))])
    write_scene({
        "camera": {"center": "0 0.3 0", "eye": "0.5 1.6 5.6", "up": "0 1 0"},
        "general": general(ambientcolor="0.25 0.25 0.3", skylightcolor="0.3 0.3 0.35",
                           lightconfig={"point": 1}),
        "objects": [
            {"id": 1, "name": "light", "light": "lpoint", "origin": "0 3 3", "color": "1 1 1", "intensity": 4,
             "radius": 12, "visible": True},
            {"id": 10, "name": "mirroring floor", "model": "models/mirrorfloor.mdl", "origin": "0 0 0",
             "visible": True},
        ] + [o for o in SHADOW_OBJECTS if o["id"] in (11, 12, 14)],
    }, "Conformance: a mirroring floor")


PUPPET_VERTEX = """// Conformance probe: a puppet's mesh. Written for this project.
uniform mat4 g_ModelViewProjectionMatrix;

attribute vec3 a_Position;
attribute vec2 a_TexCoord;

varying vec2 v_TexCoord;

void main() {
	gl_Position = mul(vec4(a_Position, 1.0), g_ModelViewProjectionMatrix);
	v_TexCoord = a_TexCoord;
}
"""

PUPPET_FRAGMENT = """// Conformance probe: stripes along a puppet's mesh. Written for this project.
uniform vec3 g_Tint; // {"material":"tint","default":"1 1 1"}

varying vec2 v_TexCoord;

void main() {
	float stripe = mix(0.6, 1.0, mod(floor(v_TexCoord.y * 8.0) + floor(v_TexCoord.x * 2.0), 2.0));
	gl_FragColor = vec4(g_Tint * stripe, 1.0);
}
"""


def write_puppet(path, mode, events=(), physics=None, boxes=False, shake=False):
    """A strip of nine rows of vertices on a chain of three bones that sways once a second;
    `events` are (frame, name) pairs scripts are told about. `physics` gives bones settings to
    move on their own (bone number: settings), `boxes` a hit box per bone, and `shake` makes the
    animation move the root bone from side to side instead of bending the others."""
    import math
    width, height, rows = 80.0, 400.0, 9
    joints = [-200.0, -66.0, 67.0]  # where each bone starts, from the bottom
    vertices = b""
    for row in range(rows):
        y = -height / 2 + height * row / (rows - 1)
        # every vertex hangs on the bone it lies in and, towards its end, on the next one
        bone = max(i for i in range(3) if y >= joints[i] - 1e-3)
        end = joints[bone + 1] if bone < 2 else height / 2
        share = (y - joints[bone]) / (end - joints[bone]) if bone < 2 else 0.0
        for x, u in ((-width / 2, 0.0), (width / 2, 1.0)):
            vertices += struct.pack("<3f", x, y, 0.0)
            vertices += struct.pack("<4I", bone, min(bone + 1, 2), 0, 0)
            vertices += struct.pack("<4f", 1.0 - share * 0.5, share * 0.5, 0.0, 0.0)
            vertices += struct.pack("<2f", u, 1.0 - row / (rows - 1))
    indices = []
    for row in range(rows - 1):
        a = row * 2
        indices += [a, a + 1, a + 3, a, a + 3, a + 2]
    index_data = struct.pack(f"<{len(indices)}H", *indices)

    out = b"MDLV0017\0" + struct.pack("<III", 0, 1, 1) + b"materials/puppet.json\0" + struct.pack("<I", 0)
    out += struct.pack("<6f", -width / 2, -height / 2, 0, width / 2, height / 2, 0)
    out += struct.pack("<I", 0x1 | 0x800000 | 0x1000000 | 0x8) + blob(vertices) + blob(index_data)

    def section(tag, body):
        nonlocal out
        out += tag.encode() + b"\0"
        out += struct.pack("<I", len(out) + 4 + len(body)) + body

    skeleton = struct.pack("<I", 3)
    for i, name in enumerate(("root", "middle", "tip")):
        local = joints[i] - (joints[i - 1] if i else 0.0)
        matrix = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, local, 0, 1]
        skeleton += name.encode() + b"\0" + struct.pack("<II", 1, i - 1 if i else 0xffffffff)
        settings = json.dumps((physics or {}).get(i, {})) if physics and i in physics else ""
        skeleton += struct.pack("<I", 64) + struct.pack("<16f", *matrix) + settings.encode() + b"\0"
    skeleton += struct.pack("<HBI", 0, 0, 0)
    # no lookup tables or chains; then a box per bone around its part of the strip
    skeleton += struct.pack("<HH", 0, 0)
    if boxes:
        skeleton += struct.pack("<B", 1)
        for i in range(3):
            end = joints[i + 1] if i < 2 else height / 2
            middle, length = (joints[i] + end) / 2, end - joints[i]
            skeleton += struct.pack("<3f", width, length, 10.0)
            skeleton += struct.pack("<16f", 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, middle, 0, 1)
    else:
        skeleton += struct.pack("<B", 0)
    skeleton += struct.pack("<B", 0)
    section("MDLS0002", skeleton)

    frames = 30
    animation = struct.pack("<I", 1) + struct.pack("<Q", 7) + b"sway\0" + mode.encode() + b"\0"
    animation += struct.pack("<fIII", 30.0, frames, 0, 3)
    for i in range(3):
        track = b""
        for frame in range(frames + 1):
            turn = 0.35 * math.sin(math.pi * frame / frames) * (1 if i else 0)
            local = joints[i] - (joints[i - 1] if i else 0.0)
            side = 0.0
            if shake:
                turn = 0.0
                side = 60 * math.sin(2 * math.pi * frame / frames) if i == 0 else 0.0
            track += struct.pack("<9f", side, local, 0, 0, 0, turn, 1, 1, 1)
        animation += struct.pack("<I", 0) + blob(track)
    animation += struct.pack("<IBB", 0, 0, 0) + struct.pack("<I", len(events))
    for frame, name in events:
        animation += struct.pack("<I", frame) + name.encode() + b"\0"
    section("MDLA0004", animation)
    path.write_bytes(out + b"\0")


def puppet_scene():
    """Puppets: a mesh moved by its bones, with animations at different rates and strengths."""
    for folder in ("models", "materials", "shaders"):
        (ROOT / folder).mkdir(parents=True, exist_ok=True)
    (ROOT / "shaders" / "micropuppet.vert").write_text(PUPPET_VERTEX)
    (ROOT / "shaders" / "micropuppet.frag").write_text(PUPPET_FRAGMENT)
    material("puppet", {"tint": "0.9 0.75 0.3"}, shader="micropuppet", blending="translucent", cullmode="nocull",
             depthtest="disabled", depthwrite="disabled")
    for name, mode in (("strip", "loop"), ("mirror", "mirror"), ("once", "single")):
        write_puppet(ROOT / "models" / f"{name}_puppet.mdl", mode)
        (ROOT / "models" / f"{name}.json").write_text(json.dumps(
            {"material": "materials/puppet.json", "puppet": f"models/{name}_puppet.mdl"}, indent="\t") + "\n")

    def layer(i, name, model, x, layers):
        return {"id": i, "name": name, "image": f"models/{model}.json", "origin": f"{x} 360 0", "scale": "1 1 1",
                "angles": "0 0 0", "size": "300 440", "visible": True, "animationlayers": layers}

    def playing(i, **more):
        return {"id": i, "animation": 7, "name": "sway", "rate": 1.0, "blend": 1.0, "additive": False,
                "visible": True, **more}

    write_scene({
        "camera": {"center": "0 0 -1", "eye": "0 0 0", "up": "0 1 0"},
        "general": {
            "ambientcolor": "0.3 0.3 0.3", "bloom": False, "clearcolor": "0.05 0.06 0.1", "cameraparallax": False,
            "orthogonalprojection": {"width": 1280, "height": 720}, "skylightcolor": "0.3 0.3 0.3",
        },
        "objects": [
            layer(1, "at rest: no animation plays", "strip", 140, []),
            layer(2, "swaying, starting again every second", "strip", 340, [playing(20)]),
            layer(3, "half as fast", "strip", 540, [playing(21, rate=0.5)]),
            layer(4, "half as strong", "strip", 740, [playing(22, blend=0.5)]),
            layer(5, "twice: the second on top of the first", "strip", 940,
                  [playing(23), playing(24, additive=True)]),
            layer(6, "an animation that is hidden, and one that stops at its end", "once", 1140,
                  [playing(25, visible=False), playing(26, rate=3.0)]),
        ],
    }, "Conformance: puppets moved by their bones")


SCRIPT_PUPPETS = """'use strict';
// Scripts driving puppets: layers made, paused, played once and destroyed; bones turned; animation
// events and ended callbacks. Anything that does not answer as expected shows the magenta square.
let failures = '';
function expect(what, value, wanted) {
	if (Math.abs(value - wanted) > 1e-3) {
		failures += what + ' is ' + value + ', not ' + wanted + '; ';
	}
}

export function init(value) {
	const fading = thisScene.getLayer('made by a script, fading in');
	const made = fading.createAnimationLayer({ animation: 'sway', blendin: true, blendtime: 0.5 });
	expect('layers after one is made', fading.getAnimationLayerCount(), 1);
	expect('frames', made.frameCount, 30);
	expect('frames a second', made.fps, 30);
	expect('seconds', made.duration, 1);
	expect('playing', made.isPlaying() ? 1 : 0, 1);

	const bent = thisScene.getLayer('bent by a script');
	expect('bones', bent.getBoneCount(), 3);
	expect('the tip', bent.getBoneIndex('tip'), 2);
	expect('the parent of the tip', bent.getBoneParentIndex('tip'), 1);
	expect('no such bone', bent.getBoneIndex('none'), -1);
	expect('the middle bone starts at', bent.getLocalBoneOrigin('middle').y, 134);
	bent.setLocalBoneAngles('middle', new Vec3(0, 0, 25));
	bent.setLocalBoneAngles(2, new Vec3(0, 0, -40));
	expect('the middle bone turned by', bent.getLocalBoneAngles('middle').z, 25);
	const extra = bent.createAnimationLayer('sway');
	expect('destroyed', bent.destroyAnimationLayer(extra) ? 1 : 0, 1);
	expect('layers after destroying', bent.getAnimationLayerCount(), 0);

	const held = thisScene.getLayer('held on frame 15');
	const still = held.createAnimationLayer('sway');
	still.setFrame(15);
	still.pause();
	expect('the frame it was put on', still.getFrame(), 15);

	const once = thisScene.getLayer('played once at twice the speed');
	const single = once.playSingleAnimation('sway', { rate: 2 });
	single.addEndedCallback(() => {
		thisScene.getLayer('ended marker').visible = true;
	});

	const told = thisScene.getLayer('told of an event at frame 12');
	expect("the scene's layer by its name", told.getAnimationLayer('sway').rate, 1);
	expect("the scene's layer by its number", told.getAnimationLayer(0).frameCount, 30);
	return value;
}

export function update(value) {
	thisScene.getLayer('failure marker').visible = failures !== '';
	if (failures !== '') {
		console.log(failures);
		failures = '';
	}
	return value;
}
"""

SCRIPT_EVENTS = """'use strict';
// shows the marker when the animation passes its event
export function animationEvent(event, layer) {
	if (event.name === 'kick' && event.frame === 12 && layer.name === 'sway') {
		thisScene.getLayer('event marker').visible = true;
	}
}
"""


def puppet_script_scene():
    """Puppets driven by scripts."""
    for folder in ("models", "materials", "shaders"):
        (ROOT / folder).mkdir(parents=True, exist_ok=True)
    (ROOT / "shaders" / "micropuppet.vert").write_text(PUPPET_VERTEX)
    (ROOT / "shaders" / "micropuppet.frag").write_text(PUPPET_FRAGMENT)
    material("puppet", {"tint": "0.9 0.75 0.3"}, shader="micropuppet", blending="translucent", cullmode="nocull",
             depthtest="disabled", depthwrite="disabled")
    write_puppet(ROOT / "models" / "strip_puppet.mdl", "loop", events=[(12, "kick")])
    (ROOT / "models" / "strip.json").write_text(json.dumps(
        {"material": "materials/puppet.json", "puppet": "models/strip_puppet.mdl"}, indent="\t") + "\n")

    def layer(i, name, x, layers=(), **more):
        return {"id": i, "name": name, "image": "models/strip.json", "origin": f"{x} 360 0", "scale": "1 1 1",
                "angles": "0 0 0", "size": "300 440", "visible": True, "animationlayers": list(layers), **more}

    def marker(i, name, x, colour, **more):
        return {"id": i, "name": name, "image": "models/util/solidlayer.json", "size": "60 60",
                "origin": f"{x} 660 0", "color": colour, "visible": False, **more}

    write_scene({
        "camera": {"center": "0 0 -1", "eye": "0 0 0", "up": "0 1 0"},
        "general": {
            "ambientcolor": "0.3 0.3 0.3", "bloom": False, "clearcolor": "0.05 0.06 0.1", "cameraparallax": False,
            "orthogonalprojection": {"width": 1280, "height": 720}, "skylightcolor": "0.3 0.3 0.3",
        },
        "objects": [
            layer(1, "made by a script, fading in", 140,
                  origin={"script": SCRIPT_PUPPETS, "value": "140 360 0"}),
            layer(2, "bent by a script", 340),
            layer(3, "held on frame 15", 540),
            layer(4, "played once at twice the speed", 740),
            layer(5, "told of an event at frame 12", 940,
                  [{"id": 50, "animation": 7, "name": "sway", "rate": 1.0, "blend": 1.0, "visible": True}],
                  scale={"script": SCRIPT_EVENTS, "value": "1 1 1"}),
            marker(10, "ended marker", 740, "0.3 0.9 0.4"),
            marker(11, "event marker", 940, "0.3 0.6 1.0"),
            marker(12, "failure marker", 1180, "1 0 1"),
        ],
    }, "Conformance: puppets driven by scripts")


SCRIPT_PHYSICS = """'use strict';
// a push to the swinging end once the scene has settled; the pointer rests on the middle bone's box
let pushed = false;
let frames = 0;
export function update(value) {
	frames++;
	if (!pushed && frames === 3) {
		thisLayer.applyBonePhysicsImpulse('tip', new Vec3(900, 0, 0), new Vec3(0, 0, 0));
		pushed = true;
	}
	return value;
}
export function cursorEnter(event) {
	if (event.hitBox === 'middle') {
		thisScene.getLayer('hit box marker').visible = true;
	}
}
"""

# the tip swings: a spring with some friction (setting names as Wallpaper Engine's editor stores them)
SWING = {"r": True, "se": True, "rs": 60, "rf": 15, "ri": 0, "raz": True, "tp": "0 133 0", "tm": 100}


def puppet_physics_scene():
    """Puppets whose bones move on their own: lagging behind, pulled by gravity, pushed by a script;
    and the bone boxes cursor events name."""
    for folder in ("models", "materials", "shaders"):
        (ROOT / folder).mkdir(parents=True, exist_ok=True)
    (ROOT / "shaders" / "micropuppet.vert").write_text(PUPPET_VERTEX)
    (ROOT / "shaders" / "micropuppet.frag").write_text(PUPPET_FRAGMENT)
    material("puppet", {"tint": "0.9 0.75 0.3"}, shader="micropuppet", blending="translucent", cullmode="nocull",
             depthtest="disabled", depthwrite="disabled")
    puppets = {
        "still": dict(shake=True),
        "trailing": dict(shake=True, physics={1: SWING, 2: SWING}),
        "hanging": dict(physics={2: {**SWING, "rs": 5, "ge": True, "gd": "1 -1 0", "m": 100}}),
        "pushed": dict(physics={2: SWING}, boxes=True),
    }
    for name, options in puppets.items():
        write_puppet(ROOT / "models" / f"{name}_puppet.mdl", "loop", **options)
        (ROOT / "models" / f"{name}.json").write_text(json.dumps(
            {"material": "materials/puppet.json", "puppet": f"models/{name}_puppet.mdl"}, indent="\t") + "\n")

    def layer(i, name, model, x, layers=(), **more):
        return {"id": i, "name": name, "image": f"models/{model}.json", "origin": f"{x} 360 0", "scale": "1 1 1",
                "angles": "0 0 0", "size": "300 440", "visible": True, "animationlayers": list(layers), **more}

    def shaking(i):
        return [{"id": i, "animation": 7, "name": "shake", "rate": 1.0, "blend": 1.0, "visible": True}]
    write_scene({
        "camera": {"center": "0 0 -1", "eye": "0 0 0", "up": "0 1 0"},
        "general": {
            "ambientcolor": "0.3 0.3 0.3", "bloom": False, "clearcolor": "0.05 0.06 0.1", "cameraparallax": False,
            "orthogonalprojection": {"width": 1280, "height": 720}, "skylightcolor": "0.3 0.3 0.3",
        },
        "objects": [
            layer(1, "shaken, stiff", "still", 200, shaking(30)),
            layer(2, "shaken, the upper bones trail behind", "trailing", 480, shaking(31)),
            layer(3, "the end pulled down and to the right", "hanging", 760),
            layer(4, "the end pushed by a script", "pushed", 1040, solid=True,
                  origin={"script": SCRIPT_PHYSICS, "value": "1040 360 0"}),
            {"id": 10, "name": "hit box marker", "image": "models/util/solidlayer.json", "size": "60 60",
             "origin": "1180 660 0", "color": "0.3 0.9 0.4", "visible": False},
        ],
    }, "Conformance: puppet bones that move on their own")


def write_column(path):
    """A column of three blocks stacked on a chain of three bones, version 23 with bone numbers
    and weights; one animation bends it to and fro, with fades in and out."""
    import math
    stride_flags = POSITION | NORMAL | 0x800000 | 0x1000000 | TEXCOORD
    vertices, indices = b"", []
    for bone in range(3):
        base = len(vertices) // (3 * 4 + 3 * 4 + 16 + 16 + 8)
        block, block_indices = box((0.25, 0.25, 0.25))
        for x, y, z, nx, ny, nz, u, v in block:
            vertices += struct.pack("<6f", x, y + 0.25 + bone * 0.5, z, nx, ny, nz)
            vertices += struct.pack("<4I", bone, 0, 0, 0) + struct.pack("<4f", 1, 0, 0, 0) + struct.pack("<2f", u, v)
        indices += [base + i for i in block_indices]
    index_data = struct.pack(f"<{len(indices)}H", *indices)
    out = b"MDLV0023\0" + struct.pack("<III", 0, 1, 1) + b"materials/orange.json\0" + struct.pack("<I", 0)
    out += struct.pack("<6f", -0.25, 0, -0.25, 0.25, 1.5, 0.25)
    out += struct.pack("<I", stride_flags) + blob(vertices) + blob(index_data)
    out += struct.pack("<BBI", 0, 0, 0)

    def section(tag, body):
        nonlocal out
        out += tag.encode() + b"\0"
        out += struct.pack("<I", len(out) + 4 + len(body)) + body

    skeleton = struct.pack("<I", 3)
    for i, name in enumerate(("base", "middle", "top")):
        matrix = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0.5 if i else 0.0, 0, 1]
        skeleton += name.encode() + b"\0" + struct.pack("<II", 1, i - 1 if i else 0xffffffff)
        skeleton += struct.pack("<I", 64) + struct.pack("<16f", *matrix) + b"\0"
    skeleton += struct.pack("<HBI", 0, 0, 0)
    section("MDLS0002", skeleton)

    frames = 30
    animation = struct.pack("<I", 1) + struct.pack("<Q", 3) + b"bend\0" + b"loop\0"
    animation += struct.pack("<fIII", 30.0, frames, 0, 3)
    for i in range(3):
        track = b""
        for frame in range(frames + 1):
            turn = 0.5 * math.sin(2 * math.pi * frame / frames) * (1 if i else 0)
            track += struct.pack("<9f", 0, 0.5 if i else 0.0, 0, turn, 0, turn * 0.6, 1, 1, 1)
        animation += struct.pack("<I", 0) + blob(track)
    animation += struct.pack("<IBB", 0, 0, 0) + struct.pack("<I", 0)
    section("MDLA0004", animation)
    path.write_bytes(out + b"\0")


SCRIPT_COLUMN = """'use strict';
// the second column plays its animation once, from a script, at half speed
export function init(value) {
	thisLayer.playSingleAnimation('bend', { rate: 0.5 });
	return value;
}
"""


def model_animated_scene():
    """3D models moved by their bones."""
    write_assets()
    material("orange", {"tint": "0.95 0.55 0.2"})
    write_column(ROOT / "models" / "column.mdl")

    def column(i, name, x, layers=(), **more):
        return {"id": i, "name": name, "model": "models/column.mdl", "origin": f"{x} 0 0", "angles": "0 0.4 0",
                "visible": True, "animationlayers": list(layers), **more}

    write_scene({
        "camera": {"center": "0 0.75 0", "eye": "0 1.6 4.6", "up": "0 1 0"},
        "general": general(),
        "objects": LIGHTS + [
            column(10, "at rest", -1.8),
            column(11, "bending", -0.6, [{"id": 20, "animation": 3, "rate": 1.0, "blend": 1.0, "visible": True}]),
            column(12, "played once by a script", 0.6, origin={"script": SCRIPT_COLUMN, "value": "0.6 0 0"}),
            column(13, "fading in", 1.8,
                   [{"id": 21, "animation": 3, "rate": 1.0, "blend": 1.0, "visible": True, "blendin": True,
                     "blendtime": 0.5}]),
        ],
    }, "Conformance: 3D models moved by their bones")


def main():
    global ROOT
    for name, build in (("model-3d", model_scene), ("camera-path", path_scene), ("camera-layer", layer_scene),
                        ("cursor-3d", cursor_scene), ("script-model", script_scene),
                        ("lights", lights_scene), ("shadows-spot", spot_shadow_scene),
                        ("shadows-sun", sun_shadow_scene), ("shadows-point", point_shadow_scene),
                        ("volumetrics", volumetrics_scene), ("reflection", reflection_scene),
                        ("puppet", puppet_scene), ("puppet-script", puppet_script_scene),
                        ("model-animated", model_animated_scene), ("puppet-physics", puppet_physics_scene)):
        ROOT = MICRO / name
        build()


if __name__ == "__main__":
    main()
