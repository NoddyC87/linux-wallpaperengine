#!/usr/bin/env python3
"""Conformance harness: render a corpus of wallpapers deterministically and compare the frames.

Three kinds of comparison:

* goldens: frames this renderer produced earlier. A frame that differs from its golden is a
  regression (or an intended change: review the report, then re-run with --update).
* references: captures of the same wallpaper from Wallpaper Engine on Windows, when someone has
  made them (see docs/CAPTURES.md). Windows cannot freeze time, so these are scored by structural
  similarity (SSIM) and never fail a run.
* smoke: web and video wallpapers are not repeatable; they pass when they start and draw
  something that is not blank.

Goldens and references of other people's wallpapers are kept outside the repository (the store,
by default ~/.local/share/linux-wallpaperengine-conformance). Only the micro-scenes in
tools/conformance/micro, made for this project, keep their goldens in the repository
(tools/conformance/goldens).

Needs Python 3.10+ and ImageMagick 7 (`magick`). No Python packages.

    conformance.py run                 render everything, compare, write an HTML report
    conformance.py run --only solid    only entries whose id contains "solid"
    conformance.py run --update        accept the current frames as the new goldens
    conformance.py list                show the corpus
"""

from __future__ import annotations

import argparse
import hashlib
import html
import json
import os
import shutil
import subprocess
import sys
import time
from dataclasses import dataclass, field
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
DEFAULT_STORE = Path(os.environ.get("XDG_DATA_HOME") or Path.home() / ".local/share") / "linux-wallpaperengine-conformance"
WORKSHOP_APP = "431960"
STEAM_ROOTS = ("~/.local/share/Steam", "~/.steam/steam", "~/.var/app/com.valvesoftware.Steam/.local/share/Steam")


@dataclass
class Entry:
    id: str
    source: str  # micro:<folder> | builtin:<name> | workshop:<id> | path:<folder>
    kind: str = "scene"  # scene | video | web
    frames: list[int] = field(default_factory=lambda: [60])
    expect: str = "renders"  # renders | fails (known not to render yet) | unstable (may or may not draw)
    properties: dict[str, str] = field(default_factory=dict)
    size: str = "1920x1080"
    # share of pixels allowed to differ from the golden (0 = identical). Micro-scene goldens are
    # shared between machines, so they allow for driver differences in edge pixels.
    tolerance: float = 0.0
    note: str = ""
    # extra renderer arguments (for example a fixed pointer position)
    args: list[str] = field(default_factory=list)


@dataclass
class FrameResult:
    frame: int
    status: str  # pass | changed | new | updated | error | blank | xfail | fixed | smoke
    detail: str = ""
    actual: Path | None = None
    golden: Path | None = None
    diff: Path | None = None
    ssim: list[tuple[str, float]] = field(default_factory=list)
    seconds: float = 0.0


def steam_library() -> Path | None:
    for root in STEAM_ROOTS:
        base = Path(root).expanduser()
        if (base / "steamapps").is_dir():
            return base / "steamapps"
    return None


GALLERY_WORK: Path | None = None


def gallery_scene(effect: str) -> Path:
    """Writes a scene that shows the gallery picture with one shipped effect on it."""
    assert GALLERY_WORK is not None
    folder = GALLERY_WORK / effect
    (folder / "materials").mkdir(parents=True, exist_ok=True)
    (folder / "models").mkdir(exist_ok=True)
    shutil.copyfile(HERE / "gallery" / "gallerybase.tex", folder / "materials" / "gallerybase.tex")
    (folder / "materials" / "gallerybase.json").write_text(json.dumps({"passes": [{
        "shader": "genericimage2", "blending": "translucent", "cullmode": "nocull", "depthtest": "disabled",
        "depthwrite": "disabled", "textures": ["gallerybase"]}]}))
    (folder / "models" / "gallerybase.json").write_text(json.dumps({"material": "materials/gallerybase.json", "autosize": True}))
    layer = {"id": 1, "name": "picture", "image": "models/gallerybase.json", "origin": "{} 288 0", "scale": "2 2 1",
             "angles": "0 0 0", "size": "256 256", "visible": True}
    plain = dict(layer, id=2, origin="256 288 0")
    with_effect = dict(layer, origin="768 288 0", effects=[{"file": f"effects/{effect}/effect.json", "id": 10, "name": effect, "visible": True, "passes": []}])
    (folder / "scene.json").write_text(json.dumps({
        "camera": {"center": "0 0 -1", "eye": "0 0 0", "up": "0 1 0"},
        "general": {"ambientcolor": "0.3 0.3 0.3", "bloom": False, "clearcolor": "0.1 0.1 0.12",
                    "orthogonalprojection": {"width": 1024, "height": 576}, "skylightcolor": "0.3 0.3 0.3"},
        "objects": [plain, with_effect]}))
    (folder / "project.json").write_text(json.dumps({"file": "scene.json", "general": {"properties": {}}, "title": f"Effect gallery: {effect}"}))
    return folder


