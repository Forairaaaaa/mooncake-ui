import contextlib
import io
import json
import os
import shlex
import subprocess
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace


ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "tools" / "pio_build.py"
MANIFEST = ROOT / "library.json"
TTF = "MCUI_RENDER_TTF"
UNRELATED = [("OTHER_VALUE", "untouched"), "OTHER_FLAG"]


class BuildEnvironment(dict):
    def __init__(self, defines):
        super().__init__(CPPDEFINES=defines)
        self.middleware = []

    def Replace(self, **values):
        self.update(values)

    def AppendUnique(self, **values):
        for key, additions in values.items():
            current = self.setdefault(key, [])
            for item in additions:
                if item not in current:
                    current.append(item)

    def AddBuildMiddleware(self, callback, pattern):
        self.middleware.append((callback, pattern))

    def Exit(self, status):
        raise SystemExit(status)


class PioBuildTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.script = compile(SCRIPT.read_text(), str(SCRIPT), "exec")

    def execute_script(self, defines):
        self.env = BuildEnvironment(defines)
        manifest = json.loads(MANIFEST.read_text())
        self.baseline_filter = manifest["build"]["srcFilter"].copy()
        self.builder = SimpleNamespace(path=ROOT, _manifest=manifest)
        self.source_filter = manifest["build"]["srcFilter"]
        self.import_calls = []
        namespace = {}

        def import_globals(*names):
            self.import_calls.append(names)
            bindings = {"env": self.env, "pio_lib_builder": self.builder}
            namespace.update({name: bindings[name] for name in names})

        namespace["Import"] = import_globals
        exec(self.script, namespace)

    def check_ttf(self, flags, enabled):
        self.execute_script([*UNRELATED, *flags])
        self.assertEqual(self.import_calls, [("env", "pio_lib_builder")])
        defines = UNRELATED + ([(TTF, 1)] if enabled else [])
        sources = self.baseline_filter + (["+<src/render/ttf_font.cc>"] if enabled else [])
        self.assertEqual(self.env["CPPDEFINES"], defines)
        self.assertEqual(self.source_filter, sources)
        include = str(ROOT / "third_party" / "stb")
        self.assertEqual(self.env.get("CPPPATH", []), [include] if enabled else [])
        self.assertEqual(self.env.get("CCFLAGS", []), [f"-isystem{include}"] if enabled else [])

    def test_bare_defines_and_ordered_overrides(self):
        for flags, enabled in (
            ([TTF], True),
            ([(TTF, None)], True),
            ([[TTF, None]], True),
            ([(TTF, 1), f"{TTF}=0U"], False),
            ([f"{TTF}=0U", (TTF, 1)], True),
            ([TTF, (TTF, 0), TTF], True),
        ):
            with self.subTest(flags=flags):
                self.check_ttf(flags, enabled)
        self.execute_script({TTF: 0, "OTHER": 2})
        self.assertEqual(self.env["CPPDEFINES"], [("OTHER", 2)])
        self.assertEqual(self.source_filter, self.baseline_filter)

    def test_integer_literals_agree_with_host_preprocessor(self):
        compiler = shlex.split(os.environ.get("CXX", "c++"))
        source = f"#if {TTF}\nON\n#else\nOFF\n#endif\n"
        cases = [
            (None, True), ("0U", False), ("0UL", False), ("0x0", False), ("0b0", False),
            ("00", False), ("010", True), ("-00", False), ("+0B11Lu", True), ("-010L", True),
            ("0xffffffffffffffffULL", True), ("0xffffffffffffffff", True),
            ("18446744073709551615u", True), ("9223372036854775807", True),
            ("-9223372036854775807", True), ("-0x8000000000000000", True),
            ((1 << 63) - 1, True), (-(1 << 63) + 1, True), (0, False), (8, True),
        ]
        for value, enabled in cases:
            with self.subTest(value=value):
                self.check_ttf([(TTF, value)], enabled)
                definition = TTF if value is None else f"{TTF}={value}"
                result = subprocess.run(
                    [*compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-E", "-P",
                     "-x", "c++", f"-D{definition}", "-"],
                    input=source, capture_output=True, text=True, check=True, timeout=10,
                )
                self.assertEqual(result.stdout.strip(), "ON" if enabled else "OFF")
                self.assertEqual(result.stderr, "")
        self.check_ttf([f"{TTF}=  +010LL  "], True)

    def test_invalid_defines_abort_before_mutating_environment(self):
        values = (
            "", " \t ", "foo", "true", "0UU", "0ULu", "1+1", "1.0", "1lL", "1'0UL", "-1U",
            "08", True, 1.0, "0x10000000000000000ULL", "18446744073709551616U",
            "9223372036854775808", "-9223372036854775808", "-0x8000000000000001",
            -(1 << 63), 1 << 63, 1 << 64,
        )
        cases = [(value, [(TTF, value), TTF]) for value in values]
        cases.extend([("", [f"{TTF}="]), (" ", [f"{TTF}= "])])
        for value, invalid in cases:
            with self.subTest(invalid=invalid):
                stderr = io.StringIO()
                flags = [*UNRELATED, *invalid]
                with contextlib.redirect_stderr(stderr), self.assertRaises(SystemExit) as stopped:
                    self.execute_script(flags)
                self.assertEqual(stopped.exception.code, 1)
                self.assertIn(TTF, stderr.getvalue())
                self.assertIn(repr(value), stderr.getvalue())
                self.assertEqual(self.env["CPPDEFINES"], flags)
                self.assertEqual(self.source_filter, self.baseline_filter)

    @unittest.skipUnless(hasattr(sys, "set_int_max_str_digits"), "requires an integer digit limit")
    def test_oversized_python_int_aborts_with_hex_diagnostic(self):
        self.addCleanup(sys.set_int_max_str_digits, sys.get_int_max_str_digits())
        sys.set_int_max_str_digits(sys.int_info.default_max_str_digits)
        for sign in (1, -1):
            with self.subTest(sign=sign):
                value = sign * (1 << 20000)
                flags = [*UNRELATED, TTF, (TTF, value)]
                original_flags = flags.copy()
                stderr = io.StringIO()
                with contextlib.redirect_stderr(stderr), self.assertRaises(SystemExit) as stopped:
                    self.execute_script(flags)
                self.assertEqual(stopped.exception.code, 1)
                self.assertIn(TTF, stderr.getvalue())
                self.assertIn(hex(value), stderr.getvalue())
                self.assertEqual(self.env["CPPDEFINES"], original_flags)
                self.assertEqual(self.builder._manifest["build"]["srcFilter"], self.baseline_filter)

    def test_all_modules_extend_manifest_and_vendor_flags(self):
        sources = {
            "VECTOR": ("vector_path.cc", "vector_rasterizer.cc"),
            "EFFECTS": ("effects.cc",),
            "TTF": ("ttf_font.cc",),
            "CODEC_QOI": ("codec_qoi.cc",),
            "CODEC_PNG": ("codec_png.cc",),
            "CODEC_JPEG": ("codec_jpeg.cc",),
            "CODEC_GIF": ("codec_gif.cc",),
        }
        flags = [f"MCUI_RENDER_{module}" for module in sources]
        self.execute_script([*UNRELATED, *flags])
        expected_defines = UNRELATED + [(name, 1) for name in flags] + ["Z_SOLO", "Z_PREFIX"]
        self.assertEqual(self.env["CPPDEFINES"], expected_defines)
        render_sources = [
            f"+<src/render/{source}>" for module in sources.values() for source in module
        ]
        png_sources = [
            f"+<third_party/pngdec/{stem}.c>"
            for stem in ("adler32", "crc32", "inffast", "inflate", "inftrees", "zutil")
        ]
        self.assertEqual(self.source_filter, self.baseline_filter + render_sources + png_sources)
        include_dirs = [
            str(ROOT / "third_party" / name) for name in ("stb", "pngdec", "jpegdec", "animatedgif")
        ]
        self.assertEqual(self.env["CPPPATH"], include_dirs)
        self.assertEqual(self.env["CCFLAGS"], [f"-isystem{path}" for path in include_dirs])
        self.assertEqual(len(self.env.middleware), 1)
        self.assertEqual(self.env.middleware[0][1], "**/third_party/pngdec/*.c")


if __name__ == "__main__":
    unittest.main()
