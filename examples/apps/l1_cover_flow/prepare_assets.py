import argparse
import itertools
import json
import re
import subprocess
import sys
import time
import unicodedata
from http.client import HTTPException
from pathlib import Path
from urllib.request import urlopen

FONT_SOURCE = (
    "https://raw.githubusercontent.com/googlefonts/inter-gf-tight/"
    "c194f94c60b569b47876811321f5ef1f0c2614a2"
)
FONTS = (
    ("StatusFont", 22, 0),
    ("CaptionFont", 25, 0),
    ("CardTitleFont", 28, 0),
    ("CardArtistFont", 23, 1),
    ("CardTrackFont", 24, 0),
)
SYSTEM_FAMILIES = (
    ("/System/Library/Fonts/HelveticaNeue.ttc", 1, "/System/Library/Fonts/HelveticaNeue.ttc"),
    ("/System/Library/Fonts/Helvetica.ttc", 1, "/System/Library/Fonts/Helvetica.ttc"),
    ("/System/Library/Fonts/Supplemental/Arial Bold.ttf", 0,
     "/System/Library/Fonts/Supplemental/Arial.ttf"),
    ("/System/Library/Fonts/SFNS.ttf", 0, "/System/Library/Fonts/SFNS.ttf"),
    ("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", 0,
     "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"),
    ("/usr/share/fonts/truetype/liberation2/LiberationSans-Bold.ttf", 0,
     "/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf"),
    ("C:/Windows/Fonts/arialbd.ttf", 0, "C:/Windows/Fonts/arial.ttf"),
)

# Public iTunes Search/Lookup collection IDs fetched at build time (never committed to repo).
ITUNES_ALBUM_IDS = (
    617154241,   # Daft Punk - Random Access Memories
    1474815798,  # The Beatles - Abbey Road
    1065975633,  # Pink Floyd - The Wall
    269572838,   # Michael Jackson - Thriller
    594061854,   # Fleetwood Mac - Rumours
    300865074,   # Miles Davis - Kind of Blue
    1109714933,  # Radiohead - In Rainbows
    1122782080,  # Coldplay - Parachutes
    6781023399,  # Queen - A Night At The Opera
    850571319,   # Gorillaz - Demon Days
    6829015491,  # Stevie Wonder - Songs In The Key Of Life
    697194953,   # Daft Punk - Discovery
    1499385848,  # The Weeknd - After Hours
)
COVER_SIZE = 256
MAX_TRACKS_PER_ALBUM = 16