def resolve_source(source: str, library: Path | None) -> Path | None:
    scheme, _, value = source.partition(":")
    if scheme == "micro":
        return HERE / "micro" / value
    if scheme == "gallery":
        # the effect itself comes from the install
        if library is None or not (library / "common/wallpaper_engine/assets/effects" / value / "effect.json").is_file():
            return None
        return gallery_scene(value)
    if scheme == "element":
        # the preview scene Wallpaper Engine ships for one particle element
        if library is None:
            return None
        return library / "common/wallpaper_engine/assets/scenes/particleelementpreviews" / value
    if scheme == "path":
        return Path(value).expanduser()
    if library is None:
        return None
    if scheme == "builtin":
        return library / "common/wallpaper_engine/projects/defaultprojects" / value
    if scheme == "workshop":
        return library / "workshop/content" / WORKSHOP_APP / value
    raise ValueError(f"unknown source '{source}'")


def load_corpus(store: Path) -> list[Entry]:
    entries: list[Entry] = []
    seen: set[str] = set()
    for manifest in (HERE / "corpus.json", store / "corpus.local.json"):
        if not manifest.is_file():
            continue
        for raw in json.loads(manifest.read_text())["entries"]:
            entry = Entry(**raw)
            if entry.id in seen:
                raise SystemExit(f"{manifest}: duplicate id '{entry.id}'")
            seen.add(entry.id)
            entries.append(entry)
    return entries


def golden_dir(entry: Entry, store: Path) -> Path:
    if entry.source.startswith("micro:"):
        return HERE / "goldens" / entry.id
    return store / "goldens" / entry.id


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def magick(*args: str) -> subprocess.CompletedProcess:
    return subprocess.run(["magick", *args], capture_output=True, text=True)


def differing_share(a: Path, b: Path, diff: Path) -> float | None:
    """Share of pixels that differ by more than 2% in any channel; writes a highlight image."""
    result = magick("compare", "-metric", "AE", "-fuzz", "2%", str(a), str(b), str(diff))
    words = result.stderr.strip().split()
    try:
        count = float(words[0])
    except (IndexError, ValueError):
        return None  # different sizes, unreadable file...
    size = magick("identify", "-format", "%w %h", str(a)).stdout.split()
    return count / (int(size[0]) * int(size[1]))


def ssim(a: Path, b: Path) -> float | None:
    """Structural similarity, 1 = identical. The reference is resized to the frame first."""
    size = magick("identify", "-format", "%wx%h", str(a)).stdout.strip()
    result = magick(str(a), "(", str(b), "-resize", size + "!", ")", "-metric", "SSIM", "-compare", "null:")
    text = result.stderr.strip()
    # ImageMagick prints either "0.93" or "x (0.93)"; some builds report dissimilarity as the first number
    try:
        value = float(text.split("(")[-1].rstrip(")")) if "(" in text else float(text.split()[0])
    except (IndexError, ValueError):
        return None
    return value


def is_blank(image: Path) -> bool:
    result = magick(str(image), "-colorspace", "Gray", "-format", "%[fx:standard_deviation]", "info:")
    try:
        return float(result.stdout.strip()) < 0.002
    except ValueError:
        return True


