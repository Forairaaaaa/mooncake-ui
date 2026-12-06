import argparse
import colorsys
import itertools
import json
import math
import subprocess
import sys
from http.client import HTTPException
from pathlib import Path
from urllib.request import urlopen

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "l1_cover_flow"))
from prepare_assets import FONT_SOURCE, cpp_string, download, fetch_artwork, font_sources
from prepare_assets import write_cache

CATALOG = (
    (617154241, "Get Lucky", "Prism Relay", "Signal Garden", 248, 0.08),
    (1474815798, "Come Together", "Violet Transit", "Night Platform", 212, 0.56),
    (269572838, "Billie Jean", "Heat Index", "Paper Satellites", 233, 0.03),
    (1109714933, "Nude", "Glass Current", "Signal Garden", 192, 0.94),
    (1499385848, "Blinding Lights", "Late Meridian", "Night Platform", 205, 0.98),
    (850571319, "Feel Good Inc.", "Field Lines", "Paper Satellites", 225, 0.42),
    (697194953, "One More Time", "Copper Orbit", "Signal Garden", 263, 0.62),
    (300865074, "So What", "Blue Interval", "Night Platform", 302, 0.58),
)

# (name, width_pt, height_pt) calibrated on the 402 pt iPhone reference grid.
ICON_SPECS = (
    ("Previous", 36, 21),
    ("Next", 36, 21),
    ("Play", 26, 33),
    ("Pause", 26, 34),
    ("Star", 26, 25),
    ("AudioRoute", 24, 24),
    ("Sun", 22, 22),
    ("Moon", 20, 20),
)
SIDE = 112


def make_icon(name, width, height):
    from PIL import Image, ImageDraw

    ss = 4
    w, h = width * ss, height * ss
    image = Image.new("L", (w, h), 0)
    draw = ImageDraw.Draw(image)
    unit = min(w, h)

    def px(u, v):
        return u * w, v * h

    def round_stroke(points, thickness_frac):
        pts = [px(u, v) for u, v in points]
        bw = max(1, round(thickness_frac * unit))
        r = bw * 0.5
        draw.line(pts, fill=255, width=bw, joint="curve")
        for x, y in pts:
            draw.ellipse((x - r, y - r, x + r, y + r), fill=255)

    def rounded_polygon(points, corner_frac):
        pts = [px(u, v) for u, v in points]
        draw.polygon(pts, fill=255)
        bw = max(1, round(corner_frac * unit * 2.0))
        r = bw * 0.5
        draw.line([*pts, pts[0]], fill=255, width=bw, joint="curve")
        for x, y in pts:
            draw.ellipse((x - r, y - r, x + r, y + r), fill=255)

    if name in ("Previous", "Next"):
        tris = (
            ((0.08, 0.50), (0.50, 0.14), (0.50, 0.86)),
            ((0.49, 0.50), (0.91, 0.14), (0.91, 0.86)),
        )
        for p0, p1, p2 in tris:
            if name == "Next":
                p0, p1, p2 = (1.0 - p0[0], p0[1]), (1.0 - p1[0], p1[1]), (1.0 - p2[0], p2[1])
            rounded_polygon((p0, p1, p2), 0.085)
    elif name == "Play":
        rounded_polygon(((0.18, 0.12), (0.88, 0.50), (0.18, 0.88)), 0.085)
    elif name == "Pause":
        bar_w = 0.285 * w
        bar_h = 0.86 * h
        top = (h - bar_h) * 0.5
        rad = bar_w * 0.34
        for cx in (0.29 * w, 0.71 * w):
            draw.rounded_rectangle((cx - bar_w * 0.5, top, cx + bar_w * 0.5, top + bar_h),
                                   radius=rad, fill=255)
    elif name == "Star":
        # Solid rounded-tip 5-pointed star matching SF Symbols star.fill weight.
        cx, cy = 0.50, 0.53
        outer_r = 0.43
        inner_r = 0.205
        verts = []
        for i in range(10):
            angle = -math.pi * 0.5 + i * math.pi / 5.0
            rad = outer_r if i % 2 == 0 else inner_r
            verts.append((cx + math.cos(angle) * rad, cy + math.sin(angle) * rad))
        rounded_polygon(verts, 0.048)
    elif name == "AudioRoute":
        # SF Symbols airplayaudio: 3 bold concentric 264-deg rounded arcs + solid bottom triangle.
        cx, cy = 0.50, 0.49
        for rad in (0.17, 0.295, 0.42):
            pts = []
            steps = 40
            for i in range(steps + 1):
                deg = -132.0 + 264.0 * i / steps
                a = math.radians(deg)
                pts.append((cx + rad * math.sin(a), cy - rad * math.cos(a)))
            round_stroke(pts, 0.072)
        rounded_polygon(((0.50, 0.55), (0.74, 0.88), (0.26, 0.88)), 0.036)
    elif name == "Sun":
        cx, cy = w * 0.5, h * 0.5
        core_r = unit * 0.21
        draw.ellipse((cx - core_r, cy - core_r, cx + core_r, cy + core_r), fill=255)
        for i in range(8):
            a = i * math.pi / 4.0
            p0 = (0.5 + 0.32 * math.cos(a), 0.5 + 0.32 * math.sin(a))
            p1 = (0.5 + 0.44 * math.cos(a), 0.5 + 0.44 * math.sin(a))
            round_stroke((p0, p1), 0.082)
    elif name == "Moon":
        cx, cy = w * 0.5, h * 0.5
        rad = unit * 0.39
        draw.ellipse((cx - rad, cy - rad, cx + rad, cy + rad), fill=255)
        cut_cx, cut_cy = cx + unit * 0.16, cy - unit * 0.13
        cut_r = unit * 0.33
        draw.ellipse((cut_cx - cut_r, cut_cy - cut_r, cut_cx + cut_r, cut_cy + cut_r), fill=0)

    return image.resize((width, height), Image.Resampling.LANCZOS).tobytes()


