#!/usr/bin/env python3
"""Writes the texture-formats micro-scene: one small texture per pixel format and container
variant, each showing the same 8 x 8 pattern, plus the scene that lays them out in a grid.

The texture files are written by this script (the container layout is simple enough to write by
hand); nothing here comes from Wallpaper Engine. Run it again after changing the pattern.
"""
import json
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parent / "micro" / "texture-formats"
SIZE = 8
NO_INTERPOLATION, CLAMP, DEPTH = 1, 2, 64


def pattern(x, y):
    """Red rises to the right, green rises upwards in the file's row order, blue is a checker."""
    return (x / (SIZE - 1), y / (SIZE - 1), 1.0 if (x + y) % 2 == 0 else 0.0, 1.0)


def pixels(encode):
    return b"".join(encode(*pattern(x, y)) for y in range(SIZE) for x in range(SIZE))


def b8(v):
    return int(round(v * 255))


def header(fmt, flags, width, height, depth=None, legacy=False):
    out = (b"TEXV0004\0" if legacy else b"TEXV0005\0TEXI0001\0")
    out += struct.pack("<6I", fmt, flags, width, height, width, height)
    if depth is not None:
        out += struct.pack("<I", depth)
    if not legacy:
        out += struct.pack("<I", 0)
    return out


def body(version, mips, depth=None):
    """mips: list of (width, height, data)."""
    out = f"TEXB000{version}\0".encode() + struct.pack("<I", 1)
    if version >= 3:
        out += struct.pack("<i", -1)  # raw pixels, not an embedded image file
    out += struct.pack("<I", len(mips))
    for width, height, data in mips:
        out += struct.pack("<2I", width, height)
        if depth is not None:
            out += struct.pack("<I", depth)
        if version >= 2:
            out += struct.pack("<2I", 0, len(data))  # not compressed
        out += struct.pack("<I", len(data)) + data
    return out