def render(binary: Path, entry: Entry, directory: Path, frame: int, out: Path, timeout: float) -> tuple[bool, str, float]:
    width, _, height = entry.size.partition("x")
    command = [
        str(binary), "--silent", "--deterministic", "--disable-mouse", "--fps", "30",
        "--window", f"0x0x{width}x{height}", "--screenshot", str(out), "--screenshot-delay", str(frame),
    ]
    for name, value in entry.properties.items():
        command += ["--set-property", f"{name}={value}"]
    command += entry.args
    command.append(str(directory))
    # a fixed zone and locale: scripts format dates, and the output must not depend on the machine
    env = dict(os.environ, TZ="UTC", LC_ALL="C.UTF-8")
    started = time.monotonic()
    try:
        result = subprocess.run(command, cwd=binary.parent, env=env, capture_output=True, text=True, timeout=timeout)
    except subprocess.TimeoutExpired:
        return False, f"no frame after {timeout:.0f} s", time.monotonic() - started
    elapsed = time.monotonic() - started
    log = out.with_suffix(".log")
    log.write_text(result.stdout + result.stderr)
    if result.returncode != 0 or not out.is_file():
        lines = [line for line in (result.stdout + result.stderr).splitlines() if line.strip()]
        return False, (lines[-1][:200] if lines else f"exit code {result.returncode}"), elapsed
    return True, "", elapsed


def check(entry: Entry, args, library: Path | None, work: Path) -> list[FrameResult]:
    directory = resolve_source(entry.source, library)
    if directory is None or not directory.is_dir():
        return [FrameResult(0, "skipped", f"not installed ({entry.source})")]

    goldens = golden_dir(entry, args.store)
    references = sorted((args.store / "references" / entry.id).glob("*.png"))
    results = []
    for frame in entry.frames:
        actual = work / entry.id / f"frame-{frame}.png"
        actual.parent.mkdir(parents=True, exist_ok=True)
        ok, detail, seconds = render(args.binary, entry, directory, frame, actual, args.timeout)
        result = FrameResult(frame, "pass", detail, seconds=seconds)
        results.append(result)

        known_bad = entry.expect in ("fails", "unstable")
        if not ok:
            result.status = "xfail" if known_bad else "error"
            continue
        result.actual = actual
        if is_blank(actual):
            result.status = "xfail" if known_bad else "blank"
            result.detail = "the frame is one flat colour"
            continue
        if entry.expect == "fails":
            result.status, result.detail = "fixed", "renders now: set expect to \"renders\" and record a golden"
            continue
        for reference in references:
            score = ssim(actual, reference)
            if score is not None:
                result.ssim.append((reference.name, score))
        if entry.kind != "scene":
            result.status, result.detail = "smoke", "started and drew a frame (not compared: not repeatable)"
            continue

        golden = goldens / f"frame-{frame}.png"
        if golden.is_file():
            result.golden = golden
            if sha256(golden) != sha256(actual):
                diff = actual.with_name(f"diff-{frame}.png")
                share = differing_share(golden, actual, diff)
                if share is None:
                    result.status, result.detail = "changed", "cannot compare (different size?)"
                elif share > entry.tolerance:
                    result.status, result.detail, result.diff = "changed", f"{share:.3%} of pixels differ", diff
                else:
                    result.detail = f"{share:.3%} of pixels differ (within tolerance)"
        else:
            result.status, result.detail = "new", "no golden yet"

        if args.update and result.status in ("new", "changed"):
            golden.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(actual, golden)
            result.status, result.golden = "updated", golden
    return results


GOOD = {"pass", "smoke", "xfail", "updated", "skipped"}
COLOURS = {"pass": "#2e7d32", "smoke": "#2e7d32", "updated": "#1565c0", "new": "#1565c0", "xfail": "#757575",
           "skipped": "#757575", "fixed": "#ef6c00", "changed": "#c62828", "error": "#c62828", "blank": "#c62828"}