def hue_color(hue, saturation, value):
    return tuple(round(c * 255) for c in colorsys.hsv_to_rgb(hue % 1, saturation, value))


def procedural_cover(index, hue):
    from PIL import Image, ImageDraw

    image = Image.new("RGB", (224, 224), hue_color(hue + .04, .65, .16))
    draw = ImageDraw.Draw(image)
    for ring in range(9):
        radius = 90 - ring * 8
        center = (103 + ring * (index % 3 - 1), 113 - ring * 2)
        box = (center[0] - radius, center[1] - radius, center[0] + radius, center[1] + radius)
        ink = hue_color(hue + ring * .025, .86 - ring * .04, .94 - ring * .055)
        if index % 3 == 0:
            draw.arc(box, 30 + ring * 14, 320 + ring * 14, fill=ink, width=6)
        elif index % 3 == 1:
            points = [(center[0] + radius * math.cos(a), center[1] + radius * math.sin(a))
                      for n in range(5)
                      for a in [n * math.tau / 4 + ring * .12]]
            draw.line(points, fill=ink, width=6, joint="curve")
        else:
            draw.rounded_rectangle(box, radius=8 + ring, outline=ink, width=6)
    draw.ellipse((179, 37, 197, 55), fill=hue_color(hue + .11, .58, .98))
    return image.resize((SIDE, SIDE), Image.Resampling.LANCZOS)


def extract_waveform_color(image, fallback_hue):
    # Perceptual average cover tint matching Apple Music waveform sampling: preserves natural
    # saturation (never forcing muted sleeves into neon) while ensuring legibility on black.
    sample = image.resize((48, 48), image.Resampling.BILINEAR if hasattr(image, "Resampling") else 2).tobytes()
    sum_r = 0.0
    sum_g = 0.0
    sum_b = 0.0
    total_w = 0.0
    for r, g, b in zip(sample[0::3], sample[1::3], sample[2::3]):
        rf, gf, bf = r / 255.0, g / 255.0, b / 255.0
        _, s, v = colorsys.rgb_to_hsv(rf, gf, bf)
        if v < 0.14:
            continue
        if s < 0.04 and v > 0.94:
            continue
        weight = (0.20 + (s ** 1.15)) * (0.30 + 0.70 * v)
        sum_r += rf * weight
        sum_g += gf * weight
        sum_b += bf * weight
        total_w += weight
    if total_w <= 1e-4:
        rgb = hue_color(fallback_hue, 0.35, 0.72)
    else:
        h, s, v = colorsys.rgb_to_hsv(sum_r / total_w, sum_g / total_w, sum_b / total_w)
        s = min(s, 0.68)
        v = min(0.84, max(0.64, v * 1.15))
        rgb = hue_color(h, s, v)
    return (rgb[0] << 16) | (rgb[1] << 8) | rgb[2]


def fetch_album_metadata(cache):
    missing = {cid: [] for cid, *_ in CATALOG if not (cache / f"{cid}.json").is_file()}
    if not missing:
        return
    ids = ",".join(map(str, missing))
    try:
        with urlopen(f"https://itunes.apple.com/lookup?id={ids}&entity=song&country=US",
                     timeout=15) as response:
            results = json.load(response)["results"]
    except (HTTPException, OSError, ValueError, KeyError) as error:
        print(f"Music catalog lookup unavailable: {error}")
        return
    for result in results:
        cid = result.get("collectionId")
        if cid in missing:
            missing[cid].append(result)
    for cid, records in missing.items():
        if records:
            write_cache(cache / f"{cid}.json", json.dumps({"results": records}).encode())


