import argparse
import math
import re
import subprocess
import sys
import tempfile
from http.client import HTTPException
from pathlib import Path
from urllib.error import URLError
from urllib.request import urlopen
from xml.etree import ElementTree

FONT_SOURCE = (
    "https://raw.githubusercontent.com/googlefonts/inter-gf-tight/"
    "c194f94c60b569b47876811321f5ef1f0c2614a2"
)
ICON_SOURCE = "https://raw.githubusercontent.com/tabler/tabler-icons/v3.53.0"
FONTS = (("Title", "Medium", 18), ("Body", "Regular", 14), ("Caption", "Regular", 11))
ICONS = (
    ("Display", "sun"),
    ("Sound", "volume"),
    ("System", "bluetooth"),
    ("About", "info-circle"),
    ("Theme", "moon"),
)
PATH_TOKEN = re.compile(r"[A-Za-z]|[-+]?(?:\d*\.\d+|\d+\.?\d*)")
COMMAND_SIZE = {"M": 2, "L": 2, "H": 1, "V": 1, "A": 7, "C": 6}
ICON_SIZE = 20
SUPERSAMPLING = 4


def download(url, path):
    if not path.is_file():
        with urlopen(url, timeout=12) as response:
            data = response.read()
        temporary = path.with_suffix(path.suffix + ".tmp")
        temporary.write_bytes(data)
        temporary.replace(path)
    return path


def arc_points(start, end, radius, large, sweep):
    half = (end - start) / 2
    if not half or not radius:
        return [end]
    radius = max(radius, abs(half))
    distance = math.sqrt(max(0.0, radius**2 - abs(half)**2))
    if large == sweep:
        distance = -distance
    center = (end + start) / 2 + half * 1j * distance / abs(half)
    angle = math.atan2((start - center).imag, (start - center).real)
    final = math.atan2((end - center).imag, (end - center).real)
    span = (final - angle) % math.tau if sweep else -((angle - final) % math.tau)
    steps = max(1, math.ceil(abs(span) * radius * 2))
    return [
        center + radius * complex(math.cos(t), math.sin(t))
        for t in (angle + span * i / steps for i in range(1, steps))
    ] + [end]


def path_points(path):
    tokens = PATH_TOKEN.findall(path)
    position = 0j
    command = None
    points = []
    index = 0
    while index < len(tokens):
        if tokens[index].isalpha():
            command = tokens[index]
            index += 1
        kind = command.upper()
        count = COMMAND_SIZE[kind]
        values = [float(token) for token in tokens[index:index + count]]
        index += count
        origin = position if command.islower() else 0j
        if kind == "M":
            if points:
                yield points
            position = origin + complex(*values)
            points = [position]
            command = "l" if command.islower() else "L"
            continue
        if kind == "A":
            rx, ry, rotation, large, sweep, x, y = values
            if rx != ry or rotation != 0:
                raise ValueError("Expected an unrotated circular arc in the Tabler icon")
            end = origin + complex(x, y)
            points.extend(arc_points(position, end, abs(rx), bool(large), bool(sweep)))
        elif kind == "C":
            x1, y1, x2, y2, x, y = values
            first, second, end = origin + complex(x1, y1), origin + complex(x2, y2), (
                origin + complex(x, y)
            )
            for step in range(1, 17):
                t = step / 16
                u = 1 - t
                points.append(u**3 * position + 3 * u**2 * t * first + 3 * u * t**2 * second
                              + t**3 * end)
        else:
            if kind == "H":
                end = complex(origin.real + values[0], position.imag)
            elif kind == "V":
                end = complex(position.real, origin.imag + values[0])
            else:
                end = origin + complex(*values)
            points.append(end)
        position = end
    if points:
        yield points


def rasterize_icon(svg_path, png_path):
    from PIL import Image, ImageDraw

    root = ElementTree.parse(svg_path).getroot()
    if root.get("viewBox") != "0 0 24 24":
        raise ValueError(f"Unexpected Tabler viewBox in {svg_path.name}")
    size = ICON_SIZE * SUPERSAMPLING
    scale = size / 24
    width = max(1, round(float(root.attrib["stroke-width"]) * scale))
    radius = (width - 1) / 2
    image = Image.new("RGB", (size, size))
    draw = ImageDraw.Draw(image)
    for shape in root:
        if shape.get("stroke") == "none":
            continue
        if shape.tag.rsplit("}", 1)[-1] != "path":
            raise ValueError(f"Unexpected Tabler SVG element in {svg_path.name}")
        for path in path_points(shape.attrib["d"]):
            pixels = [(point.real * scale - 0.5, point.imag * scale - 0.5) for point in path]
            draw.line(pixels, fill="white", width=width)
            for x, y in pixels:
                draw.ellipse((x - radius, y - radius, x + radius, y + radius), fill="white")
    image.resize((ICON_SIZE, ICON_SIZE), Image.Resampling.BOX).save(png_path)