def write_report(report: Path, results: list[tuple[Entry, list[FrameResult]]], binary: Path) -> Path:
    report.mkdir(parents=True, exist_ok=True)

    def thumb(image: Path | None, name: str) -> str:
        if image is None or not image.is_file():
            return "<td></td>"
        small = report / name
        magick(str(image), "-resize", "480x270", "-quality", "85", str(small))
        return f'<td><a href="{html.escape(image.as_uri())}"><img src="{html.escape(name)}" loading="lazy"></a></td>'

    rows = []
    counts: dict[str, int] = {}
    for entry, frames in results:
        for frame in frames:
            counts[frame.status] = counts.get(frame.status, 0) + 1
            stem = f"{entry.id}-{frame.frame}"
            scores = "<br>".join(f"SSIM {score:.3f} vs {html.escape(name)}" for name, score in frame.ssim)
            rows.append(
                f'<tr><td><b>{html.escape(entry.id)}</b><br>frame {frame.frame}, {frame.seconds:.1f} s<br>'
                f'<span class="status" style="background:{COLOURS.get(frame.status, "#555")}">{frame.status}</span><br>'
                f"{html.escape(frame.detail)}<br>{scores}<br><small>{html.escape(entry.note)}</small></td>"
                + thumb(frame.golden, stem + "-golden.jpg") + thumb(frame.actual, stem + "-actual.jpg")
                + thumb(frame.diff, stem + "-diff.jpg") + "</tr>"
            )
    summary = ", ".join(f"{count} {status}" for status, count in sorted(counts.items()))
    page = f"""<!doctype html><meta charset="utf-8"><title>Conformance report</title>
<style>body{{font:14px system-ui;background:#16181d;color:#ddd;margin:24px}}table{{border-collapse:collapse}}
td,th{{border-bottom:1px solid #333;padding:8px;vertical-align:top;text-align:left}}img{{max-width:480px;display:block}}
.status{{color:#fff;padding:1px 8px;border-radius:3px}}a{{color:#8ab4f8}}</style>
<h1>Conformance report</h1><p>{html.escape(time.strftime("%Y-%m-%d %H:%M"))} &middot; {html.escape(str(binary))}</p>
<p><b>{html.escape(summary)}</b></p>
<table><tr><th>Wallpaper</th><th>Golden</th><th>This run</th><th>Difference</th></tr>{"".join(rows)}</table>"""
    index = report / "index.html"
    index.write_text(page)
    return index


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("command", choices=("run", "list"))
    parser.add_argument("--binary", type=Path, default=REPO / "build/output/linux-wallpaperengine")
    parser.add_argument("--store", type=Path, default=Path(os.environ.get("LWE_CONFORMANCE_STORE") or DEFAULT_STORE))
    parser.add_argument("--only", action="append", default=[], help="only ids containing this text (repeatable)")
    parser.add_argument("--update", action="store_true", help="accept new and changed frames as goldens")
    parser.add_argument("--timeout", type=float, default=240.0, help="seconds allowed per frame")
    parser.add_argument("--json", action="store_true", help="print the results as JSON")
    args = parser.parse_args()

    corpus = [e for e in load_corpus(args.store) if not args.only or any(text in e.id for text in args.only)]
    library = steam_library()

    if args.command == "list":
        for entry in corpus:
            directory = None if entry.source.startswith("gallery:") else resolve_source(entry.source, library)
            present = "generated" if entry.source.startswith("gallery:") else "installed" if directory is not None and directory.is_dir() else "missing"
            print(f"{entry.id:28} {entry.kind:6} {entry.expect:8} {present:10} {entry.source}")
        return 0

    if shutil.which("magick") is None:
        raise SystemExit("ImageMagick 7 (magick) is needed to compare frames")
    if not args.binary.is_file():
        raise SystemExit(f"renderer not found: {args.binary}")

    run = args.store / "runs" / time.strftime("%Y%m%d-%H%M%S")
    global GALLERY_WORK
    GALLERY_WORK = run / "gallery"
    results = []
    for entry in corpus:
        frames = check(entry, args, library, run / "frames")
        results.append((entry, frames))
        if not args.json:
            for frame in frames:
                print(f"{frame.status:8} {entry.id:28} frame {frame.frame:<4} {frame.seconds:5.1f} s  {frame.detail}")

    index = write_report(run, results, args.binary)
    bad = sum(1 for _, frames in results for frame in frames if frame.status not in GOOD)
    if args.json:
        print(json.dumps({
            "report": str(index),
            "results": [{"id": entry.id, "frame": f.frame, "status": f.status, "detail": f.detail,
                         "ssim": dict(f.ssim)} for entry, frames in results for f in frames],
        }, indent=2))
    else:
        print(f"\n{bad} problem(s). Report: {index}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
