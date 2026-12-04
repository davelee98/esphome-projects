"""Build and run the host tests for components/cyd_dashboard.

    python tools/run_host_tests.py [filter]

Compiles tests/host/*.cpp together with the ESPHome-free sources of
cyd_dashboard (model, redraw policy, renderer and the generated assets) with a
system clang++ / g++, or zig's bundled Clang (`zig c++`) fetched with uv on
first use. Then:

  * runs the tests (an optional filter runs only matching test names),
  * writes the renderer's scenario images to <repo>/output/cyd-render/*.ppm
    and converts each to .png plus an @3x nearest-neighbour .png,
  * checks every glyph row in dashboard_assets.cpp against the Terminus BDF
    sources, byte for byte, with a BDF reader independent of the generator,
    and rebuilds the PM units sprite from ter-u12n to compare it too.

Exit status 0 only if everything passes with zero compiler warnings. No
Pillow or other packages needed.
"""

import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import zlib

ROOT = Path(__file__).resolve().parents[1]
DASHBOARD = ROOT / "components" / "cyd_dashboard"
TESTS = ROOT / "tests" / "host"
BUILD = TESTS / ".build"
RENDERS = ROOT.parent / "output" / "cyd-render"

SOURCES = [
    DASHBOARD / "dashboard_model.cpp",
    DASHBOARD / "dashboard_redraw.cpp",
    DASHBOARD / "dashboard_render.cpp",
    DASHBOARD / "dashboard_assets.cpp",
]


def compiler():
    """A system clang++ / g++ if present, else zig c++ through uv."""
    for name in ("clang++", "g++"):
        path = shutil.which(name)
        if path:
            return [path]
    uv = shutil.which("uvx") or shutil.which("uv")
    if uv is None:
        sys.exit("No C++ compiler: install uv (for zig) or clang++ / g++")
    if Path(uv).stem == "uv":
        return [uv, "tool", "run", "--from", "ziglang", "python", "-m", "ziglang", "c++"]
    return [uv, "--from", "ziglang", "python", "-m", "ziglang", "c++"]


def build():
    BUILD.mkdir(parents=True, exist_ok=True)
    exe = BUILD / ("host_tests.exe" if os.name == "nt" else "host_tests")
    cmd = compiler() + [
        "-std=c++17",
        "-O1",
        "-g",
        "-Wall",
        "-Wextra",
        "-Wno-missing-field-initializers",
        "-fsanitize=undefined",
        "-fno-sanitize-recover=undefined",
        "-o",
        str(exe),
        *map(str, sorted(TESTS.glob("*.cpp"))),
        *map(str, SOURCES),
    ]
    print("Building host tests ...", flush=True)
    result = subprocess.run(cmd, capture_output=True, text=True)
    output = (result.stdout + result.stderr).strip()
    if output:
        print(output)
    if result.returncode != 0:
        sys.exit("Build failed")
    warnings = output.count("warning:")
    return exe, warnings


# ---- PPM to PNG, stdlib only ----

def read_ppm(path):
    """(width, height, rgb bytes) of a binary P6 file with maxval 255."""
    data = path.read_bytes()
    fields, pos = [], 0
    while len(fields) < 4:
        while data[pos:pos + 1].isspace():
            pos += 1
        if data[pos:pos + 1] == b"#":
            pos = data.index(b"\n", pos) + 1
            continue
        start = pos
        while not data[pos:pos + 1].isspace():
            pos += 1
        fields.append(data[start:pos])
    pos += 1  # the single whitespace byte before the raster
    if fields[0] != b"P6" or int(fields[3]) != 255:
        raise ValueError(f"{path.name}: not an 8-bit P6 file")
    w, h = int(fields[1]), int(fields[2])
    pixels = data[pos:pos + w * h * 3]
    if len(pixels) != w * h * 3:
        raise ValueError(f"{path.name}: truncated")
    return w, h, pixels