def write_cache(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_suffix(path.suffix + ".tmp")
    temporary.write_bytes(data)
    temporary.replace(path)


def download(url, path, timeout=10):
    if not path.is_file():
        with urlopen(url, timeout=timeout) as response:
            write_cache(path, response.read())


def to_ascii(text):
    text = text.replace("\u2019", "'").replace("\u2018", "'")
    text = text.replace("\u201c", '"').replace("\u201d", '"')
    text = text.replace("\u2013", "-").replace("\u2014", "-")
    text = unicodedata.normalize("NFKD", text).encode("ascii", "ignore").decode("ascii")
    return re.sub(r"\s+", " ", text).strip()


def cpp_string(text):
    escaped = to_ascii(text).replace("\\", "\\\\").replace('"', '\\"')
    return f'"{escaped}"'


def format_duration(ms):
    total_sec = max(1, int(round((ms or 0) / 1000.0)))
    return f"{total_sec // 60}:{total_sec % 60:02d}"


def font_sources(args):
    bold = args.downloads / "InterTight-Bold.ttf"
    medium = args.downloads / "InterTight-Medium.ttf"
    license_file = args.downloads / "InterTight-OFL.txt"
    if not args.offline and not (bold.is_file() and medium.is_file()):
        args.downloads.mkdir(parents=True, exist_ok=True)
        try:
            download(f"{FONT_SOURCE}/fonts/ttf/{bold.name}", bold, timeout=5)
            download(f"{FONT_SOURCE}/fonts/ttf/{medium.name}", medium, timeout=5)
        except (HTTPException, OSError):
            print("Cover Flow font download unavailable, checking local fonts")

    if not args.offline and (bold.is_file() or medium.is_file()) and not license_file.is_file():
        try:
            download(f"{FONT_SOURCE}/OFL.txt", license_file, timeout=5)
        except (HTTPException, OSError):
            print("Cover Flow font license download unavailable")

    if bold.is_file() and medium.is_file() and license_file.is_file():
        yield ((bold, 0), (medium, 0)), license_file.read_text(encoding="utf-8")

    for sys_bold, index, normal in SYSTEM_FAMILIES:
        regular = Path(normal)
        if regular.is_file():
            title = (Path(sys_bold), index) if Path(sys_bold).is_file() else (regular, 0)
            yield (title, (regular, 0)), ""

    if (bold.is_file() or medium.is_file()) and license_file.is_file():
        font = bold if bold.is_file() else medium
        yield ((font, 0), (font, 0)), license_file.read_text(encoding="utf-8")


def bake_fonts(args):
    from PIL import ImageFont

    sys.dont_write_bytecode = True
    sys.path.insert(0, str(args.bakers))
    from bake_font import generate, parse_charset, rasterize_font

    charset = parse_charset("32-126")
    for sources, license_text in font_sources(args):
        try:
            fonts = [
                ImageFont.truetype(str(sources[source][0]), size, index=sources[source][1],
                                   layout_engine=ImageFont.Layout.BASIC)
                for _, size, source in FONTS
            ]
        except OSError:
            continue
        definitions = [
            generate(f"k{role}", 4, *rasterize_font(font, charset)).split("\n\n", 2)[2]
            for (role, _, _), font in zip(FONTS, fonts)
        ]
        names = ", ".join(
            f"{' '.join(font.getname())} {size}px" for (_, size, _), font in zip(FONTS, fonts)
        )
        print(f"Baked Cover Flow 4-bit fonts ({names})")
        return definitions, license_text
    return [], ""


def has_complete_album_metadata(results):
    collection = next((r for r in results if r.get("wrapperType") == "collection"), None)
    if collection is None or not collection.get("artworkUrl100"):
        return False
    tracks = [r for r in results if r.get("wrapperType") == "track" and r.get("trackName")]
    return len(tracks) >= 7


def cached_metadata_complete(meta_path):
    if not meta_path.is_file():
        return False
    try:
        payload = json.loads(meta_path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return False
    return has_complete_album_metadata(payload.get("results", []))


def fetch_album_metadata(albums_dir):
    missing = [cid for cid in ITUNES_ALBUM_IDS if not cached_metadata_complete(albums_dir / f"{cid}.json")]
    if not missing:
        return

    ids = ",".join(map(str, missing))
    url = f"https://itunes.apple.com/lookup?id={ids}&entity=song&country=US"
    try:
        with urlopen(url, timeout=15) as response:
            payload = json.load(response)
    except (HTTPException, OSError, ValueError) as error:
        print(f"Cover Flow iTunes batch lookup unavailable: {error}")
        return

    grouped = {cid: [] for cid in missing}
    for result in payload.get("results", []):
        cid = result.get("collectionId")
        if cid in grouped:
            grouped[cid].append(result)

    for cid, results in grouped.items():
        if has_complete_album_metadata(results):
            metadata = {"resultCount": len(results), "results": results}
            write_cache(albums_dir / f"{cid}.json", json.dumps(metadata).encode("utf-8"))


def fetch_artwork(url, path):
    try:
        download(url.replace("100x100bb", "300x300bb"), path, timeout=8)
    except (HTTPException, OSError):
        time.sleep(0.25)
        try:
            download(url, path, timeout=8)
        except (HTTPException, OSError):
            pass


def bake_albums(args):
    from PIL import Image

    sys.dont_write_bytecode = True
    sys.path.insert(0, str(args.bakers))
    from bake_image import encode_pixels

    albums_dir = args.downloads / "albums"
    if not args.offline:
        fetch_album_metadata(albums_dir)

    albums = []
    for cid in ITUNES_ALBUM_IDS:
        meta_path = albums_dir / f"{cid}.json"
        img_path = albums_dir / f"{cid}.jpg"
        if not meta_path.is_file():
            continue
        try:
            payload = json.loads(meta_path.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            continue
        results = payload.get("results", [])
        collection = next((r for r in results if r.get("wrapperType") == "collection"), None)
        if collection is None:
            continue
        tracks = [r for r in results if r.get("wrapperType") == "track" and r.get("trackName")]
        if len(tracks) < 7:
            continue
        artwork_url = collection.get("artworkUrl100", "")
        if not artwork_url:
            continue
        if not args.offline and not img_path.is_file():
            fetch_artwork(artwork_url, img_path)
        if not img_path.is_file():
            continue
        try:
            with Image.open(img_path) as image:
                rgb = image.convert("RGBA")
                side = min(rgb.width, rgb.height)
                left = (rgb.width - side) // 2
                top = (rgb.height - side) // 2
                cropped = rgb.crop((left, top, left + side, top + side))
                resized = cropped.resize((COVER_SIZE, COVER_SIZE), Image.Resampling.LANCZOS)
                pixels = list(encode_pixels(resized.tobytes(), "rgb565", (0, 0, 0)))
        except OSError:
            continue
        albums.append({
            "id": cid,
            "title": to_ascii(collection.get("collectionName", "")),
            "artist": to_ascii(collection.get("artistName", "")),
            "tracks": [
                (to_ascii(t.get("trackName", "")), format_duration(t.get("trackTimeMillis")))
                for t in tracks[:MAX_TRACKS_PER_ALBUM]
            ],
            "pixels": pixels,
        })

    if len(albums) < 7:
        if not args.offline:
            print("Cover Flow iTunes catalog unavailable, using procedural fallback")
        return []

    print(f"Baked Cover Flow catalog ({len(albums)} albums from iTunes Lookup API, "
          f"{COVER_SIZE}x{COVER_SIZE} RGB565)")
    return albums


def write_header(output, font_defs, license_text, albums):
    lines = [
        "#pragma once",
        "",
        "#include <cstdint>",
        "",
        '#include "mooncake_ui/render/font.h"',
        '#include "mooncake_ui/render/surface.h"',
        "",
    ]
    if license_text:
        safe = license_text.replace("*/", "* /").replace("/*", "/ *").strip()
        lines.extend(("/*", safe, "*/", ""))
    lines.extend((
        "namespace mcui::examples::cover_flow::assets {",
        "",
        "struct BakedTrack {",
        "  const char* title;",
        "  const char* duration;",
        "};",
        "",
        "struct BakedAlbum {",
        "  const char* title;",
        "  const char* artist;",
        "  const BakedTrack* tracks;",
        "  int track_count;",
        "  const render::SurfaceView* cover;",
        "};",
        "",
    ))
    lines.extend(font_defs)
    for role, _, _ in FONTS:
        value = f"&k{role}" if font_defs else "nullptr"
        lines.append(f"inline const render::BitmapFont* {role}() {{ return {value}; }}")
    lines.append("")

    if albums:
        for idx, album in enumerate(albums):
            lines.append(f"inline constexpr uint16_t kCoverData{idx}[] = {{")
            it = iter(album["pixels"])
            while chunk := list(itertools.islice(it, 12)):
                lines.append("    " + ", ".join(f"0x{v:04x}" for v in chunk) + ",")
            lines.append("};")
            lines.append(
                f"inline constexpr render::SurfaceView kCoverView{idx}{{"
                f"kCoverData{idx}, {COVER_SIZE}, {COVER_SIZE}, {COVER_SIZE * 2}, "
                f"render::PixelFormat::kRgb565}};"
            )
            lines.append(f"inline constexpr BakedTrack kTracks{idx}[] = {{")
            for title, duration in album["tracks"]:
                lines.append(f"    {{{cpp_string(title)}, {cpp_string(duration)}}},")
            lines.append("};")
            lines.append("")
        lines.append("inline constexpr BakedAlbum kFetchedAlbums[] = {")
        for idx, album in enumerate(albums):
            lines.append(
                f"    {{{cpp_string(album['title'])}, {cpp_string(album['artist'])}, "
                f"kTracks{idx}, {len(album['tracks'])}, &kCoverView{idx}}},"
            )
        lines.append("};")
        lines.append(f"inline constexpr int AlbumCount() {{ return {len(albums)}; }}")
        lines.append("inline const BakedAlbum* AlbumAt(int index) { return &kFetchedAlbums[index]; }")
    else:
        lines.append("inline constexpr int AlbumCount() { return 0; }")
        lines.append("inline const BakedAlbum* AlbumAt(int) { return nullptr; }")

    lines.extend(("", "}", ""))

    output.mkdir(parents=True, exist_ok=True)
    header = output / "l1_cover_flow_assets.h"
    temporary = header.with_suffix(".tmp")
    temporary.write_text("\n".join(lines), encoding="utf-8")
    temporary.replace(header)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--downloads", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--bakers", type=Path, required=True)
    parser.add_argument("--offline", action="store_true")
    parser.add_argument("--uv")
    args = parser.parse_args()

    font_defs, license_text, albums = [], "", []
    try:
        font_defs, license_text = bake_fonts(args)
        albums = bake_albums(args)
    except ImportError as error:
        if error.name != "PIL":
            raise
        if args.uv:
            uv_index = sys.argv.index("--uv")
            forwarded = sys.argv[1:uv_index] + sys.argv[uv_index + 2:]
            command = [args.uv, "run", "--no-project", "--with", "pillow"]
            if args.offline:
                command.append("--offline")
            command += ["python3"]
            if subprocess.run(command + ["-c", "import PIL"], capture_output=True).returncode == 0:
                return subprocess.run(command + [__file__, *forwarded]).returncode
        print("Cover Flow typography/covers unavailable: Python could not import Pillow",
              file=sys.stderr)
    else:
        if not font_defs:
            print("Cover Flow typography unavailable: no usable sans-serif font", file=sys.stderr)

    write_header(args.output, font_defs, license_text, albums)
    return 0


if __name__ == "__main__":
    sys.exit(main())
