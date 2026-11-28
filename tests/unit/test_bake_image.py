import os
import re
import shlex
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
BAKER = ROOT / "tools" / "asset_baker" / "bake_image.py"
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
FORMATS = {
    "rgb565": (2, "kRgb565"),
    "rgb565_swapped": (2, "kRgb565Swapped"),
    "argb8888": (4, "kArgb8888"),
}
RESERVED_NAMES = """
mcui std size_t ptrdiff_t nullptr_t max_align_t int8_t int16_t int32_t int64_t uint8_t
uint16_t uint32_t uint64_t intptr_t uintptr_t intmax_t uintmax_t NULL INT8_MIN INT8_MAX
INT16_MIN INT16_MAX INT32_MIN INT32_MAX INT64_MIN INT64_MAX UINT8_MAX UINT16_MAX UINT32_MAX
UINT64_MAX SIZE_MAX PTRDIFF_MIN PTRDIFF_MAX INTPTR_MIN INTPTR_MAX UINTPTR_MAX INTMAX_MIN
INTMAX_MAX UINTMAX_MAX
""".split()


def chunk(kind, payload=b""):
    return (struct.pack(">I", len(payload)) + kind + payload
            + struct.pack(">I", zlib.crc32(kind + payload)))


def png_header(width=1, height=1, depth=8, color=0, compression=0, filters=0, interlace=0):
    return chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, depth, color, compression,
                                     filters, interlace))