def bake(args, directory):
    args.downloads.mkdir(parents=True, exist_ok=True)
    font_license = download(f"{FONT_SOURCE}/OFL.txt", args.downloads / "InterTight-OFL.txt")
    icon_license = download(f"{ICON_SOURCE}/LICENSE", args.downloads / "Tabler-LICENSE.txt")
    fonts = {}
    for weight in ("Regular", "Medium"):
        name = f"InterTight-{weight}.ttf"
        fonts[weight] = download(f"{FONT_SOURCE}/fonts/ttf/{name}", args.downloads / name)
    icons = {
        role: download(f"{ICON_SOURCE}/icons/outline/{name}.svg", args.downloads / f"{name}.svg")
        for role, name in ICONS
    }

    definitions = []
    for role, weight, size in FONTS:
        header = directory / f"{role}.h"
        subprocess.run(
            [sys.executable, str(args.bakers / "bake_font.py"), str(fonts[weight]), str(header),
             "--format", "ttf", "--size", str(size), "--charset", "32-126", "--bpp", "4",
             "--name", f"k{role}Font"],
            check=True,
        )
        definitions.append(header.read_text(encoding="utf-8").split("\n\n", 2)[2])
    for role, svg in icons.items():
        png = directory / f"{role}.png"
        header = directory / f"{role}.h"
        rasterize_icon(svg, png)
        subprocess.run(
            [sys.executable, str(args.bakers / "bake_icon.py"), str(png), str(header),
             "--format", "png", "--bpp", "4", "--name", f"kIcon{role}"],
            check=True,
        )
        definitions.append(header.read_text(encoding="utf-8").split("\n\n", 2)[2])
    licenses = [
        path.read_text(encoding="utf-8").replace("*/", "* /").replace("/*", "/ *").strip()
        for path in (font_license, icon_license)
    ]
    return "\n".join(f"/*\n{license_text}\n*/" for license_text in licenses), definitions


def write_header(directory, baked):
    has_assets = baked is not None
    flag = "true" if has_assets else "false"
    lines = ['#pragma once', '', '#include "mooncake_ui/render/canvas.h"',
             '#include "mooncake_ui/render/font.h"', '',
             'namespace mcui::examples::l3_settings::assets {', '',
             f'inline constexpr bool kHasBakedFonts = {flag};',
             f'inline constexpr bool kHasBakedIcons = {flag};', '']
    if has_assets:
        licenses, definitions = baked
        lines.extend([licenses, "", "namespace detail {", "", *definitions, "}", ""])
    accessors = [(f"{role}Font", "BitmapFont") for role, _, _ in FONTS]
    accessors += [(f"Icon{role}", "AlphaMaskAsset") for role, _ in ICONS]
    for name, asset_type in accessors:
        value = f"&detail::k{name}" if has_assets else "nullptr"
        lines.append(f"inline const render::{asset_type}* {name}() {{ return {value}; }}")
    lines.extend(("", "}", ""))
    path = directory / "l3_settings_assets.h"
    temporary = path.with_suffix(".tmp")
    temporary.write_text("\n".join(lines), encoding="utf-8")
    temporary.replace(path)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--downloads", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--bakers", type=Path, required=True)
    parser.add_argument("--uv")
    parser.add_argument("--fallback", action="store_true")
    parser.add_argument("--warn-missing-pillow", action="store_true")
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    if args.uv:
        original = sys.argv[1:]
        uv_index = original.index("--uv")
        forwarded = original[:uv_index] + original[uv_index + 2:]
        command = [args.uv, "run", "--with", "pillow", "python3"]
        print("Preparing settings assets with uv and Pillow", flush=True)
        runner = subprocess.run(command + ["-c", "import PIL"], capture_output=True)
        if runner.returncode == 0:
            return subprocess.run(command + [__file__] + forwarded).returncode
        args.fallback = True
        args.warn_missing_pillow = True
    if args.warn_missing_pillow:
        print("Warning: Pillow unavailable; using built-in settings assets", file=sys.stderr)
    baked = None
    if not args.fallback:
        with tempfile.TemporaryDirectory(dir=args.output) as temporary:
            try:
                baked = bake(args, Path(temporary))
            except (URLError, HTTPException, ConnectionError, TimeoutError) as error:
                reason = " ".join(str(error).split())
                print(f"Warning: settings assets could not be downloaded ({reason}); "
                      "using built-in assets", file=sys.stderr)
    write_header(args.output, baked)
    if baked is not None:
        print(f"Baked Inter Tight (18/14/11 px) and {len(ICONS)} Tabler icons (4-bit)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
