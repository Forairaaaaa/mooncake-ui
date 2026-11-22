import json
import re
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path


BAKER = Path(__file__).resolve().parents[2] / "tools" / "asset_baker" / "bake_icon.py"
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"


def chunk(kind, payload):
    return struct.pack(">I", len(payload)) + kind + payload + struct.pack(
        ">I", zlib.crc32(kind + payload))


def png_fixture(color, channels, depth=8, interlace=0):
    first = bytes((index * 31 + 9) % 256 for index in range(3 * channels))
    samples = [bytes((byte + shift) % 256 for byte in first)
               for shift in (0, 11, 42, 87, 122)]
    data = bytearray()
    previous = bytes(len(first))
    for kind, row in enumerate(samples):
        data.append(kind)
        for index, value in enumerate(row):
            left = row[index - channels] if index >= channels else 0
            up = previous[index]
            corner = previous[index - channels] if index >= channels else 0
            prediction = left + up - corner
            nearest = min((left, up, corner), key=lambda pixel: abs(pixel - prediction))
            data.append((value - (0, left, up, (left + up) // 2, nearest)[kind]) % 256)
        previous = row
    header = struct.pack(">IIBBBBB", 3, len(samples), depth, color, 0, 0, interlace)
    compressed = zlib.compress(data)
    png = (PNG_SIGNATURE + chunk(b"IHDR", header) + chunk(b"IDAT", compressed[:5])
           + chunk(b"IDAT", compressed[5:]) + chunk(b"IEND", b""))
    if color == 2:
        coverage = [bytes((77 * r + 150 * g + 29 * b) >> 8
                          for r, g, b in zip(row[0::3], row[1::3], row[2::3]))
                    for row in samples]
    else:
        coverage = [row[channels - 1::channels] for row in samples]
    return png, coverage


class BakeIconTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.directory = Path(directory.name)

    def invoke(self, name, content, *options):
        source = self.directory / name
        source.write_bytes(content)
        output = self.directory / "asset.h"
        output.unlink(missing_ok=True)
        result = subprocess.run([sys.executable, str(BAKER), str(source), str(output), *options],
                                capture_output=True, text=True)
        return result, output

    def assert_header(self, output, width, height, stride, bpp, data, name="kBakedIcon"):
        header = output.read_text(encoding="utf-8")
        self.assertIn('#include "mooncake_ui/render/canvas.h"', header)
        self.assertIn(f"inline constexpr uint8_t {name}Data[]", header)
        self.assertIn(f"inline constexpr mcui::render::AlphaMaskAsset {name}", header)
        self.assertIn(f"{name}Data, {width}, {height}, {stride}, {bpp}", header)
        self.assertEqual(bytes(int(value, 16) for value in re.findall(r"0x[0-9a-f]{2}", header)),
                         bytes(data))
        self.assertNotRegex(header, r"//|/\*")

    def test_json_packing_rounding_and_inversion(self):
        source = json.dumps({"rows": [".#7", [8, 128, 247]]}).encode()
        cases = (
            (1, False, [0x40, 0x60]), (1, True, [0xA0, 0x80]),
            (4, False, [0x0F, 0x70, 0x08, 0xF0]), (4, True, [0xF0, 0x80, 0xF7, 0]),
            (8, False, [0, 255, 119, 8, 128, 247]), (8, True, [255, 0, 136, 247, 127, 8]),
        )
        for bpp, invert, expected in cases:
            with self.subTest(bpp=bpp, invert=invert):
                options = ["--format", "json", "--bpp", str(bpp), "--name", "kTestIcon"]
                if invert:
                    options.append("--invert")
                result, output = self.invoke("coverage.grid", source, *options)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assert_header(output, 3, 2, len(expected) // 2, bpp, expected, "kTestIcon")
        result, output = self.invoke("coverage.JSON", source)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assert_header(output, 3, 2, 2, 4, [0x0F, 0x70, 0x08, 0xF0])

    def test_png_all_color_types_and_filters(self):
        for color, channels in ((0, 1), (2, 3), (4, 2), (6, 4)):
            data, coverage = png_fixture(color, channels)
            for bpp in (1, 4, 8):
                for invert in (False, True):
                    with self.subTest(color=color, bpp=bpp, invert=invert):
                        options = ["--bpp", str(bpp)] + (["--invert"] if invert else [])
                        result, output = self.invoke("icon.png", data, *options)
                        self.assertEqual(result.returncode, 0, result.stderr)
                        packed = bytearray()
                        stride = (3 * bpp + 7) // 8
                        for row in coverage:
                            levels = [255 - alpha if invert else alpha for alpha in row]
                            if bpp == 1:
                                packed.append(sum((value >= 128) << (7 - index)
                                                  for index, value in enumerate(levels)))
                            elif bpp == 4:
                                high, low, last = [(value + 8) // 17 for value in levels]
                                packed.extend(((high << 4) | low, last << 4))
                            else:
                                packed.extend(levels)
                        self.assert_header(output, 3, 5, stride, bpp, packed)

    def test_rejects_bad_input_without_writing(self):
        png, _ = png_fixture(6, 4)
        cases = (
            ("fill.png", b"bad png", (), "signature"),
            ("fill.png", png_fixture(0, 1, depth=4)[0], (), "8-bit"),
            ("fill.png", png_fixture(6, 4, interlace=1)[0], (), "interlacing"),
            ("fill.png", png[:-1], (), "truncated"),
            ("fill.png", png[:-1] + b"x", (), "CRC"),
            ("fill.json", b'{"rows":["..","."]}', (), "same width"),
            ("fill.json", b'{"rows":[[true]]}', (), "integers"),
            ("fill.json", b'{"rows":["?"]}', (), "coverage character"),
            ("fill.json", b'{"rows":["#"]}', ("--name", "bad-name"), "C++ identifier"),
            ("fill.json", b'{"rows":["#"]}', ("--name", "class"), "C++ identifier"),
        )
        for name, data, options, expected_error in cases:
            with self.subTest(name=name, error=expected_error, options=options):
                result, output = self.invoke(name, data, *options)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(expected_error, result.stderr)
                self.assertFalse(output.exists())


if __name__ == "__main__":
    unittest.main()