def png_fixture(color, channels):
    rows = [bytes((index * 31 + shift) % 256 for index in range(3 * channels))
            for shift in (9, 20, 51, 96, 131)]
    filtered = bytearray()
    previous = bytes(len(rows[0]))
    for kind, row in enumerate(rows):
        filtered.append(kind)
        for index, value in enumerate(row):
            left = row[index - channels] if index >= channels else 0
            up = previous[index]
            corner = previous[index - channels] if index >= channels else 0
            prediction = left + up - corner
            nearest = min((left, up, corner), key=lambda pixel: abs(pixel - prediction))
            filtered.append((value - (0, left, up, (left + up) // 2, nearest)[kind]) % 256)
        previous = row
    compressed = zlib.compress(filtered)
    return (PNG_SIGNATURE + png_header(3, len(rows), color=color)
            + chunk(b"IDAT", compressed[:5]) + chunk(b"IDAT", compressed[5:])
            + chunk(b"IEND")), rows


def pam_fixture(width, height, depth, samples, tuple_type=None):
    header = f"P7\n# sample fixture\nWIDTH {width}\nHEIGHT {height}\nDEPTH {depth}\nMAXVAL 255\n"
    if tuple_type is not None:
        header += f"TUPLTYPE {tuple_type}\n"
    return header.encode("ascii") + b"ENDHDR\n" + bytes(samples)


def expected_argb(red, green, blue, alpha=255):
    return int.from_bytes(bytes((alpha, *(round(channel * alpha / 255)
                                         for channel in (red, green, blue)))), "big")


class BakeImageTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.directory = Path(directory.name)

    def invoke(self, name, content, *options, output_name="asset.h"):
        source = self.directory / name
        source.write_bytes(content)
        output = self.directory / output_name
        environment = dict(os.environ, PYTHONDONTWRITEBYTECODE="1")
        result = subprocess.run([sys.executable, str(BAKER), str(source), str(output), *options],
                                capture_output=True, text=True, env=environment)
        return result, output

    def assert_header(self, output, width, height, pixel_format, data, name="kBakedImage"):
        header = output.read_bytes().decode("utf-8")
        self.assertTrue(header.startswith('#pragma once\n\n#include <cstdint>\n\n'
                                          '#include "mooncake_ui/render/surface.h"\n\n'))
        self.assertTrue(header.endswith("\n"))
        self.assertNotIn("\r", header)
        self.assertNotRegex(header, r"//|/\*")
        bytes_per_pixel, cpp_format = FORMATS[pixel_format]
        declaration = f"inline constexpr uint{8 * bytes_per_pixel}_t {name}Data[]"
        array = header.split(declaration + " = {\n", 1)[1].split("};\n", 1)[0]
        digits = 2 * bytes_per_pixel
        for line in array.splitlines():
            self.assertLessEqual(len(line), 100)
            self.assertRegex(line, rf"^    (?:0x[0-9a-f]{{{digits}}}, )*0x[0-9a-f]{{{digits}}},$")
        self.assertEqual([int(value, 16) for value in re.findall(r"0x[0-9a-f]+", array)], data)
        self.assertIn(f"inline constexpr mcui::render::SurfaceView {name}{{\n", header)
        self.assertIn(f"{name}Data, {width}, {height}, {width * bytes_per_pixel}, "
                      f"mcui::render::PixelFormat::{cpp_format}", header)

    def assert_rejected(self, name, content, options, error):
        result, output = self.invoke(name, content, *options)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(error, result.stderr)
        self.assertFalse(output.exists())

    def test_png_all_color_types_and_filters(self):
        for color, channels in ((0, 1), (2, 3), (4, 2), (6, 4)):
            with self.subTest(color=color):
                png, rows = png_fixture(color, channels)
                expected = []
                for row in rows:
                    for start in range(0, len(row), channels):
                        pixel = row[start:start + channels]
                        if channels <= 2:
                            gray = pixel[0]
                            pixel = (gray, gray, gray, *pixel[1:])
                        expected.append(expected_argb(*pixel))
                result, output = self.invoke("fixture.PNG", png, "--pixel-format", "argb8888")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assert_header(output, 3, 5, "argb8888", expected)

    def test_pam_all_depths_and_optional_tuple_type(self):
        cases = (
            ("GRAYSCALE", [10, 240], [0xff0a0a0a, 0xfff0f0f0]),
            ("GRAYSCALE_ALPHA", [127, 1, 128, 1], [0x01000000, 0x01010101]),
            ("RGB", [255, 1, 128, 4, 67, 2], [0xffff0180, 0xff044302]),
            ("RGB_ALPHA", [127, 128, 255, 1, 255, 240, 1, 0], [0x01000101, 0]),
        )
        for depth, (tuple_type, samples, expected) in enumerate(cases, 1):
            for header_tuple in (tuple_type, None):
                with self.subTest(depth=depth, tuple_type=header_tuple):
                    pam = pam_fixture(2, 1, depth, samples, header_tuple)
                    result, output = self.invoke("fixture.pam", pam, "--pixel-format", "argb8888")
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assert_header(output, 2, 1, "argb8888", expected)

    def test_ppm_comments_and_single_raster_delimiter(self):
        for first_byte in b" \t\n\r#":
            with self.subTest(first_byte=first_byte):
                ppm = b"P6\n# width\n2\t# height\r\n1\n255\n" + bytes(
                    (first_byte, 0x23, 0x0a, 0xff, 0, 7))
                result, output = self.invoke("fixture.PPM", ppm, "--pixel-format", "argb8888")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assert_header(output, 2, 1, "argb8888", [0xff00230a | first_byte << 16,
                                                            0xffff0007])

    def test_rgb565_and_swapped(self):
        ppm = b"P6\n2 2\n255\n" + bytes((255, 0, 0, 0, 255, 0, 0, 0, 255, 247, 251, 247))
        result, output = self.invoke("fixture.ppm", ppm)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assert_header(output, 2, 2, "rgb565", [0xf800, 0x07e0, 0x001f, 0xf7de])
        result, output = self.invoke("fixture.raw", ppm, "--input-format", "ppm",
                                     "--pixel-format", "rgb565_swapped", "--name", "kPanelImage")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assert_header(output, 2, 2, "rgb565_swapped", [0x00f8, 0xe007, 0x1f00, 0xdef7],
                           "kPanelImage")

    def test_argb8888_rounding_and_background_independence(self):
        pam = pam_fixture(4, 1, 4, (127, 128, 255, 1, 255, 1, 128, 128,
                                    255, 255, 255, 0, 3, 151, 249, 255))
        for options in ((), ("--bg", "aAbBcC")):
            with self.subTest(options=options):
                result, output = self.invoke("fixture.pam", pam, "--pixel-format", "argb8888",
                                             *options)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assert_header(output, 4, 1, "argb8888",
                                   [0x01000101, 0x80800140, 0x00000000, 0xff0397f9])

    def test_background_compositing_in_both_rgb565_formats(self):
        pam = pam_fixture(3, 1, 4, (255, 0, 255, 0, 8, 4, 8, 128, 255, 128, 0, 255))
        cases = (("rgb565", [0x0000, 0x0821, 0xfc00]),
                 ("rgb565_swapped", [0x0000, 0x2108, 0x00fc]))
        for pixel_format, expected in cases:
            with self.subTest(pixel_format=pixel_format):
                result, output = self.invoke("fixture.pam", pam, "--pixel-format", pixel_format,
                                             "--bg", "070307")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assert_header(output, 3, 1, pixel_format, expected)

    def test_transparency_requires_background_for_both_rgb565_formats(self):
        pam = pam_fixture(2, 1, 4, (255, 0, 0, 255, 255, 0, 0, 254))
        for pixel_format in ("rgb565", "rgb565_swapped"):
            with self.subTest(pixel_format=pixel_format):
                self.assert_rejected("fixture.pam", pam, ("--pixel-format", pixel_format),
                                     "--bg RRGGBB or --pixel-format argb8888")

    def test_identifier_validation_uses_the_closed_list(self):
        ppm = b"P6\n1 1\n255\n\xff\0\0"
        for name in (*RESERVED_NAMES, "_hidden", "a__b", "9image", "bad-name", "图",
                     "class", "or_eq", "co_await"):
            with self.subTest(name=name):
                self.assert_rejected("fixture.ppm", ppm, ("--name", name), "C++ identifier")
        for name in ("rgb565Data_2", "INT_LEAST8_MAX"):
            with self.subTest(name=name):
                result, output = self.invoke("fixture.ppm", ppm, "--name", name)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assert_header(output, 1, 1, "rgb565", [0xf800], name)

    def test_invalid_options(self):
        ppm = b"P6\n1 1\n255\n\xff\0\0"
        for background in ("", "#123456", "12345", "1234567", "12g456", "123456 "):
            with self.subTest(background=background):
                self.assert_rejected("fixture.ppm", ppm, ("--bg", background), "RRGGBB")
        self.assert_rejected("fixture.raw", ppm, (), "cannot infer input format")
        self.assert_rejected("fixture.ppm", ppm, ("--input-format", "jpeg"), "invalid choice")
        self.assert_rejected("fixture.ppm", ppm, ("--pixel-format", "alpha8"), "invalid choice")

    def test_rejects_invalid_png(self):
        header = png_header()
        compressed = zlib.compress(b"\0\xff")
        data = chunk(b"IDAT", compressed)
        end = chunk(b"IEND")
        valid = header + data + end
        cases = (
            (valid[:-1], "truncated"),
            (valid[:-1] + bytes((valid[-1] ^ 1,)), "CRC"),
            (valid + b"x", "IEND"),
            (data + end, "IHDR"),
            (header + header + data + end, "duplicate"),
            (header + end, "IDAT"),
            (header + data, "IEND"),
            (header + chunk(b"IDAT", compressed[:5]) + chunk(b"tEXt")
             + chunk(b"IDAT", compressed[5:]) + end, "consecutive"),
            (png_header(width=0) + data + end, "1..32767"),
            (png_header(height=32768) + data + end, "1..32767"),
            (png_header(depth=16) + data + end, "8-bit"),
            (png_header(interlace=1) + data + end, "interlacing"),
            (png_header(color=3) + data + end, "unsupported PNG"),
            (png_header(compression=1) + data + end, "unsupported PNG"),
            (png_header(filters=1) + data + end, "unsupported PNG"),
            (header + chunk(b"IDAT", zlib.compress(b"\x05\x01")) + end, "row filter"),
            (header + chunk(b"IDAT", zlib.compress(b"\0")) + end, "expected image data"),
            (header + chunk(b"IDAT", zlib.compress(b"\0\xff\xff")) + end, "expected image data"),
            (header + chunk(b"IDAT", compressed[:-1]) + end, "expected image data"),
            (header + chunk(b"IDAT", compressed + b"x") + end, "expected image data"),
        )
        self.assert_rejected("fixture.png", b"bad signature", (), "signature")
        for content, error in cases:
            with self.subTest(content=content, error=error):
                self.assert_rejected("fixture.png", PNG_SIGNATURE + content, (), error)

    def test_rejects_invalid_pam_and_ppm(self):
        pam = pam_fixture(1, 1, 3, (1, 2, 3), "RGB")
        ppm = b"P6\n1 1\n255\n\x01\x02\x03"
        cases = (
            ("pam", pam.replace(b"P7", b"P6"), "signature"),
            ("pam", pam.replace(b"DEPTH 3", b"DEPTH 5"), "DEPTH"),
            ("pam", pam.replace(b"MAXVAL 255", b"MAXVAL 15"), "MAXVAL"),
            ("pam", pam.replace(b"WIDTH 1", b"WIDTH 0"), "1..32767"),
            ("pam", pam.replace(b"HEIGHT 1", b"HEIGHT 32768"), "1..32767"),
            ("pam", pam.replace(b"TUPLTYPE RGB", b"TUPLTYPE RGB_ALPHA"), "TUPLTYPE"),
            ("pam", pam.replace(b"DEPTH 3\n", b""), "missing"),
            ("pam", pam.replace(b"ENDHDR\n", b""), "ENDHDR"),
            ("pam", pam[:-1], "raster length"),
            ("pam", pam + b"\n", "raster length"),
            ("ppm", ppm.replace(b"P6", b"P3"), "signature"),
            ("ppm", ppm.replace(b"1 1", b"32768 1"), "1..32767"),
            ("ppm", ppm.replace(b"1 1", b"1 0"), "1..32767"),
            ("ppm", ppm.replace(b"1 1", b"+1 1"), "header integer"),
            ("ppm", ppm.replace(b"255", b"256"), "MAXVAL"),
            ("ppm", ppm.replace(b"255\n", b"255# comment\n"), "whitespace byte"),
            ("ppm", ppm.replace(b"255\n", b"255\r\n"), "raster length"),
            ("ppm", ppm[:-1], "raster length"),
            ("ppm", ppm + b"\n", "raster length"),
        )
        for extension, content, error in cases:
            with self.subTest(extension=extension, content=content):
                self.assert_rejected(f"fixture.{extension}", content, (), error)

    def test_dimension_upper_bound_uses_a_wide_stride(self):
        ppm = b"P6\n32767 1\n255\n" + bytes(32767 * 3)
        result, output = self.invoke("fixture.ppm", ppm, "--pixel-format", "argb8888")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assert_header(output, 32767, 1, "argb8888", [0xff000000] * 32767)

    def test_failed_bake_preserves_existing_output(self):
        output = self.directory / "asset.h"
        output.write_bytes(b"existing header\n")
        result, _ = self.invoke("fixture.pam", pam_fixture(1, 1, 2, (127, 128)))
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(output.read_bytes(), b"existing header\n")
        self.assertEqual({item.name for item in self.directory.iterdir()},
                         {"asset.h", "fixture.pam"})

    def test_failed_replace_leaves_no_temporary_output(self):
        (self.directory / "asset.h").mkdir()
        result, output = self.invoke("fixture.ppm", b"P6\n1 1\n255\n\xff\0\0")
        self.assertNotEqual(result.returncode, 0)
        self.assertTrue(output.is_dir())
        self.assertEqual({item.name for item in self.directory.iterdir()},
                         {"asset.h", "fixture.ppm"})

    def test_generated_headers_compile_and_match_color_per_pixel(self):
        pam = pam_fixture(3, 2, 4, (255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255,
                                    127, 128, 255, 1, 250, 7, 129, 128, 255, 248, 252, 0))
        for pixel_format, (_, cpp_format) in FORMATS.items():
            result, _ = self.invoke("fixture.pam", pam, "--pixel-format", pixel_format,
                                    "--name", cpp_format, "--bg", "102030",
                                    output_name=f"{pixel_format}.h")
            self.assertEqual(result.returncode, 0, result.stderr)

        program = self.directory / "verify.cc"
        program.write_text('''#include "rgb565.h"
#include "rgb565_swapped.h"
#include "argb8888.h"

#include <cassert>

using mcui::render::Color;
using mcui::render::PixelFormat;
using mcui::render::SurfaceView;

void CheckView(const SurfaceView& view, int stride, PixelFormat format) {
  assert(view.Valid());
  assert(view.width == 3);
  assert(view.height == 2);
  assert(view.stride_bytes == stride);
  assert(view.format == format);
}

int main() {
  CheckView(kRgb565, 6, PixelFormat::kRgb565);
  CheckView(kRgb565Swapped, 6, PixelFormat::kRgb565Swapped);
  CheckView(kArgb8888, 12, PixelFormat::kArgb8888);

  constexpr Color straight[] = {
    {255, 0, 0}, {0, 255, 0}, {0, 0, 255},
    {127, 128, 255, 1}, {250, 7, 129, 128}, {255, 248, 252, 0},
  };
  constexpr Color opaque[] = {
    {255, 0, 0}, {0, 255, 0}, {0, 0, 255},
    {16, 32, 49}, {133, 19, 89}, {16, 32, 48},
  };
  for (int y = 0; y < 2; ++y) {
    const auto* rgb = reinterpret_cast<const uint16_t*>(kRgb565.RowBytes(y));
    const auto* swapped = reinterpret_cast<const uint16_t*>(kRgb565Swapped.RowBytes(y));
    const auto* argb = reinterpret_cast<const uint32_t*>(kArgb8888.RowBytes(y));
    for (int x = 0; x < 3; ++x) {
      const int index = y * 3 + x;
      assert(rgb[x] == opaque[index].ToRgb565());
      assert(swapped[x] == opaque[index].ToRgb565Swapped());
      assert(argb[x] == straight[index].ToPremulArgb8888());
    }
  }
}
''', encoding="utf-8")
        executable = self.directory / "verify"
        compiler = shlex.split(os.environ.get("CXX") or "c++")
        result = subprocess.run([*compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror",
                                 "-fno-exceptions", "-fno-rtti", f"-I{ROOT / 'include'}",
                                 str(program), "-o", str(executable)],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(result.stderr, "")
        result = subprocess.run([str(executable)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