def dxt1():
    """Each 4 x 4 block is one flat colour (both endpoints equal, all indices 0)."""
    out = b""
    for by in range(SIZE // 4):
        for bx in range(SIZE // 4):
            r, g, b, _ = pattern(bx * 4 + 1, by * 4 + 1)
            colour = (int(r * 31) << 11) | (int(g * 63) << 5) | int(b * 31)
            out += struct.pack("<HHI", colour, colour, 0)
    return out


FORMATS = {
    # name: (format id, bytes)
    "rgba8888": (0, pixels(lambda r, g, b, a: bytes((b8(r), b8(g), b8(b), b8(a))))),
    "rgb888": (1, pixels(lambda r, g, b, a: bytes((b8(r), b8(g), b8(b))))),
    "rgb565": (2, pixels(lambda r, g, b, a: struct.pack("<H", (int(round(r * 31)) << 11) | (int(round(g * 63)) << 5) | int(round(b * 31))))),
    "dxt1": (7, dxt1()),
    "rg88": (8, pixels(lambda r, g, b, a: bytes((b8(r), b8(g))))),
    "r8": (9, pixels(lambda r, g, b, a: bytes((b8(r),)))),
    "rg1616f": (10, pixels(lambda r, g, b, a: struct.pack("<2e", r, g))),
    "r16f": (11, pixels(lambda r, g, b, a: struct.pack("<e", r))),
    "rgba1010102": (13, pixels(lambda r, g, b, a: struct.pack("<I", int(round(r * 1023)) | (int(round(g * 1023)) << 10) | (int(round(b * 1023)) << 20) | (3 << 30)))),
    "rgba16161616f": (14, pixels(lambda r, g, b, a: struct.pack("<4e", r, g, b, a))),
    "rgb161616f": (15, pixels(lambda r, g, b, a: struct.pack("<3e", r, g, b))),
}


def solid(size, colour):
    return bytes(colour) * (size * size)


def main():
    materials = ROOT / "materials"
    models = ROOT / "models"
    for folder in (materials, models, ROOT / "shaders"):
        folder.mkdir(parents=True, exist_ok=True)

    textures = {}
    flags = NO_INTERPOLATION | CLAMP
    rgba = FORMATS["rgba8888"][1]
    for name, (fmt, data) in FORMATS.items():
        textures[name] = header(fmt, flags, SIZE, SIZE) + body(3, [(SIZE, SIZE, data)])
    # container variants, all RGBA
    textures["container1"] = header(0, flags, SIZE, SIZE) + body(1, [(SIZE, SIZE, rgba)])
    textures["container2"] = header(0, flags, SIZE, SIZE) + body(2, [(SIZE, SIZE, rgba)])
    legacy = header(0, flags, SIZE, SIZE, legacy=True)
    textures["legacy"] = legacy + struct.pack("<I", 1) + struct.pack("<3I", SIZE, SIZE, len(rgba)) + rgba
    # four mip levels, each one flat colour: red, green, blue, white
    textures["mips"] = header(0, flags, SIZE, SIZE) + body(3, [
        (8, 8, solid(8, (255, 0, 0, 255))), (4, 4, solid(4, (0, 255, 0, 255))),
        (2, 2, solid(2, (0, 0, 255, 255))), (1, 1, solid(1, (255, 255, 255, 255))),
    ])
    # a 4 x 4 x 4 volume, slice after slice: colour = position
    volume = b"".join(bytes((x * 85, y * 85, z * 85, 255)) for z in range(4) for y in range(4) for x in range(4))
    textures["volume"] = header(0, flags | DEPTH, 4, 4, depth=4) + body(3, [(4, 4, volume)], depth=4)

    for name, data in textures.items():
        (materials / f"tex_{name}.tex").write_bytes(data)

    (ROOT / "shaders" / "texprobe.vert").write_text(
        "// Conformance probe: passes the quad through. Written for this project.\n"
        "uniform mat4 g_ModelViewProjectionMatrix;\n\nattribute vec3 a_Position;\nattribute vec2 a_TexCoord;\n\n"
        "varying vec2 v_TexCoord;\n\nvoid main() {\n\tgl_Position = mul(vec4(a_Position, 1.0), g_ModelViewProjectionMatrix);\n"
        "\tv_TexCoord = a_TexCoord;\n}\n")
    (ROOT / "shaders" / "texprobe.frag").write_text(
        "// Conformance probe: shows the texture's colour channels as they are. Written for this project.\n"
        "uniform sampler2D g_Texture0;\n\nvarying vec2 v_TexCoord;\n\n"
        "void main() {\n\tgl_FragColor = vec4(texSample2D(g_Texture0, v_TexCoord).rgb, 1.0);\n}\n")
    (ROOT / "shaders" / "volprobe.vert").write_text((ROOT / "shaders" / "texprobe.vert").read_text())
    (ROOT / "shaders" / "volprobe.frag").write_text(
        "// Conformance probe: three slices of a volume texture side by side. Written for this project.\n"
        "uniform sampler3D g_Texture0;\n\nvarying vec2 v_TexCoord;\n\n"
        "void main() {\n\tfloat slice = floor(v_TexCoord.x * 3.0);\n"
        "\tvec3 at = vec3(frac(v_TexCoord.x * 3.0), v_TexCoord.y, (slice + 0.5) / 3.0);\n"
        "\tgl_FragColor = vec4(texSample3D(g_Texture0, at).rgb, 1.0);\n}\n")

    tiles = list(textures) + ["lut"]
    objects = []
    columns = 6
    for index, name in enumerate(tiles):
        shader = "volprobe" if name in ("volume", "lut") else "texprobe"
        # the last tile reads a colour lookup table shipped with Wallpaper Engine: an untouched
        # table maps every position to itself
        texture = "lut/neutral" if name == "lut" else f"tex_{name}"
        (materials / f"tile_{name}.json").write_text(json.dumps({"passes": [{
            "shader": shader, "cullmode": "nocull", "depthtest": "disabled", "depthwrite": "disabled",
            "blending": "normal", "textures": [texture]}]}, indent="\t"))
        (models / f"tile_{name}.json").write_text(json.dumps({"material": f"materials/tile_{name}.json", "nopadding": True}, indent="\t"))
        column, row = index % columns, index // columns
        width = 560 if shader == "volprobe" else 260
        objects.append({
            "id": index + 1, "name": name, "image": f"models/tile_{name}.json",
            "origin": f"{170 + column * 300 + (150 if shader == 'volprobe' and column else 0)} {920 - row * 300} 0",
            "scale": "1 1 1", "angles": "0 0 0", "size": f"{width} 260", "visible": True,
        })
    # the two volume tiles are wide: they go to the right of the last row
    for obj in objects:
        if obj["name"] == "volume":
            obj["origin"] = "1150 320 0"
            obj["size"] = "440 260"
        if obj["name"] == "lut":
            obj["origin"] = "1640 320 0"
            obj["size"] = "440 260"

    (ROOT / "scene.json").write_text(json.dumps({
        "camera": {"center": "0 0 -1", "eye": "0 0 0", "up": "0 1 0"},
        "general": {"ambientcolor": "0.3 0.3 0.3", "bloom": False, "clearcolor": "0.05 0.05 0.08",
                    "orthogonalprojection": {"width": 1920, "height": 1080}, "skylightcolor": "0.3 0.3 0.3"},
        "objects": objects}, indent="\t"))
    (ROOT / "project.json").write_text(json.dumps({
        "file": "scene.json", "general": {"properties": {}}, "title": "Conformance: texture formats"}, indent="\t"))
    print(f"{len(textures)} textures, {len(tiles)} tiles")


if __name__ == "__main__":
    main()