def write_png(path, w, h, pixels):
    """8-bit RGB PNG, filter 0 on every row."""
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

    stride = w * 3
    raw = b"".join(b"\x00" + pixels[y * stride:(y + 1) * stride] for y in range(h))
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
           chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))
    path.write_bytes(png)


def scale(w, h, pixels, k):
    """Nearest-neighbour enlargement by an integer factor."""
    rows = []
    for y in range(h):
        row = pixels[y * w * 3:(y + 1) * w * 3]
        wide = b"".join(row[x * 3:x * 3 + 3] * k for x in range(w))
        rows.extend([wide] * k)
    return w * k, h * k, b"".join(rows)


def convert_renders():
    written = []
    for ppm in sorted(RENDERS.glob("*.ppm")):
        w, h, px = read_ppm(ppm)
        write_png(ppm.with_suffix(".png"), w, h, px)
        write_png(ppm.with_name(ppm.stem + "@3x.png"), *scale(w, h, px, 3))
        written.append(ppm.stem)
    return written


# ---- Independent glyph check ----

def read_bdf(path):
    """{codepoint: (width, height, left, top, advance, rows bytes)}."""
    glyphs, size, ascent = {}, None, None
    lines = path.read_text(encoding="ascii").splitlines()
    i = 0
    while i < len(lines):
        parts = lines[i].split()
        if parts and parts[0] == "PIXEL_SIZE":
            size = int(parts[1])
        elif parts and parts[0] == "FONT_ASCENT":
            ascent = int(parts[1])
        elif parts and parts[0] == "STARTCHAR":
            g = {}
            i += 1
            while not lines[i].startswith("ENDCHAR"):
                p = lines[i].split()
                if p[0] == "ENCODING":
                    g["cp"] = int(p[1])
                elif p[0] == "DWIDTH":
                    g["adv"] = int(p[1])
                elif p[0] == "BBX":
                    g["w"], g["h"], g["x"], g["y"] = map(int, p[1:5])
                elif p[0] == "BITMAP":
                    rows = []
                    for _ in range(g["h"]):
                        i += 1
                        rows.append(bytes.fromhex(lines[i].strip()))
                    g["rows"] = b"".join(rows)
                i += 1
            if g.get("cp", -1) >= 0:
                glyphs[g["cp"]] = (g["w"], g["h"], g["x"], -g["h"] - g["y"], g["adv"], g["rows"])
        i += 1
    return size, ascent, glyphs


def parse_assets(text, name):
    m = re.search(rf"static const uint8_t {name}_BITMAP\[\] = \{{(.*?)\}};", text, re.S)
    bitmap = bytes(int(x, 16) for x in re.findall(r"0x([0-9a-f]{2})", m.group(1)))
    m = re.search(rf"static const Glyph {name}_GLYPHS\[\] = \{{(.*?)\n\}};", text, re.S)
    glyphs = [tuple(map(int, g.split(","))) for g in re.findall(r"\{([-0-9, ]+)\}", m.group(1))]
    m = re.search(rf"const Font FONT_{name} = \{{(\d+), (\d+), (\d+),", text)
    return bitmap, glyphs, tuple(map(int, m.groups()))


