import argparse
import subprocess
import sys
import tempfile
from http.client import HTTPException
from pathlib import Path
from urllib.error import URLError
from urllib.request import urlopen

FONT_SOURCE = (
    "https://raw.githubusercontent.com/googlefonts/inter-gf-tight/"
    "c194f94c60b569b47876811321f5ef1f0c2614a2"
)
FONT_NAME = "InterTight-Regular.ttf"
LABEL_SIZE = 14


def download(url, path):
    if not path.is_file():
        with urlopen(url, timeout=12) as response:
            data = response.read()
        with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as temporary:
            temporary.write(data)
        Path(temporary.name).replace(path)
    return path


def bake(args, directory):
    args.downloads.mkdir(parents=True, exist_ok=True)
    license_path = download(f"{FONT_SOURCE}/OFL.txt", args.downloads / "InterTight-OFL.txt")
    font = download(f"{FONT_SOURCE}/fonts/ttf/{FONT_NAME}", args.downloads / FONT_NAME)
    header = directory / "font.h"
    subprocess.run(
        [sys.executable, str(args.baker), str(font), str(header), "--format", "ttf",
         "--size", str(LABEL_SIZE), "--charset", "32-126", "--bpp", "4", "--name", "kLabelFont"],
        check=True,
    )
    return (license_path.read_text(encoding="utf-8").strip(),
            header.read_text(encoding="utf-8").split("\n\n", 2)[2])


def write_header(path, baked):
    lines = ["#pragma once", ""]
    if baked is not None:
        license_text, definitions = baked
        safe = license_text.replace("*/", "* /").replace("/*", "/ *").strip()
        lines.extend([f"/*\n{safe}\n*/", ""])
    lines.extend(['#include "mooncake_ui/render/font.h"', "",
                  "namespace mcui::examples::l1_thinking_orb::assets {", ""])
    flag = "true" if baked is not None else "false"
    lines.append(f"inline constexpr bool kHasBakedFont = {flag};")
    value = "nullptr"
    if baked is not None:
        lines.extend(["", "namespace detail {", "", definitions, "}", ""])
        value = "&detail::kLabelFont"
    lines.extend([f"inline const render::BitmapFont* LabelFont() {{ return {value}; }}", "", "}", ""])
    temporary = path.with_suffix(".tmp")
    temporary.write_text("\n".join(lines), encoding="utf-8")
    temporary.replace(path)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--downloads", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--baker", type=Path, required=True)
    parser.add_argument("--uv")
    parser.add_argument("--fallback", action="store_true")
    parser.add_argument("--warn-missing-pillow", action="store_true")
    args = parser.parse_args()

    if args.uv and not args.fallback:
        runner = [args.uv, "run", "--with", "pillow", "python3"]
        probe = subprocess.run(runner + ["-c", "import PIL"], capture_output=True, check=False)
        if probe.returncode == 0:
            return subprocess.run(
                runner + [__file__, "--downloads", str(args.downloads), "--output",
                          str(args.output), "--baker", str(args.baker)],
                check=False,
            ).returncode
        args.fallback = True
        args.warn_missing_pillow = True
    if args.warn_missing_pillow:
        print("Warning: Pillow unavailable; using the built-in orb label font", file=sys.stderr)

    args.output.mkdir(parents=True, exist_ok=True)
    baked = None
    if not args.fallback:
        with tempfile.TemporaryDirectory(dir=args.output) as temporary:
            try:
                baked = bake(args, Path(temporary))
            except (URLError, HTTPException, ConnectionError, TimeoutError) as error:
                reason = " ".join(str(error).split())
                print(f"Warning: Inter Tight download failed ({reason}); "
                      "using the built-in orb label font", file=sys.stderr)
    write_header(args.output / "l1_thinking_orb_assets.h", baked)
    if baked is not None:
        print(f"Baked Inter Tight ({LABEL_SIZE} px, 4-bit) for the orb label")
    return 0


if __name__ == "__main__":
    sys.exit(main())
