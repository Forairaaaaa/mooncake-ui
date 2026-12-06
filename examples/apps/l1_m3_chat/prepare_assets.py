import argparse
from http.client import HTTPException
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from urllib.request import urlopen

GOOGLE_FONTS = "https://raw.githubusercontent.com/google/fonts/main/ofl"
FAMILIES = (
    ("James", "lora", "Lora%5Bwght%5D.ttf", 700, 19),
    ("Me", "plusjakartasans", "PlusJakartaSans%5Bwght%5D.ttf", 500, 18),
    ("Aisha", "playpensans", "PlaypenSans%5Bwght%5D.ttf", 600, 19),
)
# Locally installed open-licensed fonts paired with their system license/copyright notice.
OPEN_SYSTEM_FONTS = {
    "James": (
        ("/usr/share/fonts/truetype/dejavu/DejaVuSerif-Bold.ttf",
         "/usr/share/doc/fonts-dejavu-core/copyright"),
        ("/usr/share/fonts/truetype/liberation2/LiberationSerif-Bold.ttf",
         "/usr/share/doc/fonts-liberation2/copyright"),
    ),
    "Me": (
        ("/usr/share/fonts/truetype/lato/Lato-Medium.ttf",
         "/usr/share/doc/fonts-lato/copyright"),
        ("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
         "/usr/share/doc/fonts-dejavu-core/copyright"),
        ("/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf",
         "/usr/share/doc/fonts-liberation2/copyright"),
    ),
    "Aisha": (
        ("/usr/share/fonts/truetype/lato/Lato-SemiboldItalic.ttf",
         "/usr/share/doc/fonts-lato/copyright"),
        ("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
         "/usr/share/doc/fonts-dejavu-core/copyright"),
        ("/usr/share/fonts/truetype/liberation2/LiberationSans-Bold.ttf",
         "/usr/share/doc/fonts-liberation2/copyright"),
    ),
}
AILERON_NOTICE = (
    "Fallback font: Aileron Regular (bundled by Pillow ImageFont.load_default), "
    "CC0 1.0 Universal (Public Domain)."
)


def write_atomic(destination, payload):
    destination.parent.mkdir(parents=True, exist_ok=True)
    mode = "wb" if isinstance(payload, (bytes, bytearray)) else "w"
    kwargs = {} if mode == "wb" else {"encoding": "utf-8"}
    tmp_path = None
    try:
        with tempfile.NamedTemporaryFile(
            mode=mode,
            dir=destination.parent,
            prefix=f".{destination.name}.",
            suffix=".tmp",
            delete=False,
            **kwargs,
        ) as handle:
            tmp_path = Path(handle.name)
            handle.write(payload)
        os.replace(tmp_path, destination)
    except BaseException:
        if tmp_path is not None:
            tmp_path.unlink(missing_ok=True)
        raise


def fetch(url, destination):
    if not destination.is_file():
        try:
            with urlopen(url, timeout=20) as response:
                data = response.read()
        except (HTTPException, OSError) as error:
            raise OSError(f"Failed to download {url}: {error}") from error
        write_atomic(destination, data)
    return destination


def resolve_font(args, role, directory, filename):
    cached_font = args.downloads / directory / "variable.ttf"
    cached_license = args.downloads / directory / "OFL.txt"
    if not args.offline:
        base = f"{GOOGLE_FONTS}/{directory}"
        font_path = fetch(f"{base}/{filename}", cached_font)
        license_path = fetch(f"{base}/OFL.txt", cached_license)
        return font_path, license_path.read_text(encoding="utf-8").strip(), True

    if cached_font.is_file() and cached_license.is_file():
        return cached_font, cached_license.read_text(encoding="utf-8").strip(), True

    for font_candidate, license_candidate in OPEN_SYSTEM_FONTS[role]:
        font_path = Path(font_candidate)
        license_path = Path(license_candidate)
        if font_path.is_file() and license_path.is_file():
            return font_path, license_path.read_text(encoding="utf-8").strip(), False

    return None, AILERON_NOTICE, False


def sanitize_comment(text):
    return text.replace("*/", "* /").replace("/*", "/ *").strip()


def bake(args):
    from PIL import ImageFont

    sys.dont_write_bytecode = True
    sys.path.insert(0, str(args.bakers))
    from bake_font import generate, parse_charset, rasterize_font

    glyphs = parse_charset("32-126,U+2018-U+2019")
    header = ['#pragma once', '', '#include "mooncake_ui/render/font.h"', '',
              'namespace mcui::examples::m3_chat::assets {', '']
    seen_notices = set()
    for role, directory, filename, weight, pixels in FAMILIES:
        path, notice, variable = resolve_font(args, role, directory, filename)
        if notice and notice not in seen_notices:
            seen_notices.add(notice)
            header += ["/*", sanitize_comment(notice), "*/", ""]

        sizes = [("Compact", pixels), ("Portrait", (pixels * 3 + 1) // 2)]
        if role == "Me":
            sizes += [("CompactLabel", 14), ("PortraitLabel", 21)]
        for variant, size in sizes:
            if path is not None:
                font = ImageFont.truetype(str(path), size, layout_engine=ImageFont.Layout.BASIC)
                if variable:
                    font.set_variation_by_axes([weight])
                name = " ".join(font.getname())
            else:
                try:
                    font = ImageFont.load_default(size=size)
                except (ImportError, TypeError) as error:
                    raise ValueError(
                        f"No open-licensed fallback font for {role} and Pillow lacks scalable "
                        "FreeType ImageFont.load_default(size=...)"
                    ) from error
                name = " ".join(font.getname()) if hasattr(font, "getname") else "Aileron Regular"
            print(f"Baked {role} {variant}: {name} {size}px"
                  + (f" weight {weight}" if variable else ""))
            definition = generate(f"k{role}{variant}", 4, *rasterize_font(font, glyphs))
            header.append(definition.split("\n\n", 2)[2])

    header += ["}", ""]
    write_atomic(args.output / "l1_m3_chat_assets.h", "\n".join(header))


def main():
    parser = argparse.ArgumentParser(description="Bake native 4-bit Material Expressive fonts.")
    parser.add_argument("--downloads", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--bakers", type=Path, default=Path(__file__).resolve().parents[3] /
                        "tools/asset_baker")
    parser.add_argument("--offline", action="store_true")
    parser.add_argument("--uv")
    args = parser.parse_args()
    try:
        bake(args)
    except ModuleNotFoundError as error:
        if error.name != "PIL":
            raise
        if not args.uv:
            parser.exit(1, "Pillow is required for chat font baking. Install it in the build Python.\n")
        index = sys.argv.index("--uv")
        command = [args.uv, "run", "--no-project", "--with", "pillow"]
        if args.offline:
            command.append("--offline")
        return subprocess.run(command + ["python3", __file__, *sys.argv[1:index],
                                         *sys.argv[index + 2:]]).returncode
    except (HTTPException, OSError, ValueError) as error:
        parser.exit(1, f"Chat font baking failed: {error}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
