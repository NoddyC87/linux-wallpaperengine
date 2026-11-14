#!/usr/bin/env python3
"""Shader survey: compile every shader of the Wallpaper Engine install, as shipped and with each
of its options flipped, and compare the failures with the list of known ones.

    shaders.py            exit 1 when a shader fails that is not in shaders.expected
    shaders.py --update   rewrite shaders.expected from this run

The names in shaders.expected are shader program names (with the flipped option in brackets),
never shader source.
"""
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
EXPECTED = HERE / "shaders.expected"
binary = REPO / "build/output/linux-wallpaperengine"

result = subprocess.run(
    [str(binary), "--silent", "--check-shaders", "--window", "0x0x640x360", str(HERE / "micro/solid-layers")],
    cwd=binary.parent, capture_output=True, text=True, timeout=3600,
)
failed = sorted(line[len("SHADER FAIL "):].split(":", 1)[0] for line in result.stdout.splitlines() if line.startswith("SHADER FAIL "))
summary = next((line for line in result.stdout.splitlines() if line.startswith("SHADERS ")), "no summary: the renderer did not finish")
print(summary)

if "--update" in sys.argv:
    EXPECTED.write_text("".join(name + "\n" for name in failed))
    print(f"{len(failed)} known failures written to {EXPECTED.name}")
    sys.exit(0)

known = set(EXPECTED.read_text().split("\n")) - {""} if EXPECTED.is_file() else set()
new = [name for name in failed if name not in known]
fixed = sorted(known - set(failed))
for name in new:
    print("NEW FAILURE", name)
for name in fixed:
    print("now compiles (remove from shaders.expected):", name)
sys.exit(1 if new or not summary.startswith("SHADERS ") else 0)
