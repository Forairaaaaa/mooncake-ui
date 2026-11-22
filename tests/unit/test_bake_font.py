import json
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


BAKER = Path(__file__).resolve().parents[2] / "tools" / "asset_baker" / "bake_font.py"
TTF = os.environ.get("MCUI_TEST_TTF")
BDF = """STARTFONT 2.1
FONT_ASCENT 5
FONT_DESCENT 2
CHARS 1
STARTCHAR A
ENCODING 65
DWIDTH 4 0
BBX 3 2 1 -1
BITMAP
A0
E0
ENDCHAR
ENDFONT
"""


class BakeFontTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.directory = Path(directory.name)
        self.output = self.directory / "font.h"

    def invoke(self, source, *options, no_site=False):
        switches = ["-S"] if no_site else []
        return subprocess.run([sys.executable, *switches, str(BAKER), str(source),
                               str(self.output), *options], capture_output=True, text=True)

    def assert_header(self, result, *snippets):
        self.assertEqual(result.returncode, 0, result.stderr)
        header = self.output.read_text(encoding="utf-8")
        self.assertIn('#include "mooncake_ui/render/font.h"', header)
        for snippet in snippets:
            self.assertIn(snippet, header)
        self.assertNotRegex(header, r"//|/\*")
        return header

    def test_bdf_without_pillow(self):
        source = self.directory / "font.bdf"
        source.write_text(BDF, encoding="utf-8")
        result = self.invoke(source, "--bpp", "1", no_site=True)
        self.assert_header(result, "{0x0041, 3, 2, 1, -1, 4, 0}", "0xa0, 0xe0",
                           "7, 5, mcui::render::FontBpp::k1Bit")

    def test_json_without_pillow(self):
        source = self.directory / "font.bitmap"
        source.write_text(json.dumps({
            "line_height": 8,
            "baseline": 6,
            "glyphs": [{"codepoint": "A", "advance": 4, "rows": ["#7a"]}],
        }), encoding="utf-8")
        result = self.invoke(source, "--format", "json", "--name", "kTestFont", no_site=True)
        self.assert_header(result, "{0x0041, 3, 1, 0, 0, 4, 0}", "0xf7, 0xa0",
                           "BitmapFont kTestFont", "8, 6, mcui::render::FontBpp::k4Bit")

    def test_ttf_without_pillow_has_install_hint(self):
        result = self.invoke(self.directory / "font.ttf", "--format", "ttf", no_site=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("python -m pip install pillow", result.stderr)
        self.assertFalse(self.output.exists())

    @unittest.skipUnless(TTF, "set MCUI_TEST_TTF to an offline TrueType font")
    def test_ttf_default_ascii_is_sorted_and_blank_space_has_advance(self):
        header = self.assert_header(self.invoke(TTF), "FontBpp::k4Bit", "kBakedFontGlyphs, 95,")
        self.assertEqual([int(value, 16) for value in re.findall(r"\{0x([0-9a-f]+),", header)],
                         list(range(32, 127)))
        self.assertRegex(header, r"\{0x0020, 0, 0, 0, 0, [1-9][0-9]*, 0\}")
        bitmap = header.split("kBakedFontBitmap[] = {", 1)[1].split("};", 1)[0]
        self.assertRegex(bitmap, r"0x[0-9a-f][1-9a-e],")

    @unittest.skipUnless(TTF, "set MCUI_TEST_TTF to an offline TrueType font")
    def test_ttf_custom_charset_size_and_bpp(self):
        header = self.assert_header(self.invoke(TTF, "--format", "ttf", "--size", "18",
                                               "--charset", "U+00B0,65-66,65", "--bpp", "1"),
                                    "FontBpp::k1Bit", "kBakedFontGlyphs, 3,")
        self.assertEqual(re.findall(r"\{0x([0-9a-f]+),", header), ["0041", "0042", "00b0"])

    @unittest.skipUnless(TTF, "set MCUI_TEST_TTF to an offline TrueType font")
    def test_ttf_rejects_invalid_charset_or_size(self):
        for options, message in [
            (("--charset", "U+D7FF-U+D800"), "Unicode scalar"),
            (("--charset", "126-32"), "Unicode scalar"),
            (("--charset", "cat"), "codepoints or ranges"),
            (("--size", "0"), "--size must be"),
        ]:
            with self.subTest(options=options):
                result = self.invoke(TTF, *options)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(message, result.stderr)
                self.assertFalse(self.output.exists())


if __name__ == "__main__":
    unittest.main()