def bake_albums(args):
    from PIL import Image, ImageOps
    from bake_image import encode_pixels

    cache = args.downloads / "albums"
    if not args.offline:
        fetch_album_metadata(cache)
    for index, (cid, preferred, title, artist, duration, hue) in enumerate(CATALOG):
        image = None
        if not args.offline:
            try:
                results = json.loads((cache / f"{cid}.json").read_text())["results"]
                album = next(r for r in results if r.get("wrapperType") == "collection")
                tracks = [r for r in results if r.get("wrapperType") == "track"
                          and r.get("trackName")]
                track = next((r for r in tracks if preferred.lower() in r["trackName"].lower()),
                             tracks[0] if tracks else None)
                artwork = cache / f"{cid}.jpg"
                if not artwork.is_file():
                    fetch_artwork(album["artworkUrl100"], artwork)
                if track is not None:
                    with Image.open(artwork) as source:
                        image = ImageOps.fit(source.convert("RGB"), (SIDE, SIDE),
                                             Image.Resampling.LANCZOS)
                    raw_title = track["trackName"]
                    if " (feat." in raw_title:
                        raw_title = raw_title.split(" (feat.", 1)[0].strip()
                    title = raw_title
                    artist = album.get("artistName") or track.get("artistName", artist)
                    duration = max(1, round((track.get("trackTimeMillis") or duration * 1000) / 1000))
            except (OSError, KeyError, ValueError, StopIteration):
                pass
        if image is None:
            image = procedural_cover(index, hue)
        accent = extract_waveform_color(image, hue)
        pixels = encode_pixels(image.convert("RGBA").tobytes(), "rgb565", (0, 0, 0))
        yield title, artist, duration, accent, pixels


def bake_fonts(args):
    from PIL import ImageFont
    from bake_font import generate, parse_charset, rasterize_font

    roles = ("Title", "Artist", "Time")
    for family, license_text in font_sources(args):
        try:
            definitions = []
            for tier, sizes in (("Small", (21, 18, 14)), ("Large", (32, 28, 22))):
                for role, size in zip(roles, sizes):
                    path, index = family[0 if role == "Title" else 1]
                    font = ImageFont.truetype(str(path), size, index=index,
                                              layout_engine=ImageFont.Layout.BASIC)
                    baked = rasterize_font(font, parse_charset("32-126"))
                    if role == "Time":
                        digits = [glyph for glyph in baked[2] if 48 <= glyph.codepoint <= 57]
                        advance = max(glyph.advance for glyph in digits)
                        for glyph in digits:
                            glyph.x_offset += (advance - glyph.advance) // 2
                            glyph.advance = advance
                    definitions.append(generate(f"k{tier}{role}", 4, *baked).split("\n\n", 2)[2])
            return definitions, license_text
        except OSError:
            continue
    raise SystemExit("No usable sans-serif font for the dynamic island example")


def array(lines, name, value_type, values):
    lines.append(f"inline constexpr {value_type} {name}[] = {{")
    values = iter(values)
    while chunk := list(itertools.islice(values, 16)):
        lines.append("    " + ", ".join(hex(v) for v in chunk) + ",")
    lines.append("};")


def main():
    parser = argparse.ArgumentParser()
    for name in ("downloads", "output", "bakers"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    parser.add_argument("--offline", action="store_true")
    parser.add_argument("--uv")
    args = parser.parse_args()
    try:
        import PIL
    except ImportError:
        if not args.uv:
            raise SystemExit("Pillow or uv is required to bake the dynamic island assets")
        index = sys.argv.index("--uv")
        command = [args.uv, "run", "--no-project", "--with", "pillow"]
        if args.offline:
            command.append("--offline")
        return subprocess.run(command + ["python3", __file__, *sys.argv[1:index],
                                         *sys.argv[index + 2:]]).returncode

    sys.path.insert(0, str(args.bakers))
    fonts, license_text = bake_fonts(args)
    lines = ["#pragma once", '#include "mooncake_ui/render/canvas.h"']
    if license_text:
        safe = license_text.replace("*/", "* /").replace("/*", "/ *").strip()
        lines.extend(("/*", safe, "*/"))
    lines.extend(("namespace mcui::examples::island::assets {", *fonts))

    for tier, scale in (("Small", 1.20), ("Large", 1.79)):
        for icon, w_pt, h_pt in ICON_SPECS:
            w = max(8, round(w_pt * scale))
            h = max(8, round(h_pt * scale))
            name = f"k{tier}{icon}"
            array(lines, name + "Data", "uint8_t", make_icon(icon, w, h))
            lines.append(f"inline constexpr render::AlphaMaskAsset {name}"
                         f"{{{name}Data, {w}, {h}, {w}, 8}};")

    lines.append("struct Track { const char* title; const char* artist; int seconds; "
                 "uint32_t accent; const uint16_t* cover; };")
    tracks = []
    for index, (title, artist, duration, accent, pixels) in enumerate(bake_albums(args)):
        array(lines, f"kCover{index}", "uint16_t", pixels)
        tracks.append(f"    {{{cpp_string(title)}, {cpp_string(artist)}, {duration}, "
                      f"{hex(accent)}, kCover{index}}},")
    lines.extend(("inline constexpr Track kTracks[] = {", *tracks, "};", "}", ""))
    write_cache(args.output / "l1_dynamic_island_assets.h", "\n".join(lines).encode())
    return 0


if __name__ == "__main__":
    sys.exit(main())