def pm_sprite_from_bdf(src):
    """'µg/m³' composed from ter-u12n pixels: (width, height, stride, rows)."""
    label = [0xB5, ord("g"), ord("/"), ord("m"), 0xB3]
    pixels, pen, width = set(), 0, 0
    for cp in label:
        w, h, left, top, adv, rows = src[cp]
        stride = (w + 7) // 8
        for r in range(h):
            for c in range(w):
                if rows[r * stride + c // 8] & (0x80 >> (c % 8)):
                    pixels.add((pen + left + c, top + r))
        width = max(width, pen + left + w)  # the glyph box, ink or not
        pen += adv
    top = min(src[cp][3] for cp in label)
    bottom = max(src[cp][3] + src[cp][1] for cp in label)
    height = bottom - top
    height += height % 2
    stride = (width + 7) // 8
    out = bytearray(stride * height)
    for x, y in pixels:
        out[(y - top) * stride + x // 8] |= 0x80 >> (x % 8)
    return width, height, stride, bytes(out)


def check_assets():
    text = (DASHBOARD / "dashboard_assets.cpp").read_text(encoding="utf-8")
    fonts = ROOT / "fonts" / "terminus"
    problems = 0
    text_set = [*range(0x20, 0x7F), 0xB0, 0xB5, 0xB3]
    expected = {
        "TEXT14": ("ter-u14n.bdf", text_set),
        "TEXT16": ("ter-u16b.bdf", text_set),
        "BOLD28": ("ter-u28b.bdf", [ord(c) for c in "0123456789.- "]),
    }
    for name, (bdf, codepoints) in expected.items():
        size, ascent, src = read_bdf(fonts / bdf)
        codepoints = sorted(set(codepoints))
        missing = [cp for cp in codepoints if cp not in src]
        if missing:
            print(f"  FAIL {name}: {bdf} lacks " + ", ".join(f"U+{cp:04X}" for cp in missing))
            problems += 1
            continue
        total = sum(len(src[cp][5]) for cp in codepoints)  # from the BDF, not from the generator
        bitmap, glyphs, (fsize, baseline, count) = parse_assets(text, name)
        if (fsize, baseline, count) != (size, ascent, len(codepoints)):
            print(f"  FAIL {name}: font header {fsize}/{baseline}/{count}, expected {size}/{ascent}/{len(codepoints)}")
            problems += 1
        if len(bitmap) != total:
            print(f"  FAIL {name}: {len(bitmap)} bitmap bytes, expected {total}")
            problems += 1
        if [g[0] for g in glyphs] != codepoints:
            print(f"  FAIL {name}: glyph set or order differs")
            problems += 1
        expected_offset = 0
        for cp, offset, w, h, adv, left, top in glyphs:
            if cp not in src:
                continue
            sw, sh, sx, stop, sadv, rows = src[cp]
            if (w, h, adv, left, top) != (sw, sh, sadv, sx, stop) or bitmap[offset:offset + len(rows)] != rows \
                    or offset != expected_offset:
                print(f"  FAIL {name}: U+{cp:04X} differs from {bdf}")
                problems += 1
            expected_offset = offset + len(rows)
        print(f"       {name}: {len(codepoints)} glyphs, {total} bytes from {bdf}")

    _, _, small = read_bdf(fonts / "ter-u12n.bdf")
    sw, sh, sstride, srows = pm_sprite_from_bdf(small)
    m = re.search(r"const Sprite SPRITE_PM_UNITS = \{(\d+), (\d+), (\d+),", text)
    if m is None or tuple(map(int, m.groups())) != (30, 12, 4) or (sw, sh, sstride) != (30, 12, 4):
        print(f"  FAIL PM sprite is not 30 x 12, stride 4 (assets {m and m.groups()}, BDF {sw} x {sh} / {sstride})")
        problems += 1
    m = re.search(r"static const uint8_t PM_UNITS_BITMAP\[\] = \{(.*?)\};", text, re.S)
    sprite = bytes(int(x, 16) for x in re.findall(r"0x([0-9a-f]{2})", m.group(1))) if m else b""
    if sprite != srows:
        print("  FAIL PM sprite pixels differ from ter-u12n")
        problems += 1
    print(f"{'ok  ' if problems == 0 else 'FAIL'} assets match the Terminus BDF sources byte for byte")
    return problems


def main():
    exe, warnings = build()
    RENDERS.mkdir(parents=True, exist_ok=True)
    for old in [*RENDERS.glob("*.ppm"), *RENDERS.glob("*.png")]:  # renders are rebuilt each run
        old.unlink()
    args = [str(exe), str(RENDERS)] + sys.argv[1:2]
    code = subprocess.run(args).returncode
    written = convert_renders()
    problems = check_assets()
    print(f"\nCompiler warnings: {warnings}; {len(written)} renders in {RENDERS}: {', '.join(written)}")
    sys.exit(0 if code == 0 and problems == 0 and warnings == 0 else 1)


if __name__ == "__main__":
    main()
