import contextlib
import io
import json
import os
import shlex
import shutil
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import call, patch


sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
try:
    import check_gates as gates
finally:
    sys.path.pop(0)


PROBE_SOURCE = "src/render/probe.cc"
PROBE_SIGNATURE = (
    "sample::Probe(mcui::render::ReadStream, mcui::render::ImageInfo&, mcui::render::JpegScale)"
)
RATCHET_SOURCE = "src/render/sample.cc"
RATCHET_GCC = (
    "bool sample::Canvas::Draw(uint32_t, const mcui::render::SurfaceView&, "
    "const mcui::render::Rect&, const mcui::render::NineSliceInsets&, const mcui::render::Rect&, "
    "mcui::render::SampleMode, uint32_t, mcui::render::BlendMode, uint8_t, bool)"
)
RATCHET_CLANG = (
    "sample::Canvas::Draw(unsigned int, mcui::render::SurfaceView const&, "
    "mcui::render::Rect const&, mcui::render::NineSliceInsets const&, mcui::render::Rect const&, "
    "mcui::render::SampleMode, unsigned int, mcui::render::BlendMode, unsigned char, bool)"
)
SYNTHETIC_RATCHETS = {
    PROBE_SOURCE: (
        "sample::Probe",
        ("mcui::render::ReadStream", "mcui::render::ImageInfo&", "mcui::render::JpegScale"),
        1344,
    ),
    RATCHET_SOURCE: (
        "sample::Canvas::Draw",
        ("unsigned int", "const mcui::render::SurfaceView&", "const mcui::render::Rect&",
         "const mcui::render::NineSliceInsets&", "const mcui::render::Rect&",
         "mcui::render::SampleMode", "unsigned int", "mcui::render::BlendMode",
         "unsigned char", "bool"),
        2176,
    ),
    gates.TTF_SOURCE: (
        "sample::Rasterize",
        ("const mcui::render::TtfFont&", "mcui::render::TtfScratch", "unsigned char*", "int",
         "const mcui::render::detail::TtfPlacement&", "unsigned short", "std::size_t&"),
        1152,
    ),
}
DIRTY_CLANG = (
    "mcui::render::DirtyTracker::Compute(mcui::render::DisplayList const&, "
    "mcui::render::DisplayList const&, mcui::render::DisplayCaps const&)"
)
TTF_SIGNATURE = (
    "bool sample::Rasterize(const mcui::render::TtfFont&, "
    "mcui::render::TtfScratch, uint8_t*, int, const mcui::render::detail::TtfPlacement&, "
    "uint16_t, {})"
)


class AllocationSymbolsTest(unittest.TestCase):
    def test_mach_o_and_elf_undefined_symbols(self):
        output = """
libmcui_render.a(canvas.cc.o):
_malloc
_free
__Znwm
__ZnamSt11align_val_t
__ZdlPv

display_list.cc.o:
                 U calloc
                 U realloc@GLIBC_2.2.5
                 U _Znwj
                 w _ZnajRKSt9nothrow_t
                 U _ZdlPv
                 U malloc_zone_malloc
0000000000000030 T malloc
"""
        self.assertEqual(
            gates.allocation_symbols(output),
            sorted(["_malloc", "_free", "__Znwm", "__ZnamSt11align_val_t", "calloc",
                    "realloc@GLIBC_2.2.5", "_Znwj", "_ZnajRKSt9nothrow_t"]),
        )

    def test_allocator_like_names_and_deleting_destructors(self):
        output = """
_aligned_free
_reallocate
__ZdlPv
                 U _ZdlPvm
                 U _ZdlPvj@@CXXABI_1.3.9
                 U _ZN4mcui6render10IAllocator8AllocateEv
"""
        self.assertEqual(gates.allocation_symbols(output), [])

    def test_array_aligned_and_other_delete_variants_fail(self):
        output = """
__ZdaPv
                 U _ZdaPv
                 U _ZdaPvm
                 U _ZdlPvSt11align_val_t
                 w _ZdlPvmSt11align_val_t@CXXABI_1.3.11
                 U _ZdlPvRKSt9nothrow_t
"""
        expected = {
            "__ZdaPv", "_ZdaPv", "_ZdaPvm", "_ZdlPvSt11align_val_t",
            "_ZdlPvmSt11align_val_t@CXXABI_1.3.11", "_ZdlPvRKSt9nothrow_t",
        }
        self.assertEqual(set(gates.allocation_symbols(output)), expected)
        with patch.object(gates, "run_command", return_value=output):
            result = gates.run_gate("heap", lambda: gates.check_heap(gates.ROOT))
        self.assertEqual(result["status"], "FAIL")
        self.assertEqual(len(result["errors"]), 4)


class KitGcGateTest(unittest.TestCase):
    gate_name = "L3 link-time GC and symbol hygiene"
    controls = """
0000000000000020 T _ZN4mcui3kit8internal9DrawLabelERv
0000000000000030 T _ZN4mcui3kit8internal10DrawButtonERv
"""

    def test_mach_o_and_elf_stdio_symbols(self):
        archive = """
default_styles.cc.o:
_snprintf
___sprintf_chk
_printf_l
                 U printf@@GLIBC_2.2.5
                 w vsprintf@GLIBC_2.2.5
                 v vsnprintf
                 U __snprintf_chk@GLIBC_2.3.4
                 U snprintf_compat
                 U _ZN4mcui3kit8snprintfEv
0000000000000020 T sprintf
"""
        self.assertEqual(
            gates.stdio_symbols(gates.nm_symbols(archive, undefined_only=True)),
            sorted(["_snprintf", "___sprintf_chk", "printf@@GLIBC_2.2.5", "vsprintf@GLIBC_2.2.5",
                    "vsnprintf", "__snprintf_chk@GLIBC_2.3.4"]),
        )
        probe = """
0000000100000800 T _sprintf
                 U _vsnprintf
                 U _vfprintf
                 U ___printf_chk
                 U fprintf
                 U snprintf@@GLIBC_2.2.5
"""
        self.assertEqual(
            gates.stdio_symbols(gates.nm_symbols(probe)),
            ["___printf_chk", "_sprintf", "_vsnprintf", "snprintf@@GLIBC_2.2.5"],
        )

    def test_mach_o_and_elf_kit_draw_symbols(self):
        output = self.controls + """
0000000100000800 T __ZN4mcui3kit8internal11DrawStepperERv
0000000000000040 t _ZN4mcui3kit8internal12_GLOBAL__N_1L12DrawCheckboxEv
0000000000000050 t _ZN4mcui3kit12_GLOBAL__N_110DrawRollerEv.isra.0
0000000000000060 d _ZZN4mcui3kit8internal13DefaultStylesEvE7kStyles
0000000000000070 T _ZN4mcui3kit8internal12DrawStepperXEv
0000000000000080 T _ZN4mcui3kit8internal8DrawTextER11DrawStepper
0000000000000090 T _ZN5other11DrawStepperEv
"""
        self.assertEqual(
            gates.kit_draw_symbols(gates.nm_symbols(output)),
            {"DrawLabel", "DrawButton", "DrawStepper", "DrawCheckbox", "DrawRoller", "DefaultStyles"},
        )

    def run_gc(self, darwin, archive_output="", probe_output=None):
        platform = "darwin" if darwin else "linux"
        gc_flag = "-Wl,-dead_strip" if darwin else "-Wl,--gc-sections"
        target_flags = (["-arch", "x86_64", "-isysroot", "/SDK path"] if darwin
                        else ["--target=x86_64-linux-gnu", "-m64", "--sysroot", "/SDK path"])
        nm = ["nm", "-arch", "all"] if darwin else ["nm"]
        size = ["size", "-m", "-arch", "all"] if darwin else ["size", "-A"]
        checked = []
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            for matrix in gates.MATRICES:
                build = root / "build" / matrix
                obj = build / "CMakeFiles/mcui_kit.dir/src/kit/default_styles.cc.o"
                obj.parent.mkdir(parents=True)
                obj.touch()
                MatrixCacheTest().write_cache(root, matrix, dict.fromkeys(
                    gates.RENDER_MODULES, "OFF" if matrix == "headless" else "ON")
                )
                entries = []
                for source in (gates.DIRTY_SOURCE, "src/core/id.cc", gates.KIT_STYLES_SOURCE):
                    argv = ["/compiler path/c++", *target_flags, f"-I{root / 'include'}"]
                    if matrix == "headless-all":
                        argv.append("-DMCUI_RENDER_TTF=1")
                    argv.extend(["-o", str(obj.relative_to(build)), "-c", str(root / source)])
                    entries.append({"directory": str(build), "file": str(root / source),
                                    "command": shlex.join(argv)})
                (build / "compile_commands.json").write_text(json.dumps(entries), encoding="utf-8")

            def run(argv, cwd):
                if argv[0] == "/compiler path/c++":
                    matrix = cwd.name
                    probe = next(Path(arg) for arg in argv if arg.endswith("/probe.cc"))
                    source = probe.read_text(encoding="utf-8")
                    self.assertIn('page.Label({.text = "A"});', source)
                    self.assertIn('page.Button({.label = "B"});', source)
                    self.assertEqual(argv[1:1 + len(target_flags)], target_flags)
                    self.assertEqual("-DMCUI_RENDER_TTF=1" in argv, matrix == "headless-all")
                    self.assertNotIn("-c", argv)
                    self.assertEqual(argv[-4:], [
                        *(str(cwd / f"libmcui_{layer}.a") for layer in ("kit", "core", "render")),
                        gc_flag,
                    ])
                    for flag in ("-std=c++20", "-O2", "-fno-exceptions", "-fno-rtti",
                                 "-ffunction-sections", "-fdata-sections"):
                        self.assertIn(flag, argv)
                    checked.append(matrix)
                    return ""
                self.assertEqual(cwd, root)
                if argv[:-1] == [*nm, "-u"]:
                    return archive_output
                if argv[:-1] == nm:
                    return self.controls if probe_output is None else probe_output
                self.assertEqual(argv[:-1], size)
                obj = argv[-1].endswith(".o")
                if darwin:
                    return ("Segment : 900\n\tSection (__TEXT, __text): 90\n"
                            if obj else "Segment __TEXT: 4096\n\tSection __text: 110\n"
                            "\tSection __cstring: 10\n"
                            "Segment __TEXT: 4096\n\tSection __text: 90\n")
                return (".text.DrawLabel 20 0\n.text.DrawButton 70 0\n.rodata 10 0\n"
                        if obj else ".text 200 4096\n.rodata 10 20000\n")

            with patch.object(sys, "platform", platform), patch.object(gates, "run_command", run):
                result = gates.run_gate(self.gate_name, lambda: gates.check_kit_gc(root))
        self.assertEqual(checked, list(gates.MATRICES))
        return result

    def test_probe_links_each_matrix_with_platform_gc_flags_and_reports_text_bytes(self):
        for darwin in (False, True):
            with self.subTest(darwin=darwin):
                result = self.run_gc(darwin)
                self.assertEqual(result["status"], "PASS")
                self.assertEqual(result["errors"], [])
                self.assertEqual(set(result["matrices"]), set(gates.MATRICES))
                for metrics in result["matrices"].values():
                    self.assertEqual(metrics, {
                        "archive_stdio_symbols": [],
                        "probe_stdio_symbols": [],
                        "retained_widget_symbols": [],
                        "probe_text_bytes": 200,
                        "default_styles_text_bytes": 90,
                    })

    def test_probe_reports_forbidden_symbols_in_each_matrix(self):
        result = self.run_gc(
            True, archive_output="___snprintf_chk\n",
            probe_output=self.controls + """
0000000100000800 T __ZN4mcui3kit8internal11DrawStepperERv
                 U _printf
""")
        self.assertEqual(result["status"], "FAIL")
        self.assertEqual(result["errors"], [
            message for matrix in gates.MATRICES for message in (
                f"{matrix} libmcui_kit.a: undefined stdio symbols ___snprintf_chk",
                f"{matrix} probe: retained stdio symbols _printf",
                f"{matrix} probe: retained unused widget symbols DrawStepper",
            )
        ])

    def test_probe_rejects_empty_symbol_table(self):
        result = self.run_gc(False, probe_output="")
        self.assertEqual(result["status"], "FAIL")
        self.assertEqual(result["errors"], [
            f"{matrix} probe: missing default draw symbols DrawButton, DrawLabel"
            for matrix in gates.MATRICES
        ])


class StackDiagnosticsTest(unittest.TestCase):
    def test_clang_function_with_nested_quotes(self):
        function = "mcui::render::(anonymous namespace)::Arc()::'lambda'(int)::operator()(int)"
        output = (
            f"/tmp/mooncake ui/dirty_tracker.cc:231:27: warning: stack frame size (64) exceeds "
            f"limit (0) in '{function}' [-Wframe-larger-than]\n1 warning generated."
        )
        self.assertEqual(gates.parse_stack_frames(output), [
            gates.StackFrame("/tmp/mooncake ui/dirty_tracker.cc", function, 64),
        ])

    @patch.dict(gates.RATCHET_LIMITS, SYNTHETIC_RATCHETS, clear=True)
    def test_gcc_member_function_and_free_function_contexts(self):
        output = """
src/render/dirty_tracker.cc: In member function 'mcui::render::DirtyResult mcui::render::DirtyTracker::Compute(const mcui::render::DisplayList&, const mcui::render::DisplayList&, const mcui::render::DisplayCaps&)':
src/render/dirty_tracker.cc:535:1: warning: the frame size of 528 bytes is larger than 512 bytes [-Wframe-larger-than=]
""" + (
            f"{PROBE_SOURCE}: In function ‘mcui::render::CodecStatus {PROBE_SIGNATURE}’:\n"
            f"{PROBE_SOURCE}:893:1: warning: the frame size of 1248 bytes is larger than "
            "1024 bytes [-Wframe-larger-than=]"
        )
        dirty, probe = gates.parse_stack_frames(output)
        self.assertEqual((dirty.file, dirty.size), (gates.DIRTY_SOURCE, 528))
        self.assertEqual((probe.file, probe.size), (PROBE_SOURCE, 1248))
        self.assertTrue(gates.stack_exceeded(dirty.file, dirty, 1024, 512))
        self.assertFalse(gates.stack_exceeded(probe.file, probe, 1024, 512))

    @patch.dict(gates.RATCHET_LIMITS, SYNTHETIC_RATCHETS, clear=True)
    def test_gcc_constructor_does_not_inherit_adjacent_ratchet(self):
        output = """
../gcc-probe.cc: In member function 'void sample::Canvas::Draw(int)':
../gcc-probe.cc:4:60: warning: the frame size of 1504 bytes is larger than 0 bytes [-Wframe-larger-than=]
 void Canvas::Draw(int) { char p[1500]; escape(p); }
                                                            ^
../gcc-probe.cc: In constructor 'sample::Canvas::Canvas()':
../gcc-probe.cc:5:45: warning: the frame size of 1408 bytes is larger than 0 bytes [-Wframe-larger-than=]
 Canvas::Canvas() { char p[1400]; escape(p); }
                                             ^
"""
        method, constructor = gates.parse_stack_frames(output)
        self.assertEqual((method.function, method.size),
                         ("void sample::Canvas::Draw(int)", 1504))
        self.assertEqual((constructor.function, constructor.size),
                         ("sample::Canvas::Canvas()", 1408))

        output = output.replace("../gcc-probe.cc", RATCHET_SOURCE).replace(
            method.function, RATCHET_GCC
        )
        method, constructor = gates.parse_stack_frames(output)
        self.assertEqual(gates.stack_limit(RATCHET_SOURCE, method, 1024, 512), 2176)
        self.assertFalse(gates.stack_exceeded(RATCHET_SOURCE, method, 1024, 512))
        self.assertTrue(gates.stack_exceeded(RATCHET_SOURCE, constructor, 1024, 512))

    def test_gcc_named_contexts(self):
        headings = (
            ("In function", "void render()"),
            ("In member function", "void Canvas::Draw()"),
            ("In static member function", "void Canvas::Clear()"),
            ("In constructor", "Canvas::Canvas()"),
            ("In destructor", "Canvas::~Canvas()"),
            ("In lambda function", "render()::<lambda()>"),
        )
        for heading, function in headings:
            with self.subTest(heading=heading):
                frame, = gates.parse_stack_frames(
                    f"probe.cc: {heading} '{function}':\n"
                    "probe.cc:10:1: warning: the frame size of 48 bytes is larger than 0 bytes"
                )
                self.assertEqual(frame.function, function)

    @patch.dict(gates.RATCHET_LIMITS, SYNTHETIC_RATCHETS, clear=True)
    def test_gcc_anonymous_lambda_uses_global_limit_without_inheriting_ratchet(self):
        output = (
            f"{RATCHET_SOURCE}: In member function '{RATCHET_GCC}':\n"
            f"{RATCHET_SOURCE}: In lambda function:\n"
            f"{RATCHET_SOURCE}:446:50: warning: the frame size of 48 bytes is larger than "
            "0 bytes [-Wframe-larger-than=]\n"
            f"{RATCHET_SOURCE}: In member function '{RATCHET_GCC}':\n"
            f"{RATCHET_SOURCE}: In lambda function:\n"
            f"{RATCHET_SOURCE}:450:50: warning: the frame size of 1408 bytes is larger than "
            "0 bytes [-Wframe-larger-than=]"
        )
        small, large = gates.parse_stack_frames(output)
        self.assertEqual(small, gates.StackFrame(RATCHET_SOURCE, "<lambda>", 48))
        self.assertEqual(large, gates.StackFrame(RATCHET_SOURCE, "<lambda>", 1408))
        self.assertEqual(gates.stack_limit(RATCHET_SOURCE, small, 1024, 512), 1024)
        self.assertFalse(gates.stack_exceeded(RATCHET_SOURCE, small, 1024, 512))
        self.assertTrue(gates.stack_exceeded(RATCHET_SOURCE, large, 1024, 512))

    def test_unresolved_gcc_frame_after_context_boundary_fails(self):
        for boundary in (
            "probe.cc: At global scope:",
            "probe.cc: In instantiation of 'void Inspect(T)':",
            "In file included from probe.cc:1:",
            "other.cc: In function 'void Other()':",
            "other.cc: In lambda function:",
        ):
            with self.subTest(boundary=boundary), self.assertRaises(gates.GateError):
                gates.parse_stack_frames(
                    f"probe.cc: In member function '{RATCHET_GCC}':\n{boundary}\n"
                    "probe.cc:10:1: warning: the frame size of 1408 bytes is larger than 0 bytes"
                )

    def test_gcc_frame_does_not_reuse_consumed_context(self):
        with self.assertRaises(gates.GateError):
            gates.parse_stack_frames(
                f"probe.cc: In member function '{RATCHET_GCC}':\n"
                "probe.cc:10:1: warning: the frame size of 1504 bytes is larger than 0 bytes\n"
                "probe.cc:20:1: warning: the frame size of 1408 bytes is larger than 0 bytes"
            )

    def test_unresolved_gcc_frame_fails(self):
        with self.assertRaises(gates.GateError):
            gates.parse_stack_frames(
                "test.cc:10:1: warning: the frame size of 48 bytes is larger than 0 bytes "
                "[-Wframe-larger-than=]"
            )


@patch.dict(gates.RATCHET_LIMITS, SYNTHETIC_RATCHETS, clear=True)
class StackThresholdsTest(unittest.TestCase):
    def check_boundary(self, source, function, limit, global_limit=1024, dirty_limit=512,
                       size_type=None):
        for size, exceeds in ((limit, False), (limit + 1, True)):
            frame = gates.StackFrame(source, function, size)
            with self.subTest(source=source, function=function, size=size):
                self.assertEqual(
                    gates.stack_limit(source, frame, global_limit, dirty_limit, size_type), limit
                )
                self.assertEqual(
                    gates.stack_exceeded(source, frame, global_limit, dirty_limit, size_type),
                    exceeds,
                )

    def test_global_and_dirty_compute_limits(self):
        source, compute = gates.DIRTY_SOURCE, DIRTY_CLANG
        self.check_boundary(source, compute, 512)
        self.check_boundary(source, compute, 384, global_limit=384)
        self.check_boundary(source, compute, 672, dirty_limit=672)
        self.check_boundary(source, compute + "::$_0::operator()(Rect const&) const", 1024)
        self.check_boundary(source, "mcui::render::DirtyTracker::ComputeOther()", 1024)
        self.check_boundary("src/core/gesture.cc", compute, 1024)

    def test_exact_ratchet_signatures_have_their_limits(self):
        cases = (
            (PROBE_SOURCE, PROBE_SIGNATURE, 1344),
            (RATCHET_SOURCE, RATCHET_CLANG, 2176),
            (RATCHET_SOURCE, RATCHET_GCC, 2176),
            (gates.TTF_SOURCE, TTF_SIGNATURE.format("std::size_t&"), 1152),
        )
        for source, function, limit in cases:
            size_type = "unsigned long" if source == gates.TTF_SOURCE else None
            self.check_boundary(source, function, limit, size_type=size_type)
            self.check_boundary(source, function, 4096, global_limit=4096, size_type=size_type)
            self.check_boundary(source, function + "::$_0::operator()()", 1024)
            self.check_boundary("src/core/gesture.cc", function, 1024)

    def test_ratchet_rejects_wrong_namespace(self):
        wrong_function = RATCHET_CLANG.replace("sample::Canvas", "other::Canvas")
        self.check_boundary(RATCHET_SOURCE, wrong_function, 1024)

    def test_ratchet_rejects_same_name_overload(self):
        self.check_boundary(PROBE_SOURCE, "sample::Probe(unsigned char const*)", 1024)
        self.check_boundary(RATCHET_SOURCE, "sample::Canvas::Draw(int)", 1024)
        self.check_boundary(RATCHET_SOURCE, RATCHET_GCC.replace("uint8_t", "int"), 1024)

    def test_ratchet_rejects_definition_in_header(self):
        frame = gates.StackFrame("include/mooncake_ui/render/sample.h", RATCHET_GCC, 1504)
        self.assertEqual(gates.stack_limit(RATCHET_SOURCE, frame, 1024, 512), 1024)
        self.assertTrue(gates.stack_exceeded(RATCHET_SOURCE, frame, 1024, 512))


class TargetSizeTypeTest(unittest.TestCase):
    @patch.dict(gates.RATCHET_LIMITS, SYNTHETIC_RATCHETS, clear=True)
    def test_ttf_ratchet_distinguishes_32_bit_and_lp64_overloads(self):
        for size_type, other in (("unsigned int", "unsigned long"),
                                 ("unsigned long", "unsigned int")):
            for argument, limit in ((f"{size_type}&", 1152),
                                    (f"{other}&", 1024), ("std::size_t&", 1152)):
                with self.subTest(size_type=size_type, argument=argument):
                    source = gates.TTF_SOURCE
                    frame = gates.StackFrame(source, TTF_SIGNATURE.format(argument), 1100)
                    self.assertEqual(gates.stack_limit(source, frame, 1024, 512, size_type),
                                     limit)
                    self.assertEqual(gates.stack_exceeded(source, frame, 1024, 512, size_type),
                                     limit == 1024)

    def test_probe_preserves_compile_target_flags_and_normalizes_macros(self):
        directory = gates.ROOT / "build" / "headless-all"
        source = gates.ROOT / gates.TTF_SOURCE
        for flags, macro, expected in (
            (["-target", "i386-unknown-linux-gnu", "-m32"], "unsigned int", "unsigned int"),
            (["--target=x86_64-unknown-linux-gnu", "-m64"], "long unsigned int", "unsigned long"),
            (["-arch", "arm64"], "unsigned long int", "unsigned long"),
        ):
            with self.subTest(flags=flags):
                driver = ["/compiler/c++", *flags, "-std=c++20"]
                argv = [*driver, "-o", "original.o", "-c", str(source)]
                output = f"#define __SIZE_TYPE__ {macro}\n"
                with patch.object(gates, "run_command", return_value=output) as run:
                    self.assertEqual(gates.probe_size_type(argv, directory, source), expected)
                run.assert_called_once_with(
                    [*driver, "-o", "-", "-E", "-x", "c++", os.devnull, "-dM"], directory
                )

    def test_probe_reads_real_compiler_size_type(self):
        compiler = shutil.which("c++")
        if compiler is None:
            self.skipTest("requires a C++ compiler")
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp).resolve()
            source = directory / "test.cc"
            argv = [compiler, "-std=c++20", "-o", "test.o", "-c", "test.cc"]
            size_type = gates.probe_size_type(argv, directory, source)
            self.assertEqual(list(directory.iterdir()), [])
            source.write_text(
                "template <typename A, typename B> constexpr bool same = false;\n"
                "template <typename A> constexpr bool same<A, A> = true;\n"
                f"static_assert(same<decltype(sizeof(0)), {size_type}>);\n",
                encoding="utf-8",
            )
            gates.run_command(argv, directory)

    def test_missing_invalid_or_failed_probe_fails_the_stack_gate(self):
        source = gates.TTF_SOURCE
        directory = gates.ROOT
        commands = [(source, directory, ["c++", "-o", "test.o", "-c", source])]
        for output, reason in (
            ("#define __SIZEOF_SIZE_T__ 8\n", "did not report"),
            ("#define __SIZE_TYPE__ signed int\n", "unsupported"),
            (gates.GateError("unknown target"), "unknown target"),
        ):
            with (
                self.subTest(reason=reason),
                patch.object(gates, "check_matrix_cache"),
                patch.object(gates, "stack_commands", return_value=commands),
                patch.object(gates, "run_command", side_effect=[output, output]) as run,
            ):
                result = gates.run_gate("stack", lambda: gates.check_stack(directory, 1024, 512))
                self.assertEqual(result["status"], "FAIL")
                self.assertEqual(run.call_count, 2)
                self.assertEqual(len(result["errors"]), 2)
                for error in result["errors"]:
                    self.assertIn(source, error)
                    self.assertIn("__SIZE_TYPE__", error)
                    self.assertIn(reason, error)

    def test_stack_gate_overrides_werror_and_uses_distinct_object_targets(self):
        directory = gates.ROOT / "build" / "headless"
        commands = [
            (gates.DIRTY_SOURCE, directory,
             ["c++", "-Werror", "-o", "dirty.o", "-c", gates.DIRTY_SOURCE]),
            ("src/core/id.cc", directory,
             ["c++", "-Werror", "-o", "id.o", "-c", "src/core/id.cc"]),
        ]
        seen_targets = []
        seen_commands = []

        def run(argv, cwd):
            self.assertEqual(cwd, directory)
            seen_commands.append(argv)
            seen_targets.append(argv[argv.index("-o") + 1])
            if gates.DIRTY_SOURCE in argv:
                return (
                    f"{gates.ROOT / gates.DIRTY_SOURCE}:10:1: warning: stack frame size (256) "
                    f"exceeds limit (0) in '{DIRTY_CLANG}' [-Wframe-larger-than]\n"
                )
            return ""

        with (
            patch.object(gates, "check_matrix_cache"),
            patch.object(gates, "stack_commands", return_value=commands),
            patch.object(gates, "run_command", side_effect=run),
        ):
            result = gates.run_gate("stack", lambda: gates.check_stack(gates.ROOT, 1024, 512))
        self.assertEqual(result["status"], "PASS")
        self.assertEqual(len(seen_targets), 4)
        self.assertEqual(len(set(seen_targets)), 4)
        for argv in seen_commands:
            self.assertLess(argv.index("-Werror"), argv.index("-Wno-error"))
            self.assertIn("-Wframe-larger-than=0", argv)


class MatrixCacheTest(unittest.TestCase):
    def write_cache(self, root, matrix, values):
        file = root / "build" / matrix / "CMakeCache.txt"
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_text("".join(f"{name}:BOOL={value}\n" for name, value in values.items()),
                        encoding="utf-8")

    def test_skip_build_rejects_stale_matrix_caches(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            off = dict.fromkeys(gates.RENDER_MODULES, "OFF")
            on = dict.fromkeys(gates.RENDER_MODULES, "ON")
            self.write_cache(root, "headless", {**off, "MCUI_RENDER_VECTOR": "ON"})
            del on["MCUI_RENDER_CODEC_PNG"]
            self.write_cache(root, "headless-all", on)
            with (
                patch.object(gates, "ROOT", root),
                patch.object(sys, "argv",
                             ["check_gates.py", "--skip-build", "--skip-headless", "--json"]),
                patch.object(gates, "check_heap", return_value={}),
                patch.object(gates, "test_python", return_value={}),
                patch.object(gates, "stack_commands") as stack_commands,
                contextlib.redirect_stdout(io.StringIO()) as output,
            ):
                self.assertEqual(gates.main(), 1)
                stack_commands.assert_not_called()
        report = json.loads(output.getvalue())
        self.assertEqual(report["gates"][0]["status"], "SKIP")
        self.assertEqual(report["gates"][2]["status"], "FAIL")
        off_error, on_error = report["gates"][2]["errors"]
        self.assertIn("MCUI_RENDER_VECTOR expected OFF, found ON", off_error)
        self.assertIn("MCUI_RENDER_CODEC_PNG expected ON, found <missing>", on_error)

    def test_matrix_cache_requires_literal_preset_values(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            values = dict.fromkeys(gates.RENDER_MODULES, "ON")
            self.write_cache(root, "headless-all", values)
            gates.check_matrix_cache(root, "headless-all")
            values["MCUI_RENDER_CODEC_QOI"] = "TRUE"
            self.write_cache(root, "headless-all", values)
            with self.assertRaisesRegex(gates.GateError, "expected ON, found TRUE"):
                gates.check_matrix_cache(root, "headless-all")


class PythonGateTest(unittest.TestCase):
    commands = [
        call([sys.executable, "-B", "-m", "unittest", "discover", "-s", "tests/unit",
              "-p", "test_*.py"], gates.ROOT),
        call([sys.executable, "-B", "tools/sync_skill_refs.py", "--check"], gates.ROOT),
    ]

    def test_python_gate_runs_both_checks_without_bytecode(self):
        sync_output = "OK: 7 API reference files in sync."
        with patch.object(gates, "run_command", side_effect=["OK\n", sync_output + "\n"]) as run:
            result = gates.test_python(gates.ROOT)
        self.assertEqual(run.call_args_list, self.commands)
        self.assertEqual(result, {"output": "OK", "skill_refs": sync_output})

    def test_skill_ref_failure_fails_the_python_gate_and_reports_output(self):
        drift_error = "DRIFT_DETECTED: differs: kit.md"
        for unit_result in ("OK\n", gates.GateError("unit tests failed")):
            with (
                self.subTest(unit_result=unit_result),
                patch.object(sys, "argv",
                             ["check_gates.py", "--skip-build", "--skip-headless", "--json"]),
                patch.object(gates, "check_heap", return_value={}),
                patch.object(gates, "check_stack", return_value={}),
                patch.object(gates, "check_kit_gc", return_value={}),
                patch.object(gates, "run_command",
                             side_effect=[unit_result, gates.GateError(drift_error)]) as run,
                contextlib.redirect_stdout(io.StringIO()) as output,
            ):
                self.assertEqual(gates.main(), 1)
            self.assertEqual(run.call_args_list, self.commands)
            report = json.loads(output.getvalue())
            self.assertEqual(report["status"], "FAIL")
            self.assertEqual(len(report["gates"]), 6)
            gate = report["gates"][4]
            self.assertEqual(gate["name"], "Python unit tests")
            self.assertEqual(gate["status"], "FAIL")
            expected = drift_error
            if isinstance(unit_result, gates.GateError):
                expected = f"{unit_result}\n{drift_error}"
            self.assertEqual(gate["errors"], [expected])


class HeadlessGateTest(unittest.TestCase):
    stdout = "example | PIXEL_VERIFY: PASS | RESULT: PASS\n"
    config = gates.HeadlessConfig(frames=670)
    report = {
        "app": "l1_benchmark", "width": 468, "height": 466, "frames_executed": 670,
        "rendered_frames": 618, "idle_frames": 52, "pixel_verify_enabled": True,
        "pixel_mismatches": 0, "status": "PASS", "format": "rgb565_swapped", "mode": "strip",
        "strip_rows": 16, "total_dirty_pixels": 37367093, "total_replayed_pixels": 59104998,
        "round": True,
    }
    summary = {
        "rendered_frames": 618, "idle_frames": 52, "pixel_mismatches": 0, "frames_executed": 670,
        "format": "rgb565_swapped", "mode": "strip", "strip_rows": 16, "round": True,
    }
    meters_report = {
        **report, "app": "l3_meters", "frames_executed": 1313, "rendered_frames": 533,
        "idle_frames": 780, "total_dirty_pixels": 8159478, "total_replayed_pixels": 21307987,
    }
    meters_summary = {**summary, "frames_executed": 1313, "rendered_frames": 533, "idle_frames": 780}

    def test_requires_stdout_markers_and_valid_json(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "headless.json"
            with self.assertRaisesRegex(gates.GateError, "could not read headless JSON"):
                gates.read_headless_summary(self.stdout, path, "l1_benchmark", self.config)
            path.write_text("{", encoding="utf-8")
            with self.assertRaisesRegex(gates.GateError, "could not read headless JSON"):
                gates.read_headless_summary(self.stdout, path, "l1_benchmark", self.config)
            path.write_text("[]", encoding="utf-8")
            with self.assertRaisesRegex(gates.GateError, "expected a headless JSON object"):
                gates.read_headless_summary(self.stdout, path, "l1_benchmark", self.config)
            path.write_text(json.dumps(self.report), encoding="utf-8")
            self.assertEqual(
                gates.read_headless_summary(self.stdout, path, "l1_benchmark", self.config),
                self.summary,
            )
            for marker in ("PIXEL_VERIFY", "RESULT"):
                with self.subTest(marker=marker), self.assertRaisesRegex(gates.GateError, marker):
                    gates.read_headless_summary(self.stdout.replace(f"{marker}: PASS", ""), path,
                                                "l1_benchmark", self.config)

    def test_rejects_one_frame_native_rgb565_direct_report(self):
        report = {
            "app": "l1_benchmark", "width": 64, "height": 64, "frames_executed": 1,
            "rendered_frames": 1, "idle_frames": 0, "pixel_verify_enabled": True,
            "pixel_mismatches": 0, "status": "PASS", "format": "rgb565", "mode": "direct",
            "strip_rows": 0, "total_dirty_pixels": 4096, "total_replayed_pixels": 4096,
        }
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "headless.json"
            path.write_text(json.dumps(report), encoding="utf-8")
            with self.assertRaisesRegex(gates.GateError, "width expected 468, found 64"):
                gates.read_headless_summary(self.stdout, path, "l1_benchmark", self.config)

    def test_rejects_invalid_summary_fields(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "headless.json"
            for name, value, expected in (
                ("status", "FAIL", "'PASS'"),
                ("pixel_verify_enabled", 1, "True"),
                ("pixel_mismatches", 9, "0"),
                ("pixel_mismatches", False, "0"),
                ("width", 64, "468"),
                ("width", True, "468"),
                ("width", 468.0, "468"),
                ("height", 64, "466"),
                ("round", False, "True"),
                ("round", 1, "True"),
                ("format", "rgb565", "'rgb565_swapped'"),
                ("format", 565, "'rgb565_swapped'"),
                ("mode", "direct", "'strip'"),
                ("mode", True, "'strip'"),
                ("strip_rows", 0, "16"),
                ("strip_rows", True, "16"),
                ("frames_executed", 1, "670"),
                ("frames_executed", 670.0, "670"),
                ("rendered_frames", None, "a non-negative integer"),
                ("rendered_frames", -1, "a non-negative integer"),
                ("idle_frames", -1, "a non-negative integer"),
                ("idle_frames", True, "a non-negative integer"),
                ("total_dirty_pixels", -1, "a non-negative integer"),
                ("total_dirty_pixels", True, "a non-negative integer"),
                ("total_replayed_pixels", -1, "a non-negative integer"),
                ("total_replayed_pixels", "0", "a non-negative integer"),
            ):
                with self.subTest(name=name, value=value):
                    path.write_text(json.dumps({**self.report, name: value}), encoding="utf-8")
                    with self.assertRaises(gates.GateError) as error:
                        gates.read_headless_summary(self.stdout, path, "l1_benchmark", self.config)
                    self.assertEqual(str(error.exception),
                                     f"headless JSON {name} expected {expected}, found {value!r}")
            report = self.report.copy()
            del report["round"]
            path.write_text(json.dumps(report), encoding="utf-8")
            with self.assertRaisesRegex(gates.GateError, "round expected True, found <missing>"):
                gates.read_headless_summary(self.stdout, path, "l1_benchmark", self.config)

    def test_requires_consistent_counts_and_at_least_one_rendered_frame(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "headless.json"
            for rendered, idle, error in (
                (1, 0, r"rendered_frames \+ idle_frames expected 670, found 1"),
                (0, 670, "rendered_frames expected at least 1, found 0"),
            ):
                with self.subTest(rendered=rendered, idle=idle):
                    report = {**self.report, "rendered_frames": rendered, "idle_frames": idle}
                    path.write_text(json.dumps(report), encoding="utf-8")
                    with self.assertRaisesRegex(gates.GateError, error):
                        gates.read_headless_summary(self.stdout, path, "l1_benchmark", self.config)

    def test_build_and_skip_build_run_the_same_examples(self):
        for skip_build in (False, True):
            with self.subTest(skip_build=skip_build), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                bench = "build/examples/headless-bench"
                meters = "build/examples/headless-meters"
                reports = []

                def run(argv, cwd):
                    self.assertEqual(cwd, root)
                    if argv[:2] == ["cmake", "--build"]:
                        binary = root / argv[2] / "mcui_example_headless"
                        binary.parent.mkdir(parents=True)
                        binary.touch()
                    if argv[0] == "cmake":
                        return ""
                    path = Path(argv[-1])
                    self.assertFalse(path.is_relative_to(root))
                    reports.append(path)
                    report = {bench: self.report, meters: self.meters_report}[
                        Path(argv[0]).parent.relative_to(root).as_posix()
                    ]
                    path.write_text(json.dumps(report), encoding="utf-8")
                    return self.stdout

                expected = []
                for build, app, frames in ((bench, "l1_benchmark", "670"),
                                           (meters, "l3_meters", "1313")):
                    binary = root / build / "mcui_example_headless"
                    if skip_build:
                        binary.parent.mkdir(parents=True)
                        binary.touch()
                    else:
                        expected.extend([
                            ["cmake", "-S", "examples/platforms/headless", "-B", build,
                             "--no-warn-unused-cli", f"-DMCUI_EXAMPLE_APP={app}",
                             "-DMCUI_EXAMPLE_FETCH_ASSETS=OFF"],
                            ["cmake", "--build", build, "--parallel"],
                        ])
                    expected.append([
                        str(binary), "--width", "468", "--height", "466", "--round", "--swapped",
                        "--strip-rows", "16", "--frames", frames, "--verify-pixels", "--json",
                    ])
                with patch.object(gates, "run_command", side_effect=run) as command:
                    result = gates.check_headless(root, skip_build)
                actual = [call.args[0] if call.args[0][0] == "cmake" else call.args[0][:-1]
                          for call in command.call_args_list]
                self.assertEqual(actual, expected)
                self.assertEqual(result, {
                    "examples": {"l1_benchmark": self.summary, "l3_meters": self.meters_summary},
                    "errors": [],
                })
                self.assertEqual(len(reports), 2)
                self.assertTrue(all(not path.parent.exists() for path in reports))

    def test_run_and_validation_follow_changed_config(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            binary = root / "build/examples/headless-bench/mcui_example_headless"
            binary.parent.mkdir(parents=True)
            binary.touch()
            for strip_rows, mode, strip_args in (
                (0, "direct", []),
                (8, "strip", ["--strip-rows", "8"]),
            ):
                config = gates.HeadlessConfig(frames=2, width=128, height=96, round=False,
                                              swapped=False, strip_rows=strip_rows)
                report = {
                    **self.report, "width": 128, "height": 96, "frames_executed": 2,
                    "rendered_frames": 2, "idle_frames": 0, "round": False,
                    "format": "rgb565", "mode": mode, "strip_rows": strip_rows,
                }

                def run(argv, cwd):
                    self.assertEqual(cwd, root)
                    self.assertEqual(argv[:-1], [
                        str(binary), "--width", "128", "--height", "96", *strip_args,
                        "--frames", "2", "--verify-pixels", "--json",
                    ])
                    Path(argv[-1]).write_text(json.dumps(report), encoding="utf-8")
                    return self.stdout

                with (
                    self.subTest(strip_rows=strip_rows),
                    patch.object(gates, "HEADLESS_EXAMPLES", (("bench", "l1_benchmark", config),)),
                    patch.object(gates, "run_command", side_effect=run) as command,
                ):
                    result = gates.check_headless(root, True)
                    command.assert_called_once()
                    self.assertEqual(result, {
                        "examples": {"l1_benchmark": {
                            **self.summary, "frames_executed": 2, "rendered_frames": 2,
                            "idle_frames": 0, "round": False, "format": "rgb565",
                            "mode": mode, "strip_rows": strip_rows,
                        }},
                        "errors": [],
                    })

    def test_skip_build_rejects_missing_executable(self):
        with tempfile.TemporaryDirectory() as directory:
            with patch.object(gates, "run_command") as command:
                result = gates.check_headless(Path(directory), True)
            command.assert_not_called()
        self.assertEqual(result["examples"], {})
        self.assertEqual(len(result["errors"]), 2)
        for error, suffix in zip(result["errors"], ("bench", "meters")):
            self.assertIn("missing executable", error)
            self.assertIn(f"headless-{suffix}/mcui_example_headless", error)

    def test_skip_build_fails_the_headless_gate_for_missing_or_wrong_app(self):
        for missing_app in (True, False):
            with self.subTest(missing_app=missing_app), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                for suffix in ("bench", "meters"):
                    binary = root / f"build/examples/headless-{suffix}/mcui_example_headless"
                    binary.parent.mkdir(parents=True)
                    binary.touch()

                def run(argv, cwd):
                    self.assertEqual(cwd, root)
                    report = self.report.copy()
                    if missing_app and Path(argv[0]).parent.name == "headless-meters":
                        del report["app"]
                    Path(argv[-1]).write_text(json.dumps(report), encoding="utf-8")
                    return self.stdout

                with (
                    patch.object(gates, "ROOT", root),
                    patch.object(sys, "argv", ["check_gates.py", "--skip-build", "--json"]),
                    patch.object(gates, "check_heap", return_value={}),
                    patch.object(gates, "check_stack", return_value={}),
                    patch.object(gates, "check_kit_gc", return_value={}),
                    patch.object(gates, "test_python", return_value={}),
                    patch.object(gates, "run_command", side_effect=run),
                    contextlib.redirect_stdout(io.StringIO()) as output,
                ):
                    self.assertEqual(gates.main(), 1)
                report = json.loads(output.getvalue())
                self.assertEqual(report["status"], "FAIL")
                gate = report["gates"][5]
                self.assertEqual(gate["name"], "Headless pixel verification")
                self.assertEqual(gate["status"], "FAIL")
                self.assertEqual(gate["examples"], {"l1_benchmark": self.summary})
                actual = "<missing>" if missing_app else "'l1_benchmark'"
                self.assertEqual(gate["errors"], [
                    f"l3_meters: headless JSON app expected 'l3_meters', found {actual}",
                ])

    def test_cli_gate_order_and_skip_flags(self):
        for skip_headless in (False, True):
            args = ["check_gates.py", "--skip-build", "--json"]
            if skip_headless:
                args.append("--skip-headless")
            with (
                self.subTest(skip_headless=skip_headless),
                patch.object(sys, "argv", args),
                patch.object(gates, "build_and_test") as build,
                patch.object(gates, "check_heap", return_value={}),
                patch.object(gates, "check_stack", return_value={}),
                patch.object(gates, "check_kit_gc", return_value={}) as kit_gc,
                patch.object(gates, "test_python", return_value={}),
                patch.object(gates, "check_headless",
                             return_value={"examples": {"l1_benchmark": self.summary}}) as headless,
                contextlib.redirect_stdout(io.StringIO()) as output,
            ):
                self.assertEqual(gates.main(), 0)
                build.assert_not_called()
                kit_gc.assert_called_once_with(gates.ROOT)
                report = json.loads(output.getvalue())
                self.assertEqual(report["status"], "PASS")
                self.assertEqual([gate["name"] for gate in report["gates"]], [
                    "CMake build and CTest",
                    "Undefined heap symbols",
                    "C++ stack frames",
                    KitGcGateTest.gate_name,
                    "Python unit tests",
                    "Headless pixel verification",
                ])
                self.assertEqual(report["gates"][0]["status"], "SKIP")
                self.assertEqual(report["gates"][3]["status"], "PASS")
                gate = report["gates"][5]
                self.assertEqual(gate["name"], "Headless pixel verification")
                if skip_headless:
                    headless.assert_not_called()
                    self.assertEqual(gate["status"], "SKIP")
                else:
                    headless.assert_called_once_with(gates.ROOT, True)
                    self.assertEqual(gate["status"], "PASS")
                    self.assertEqual(gate["examples"]["l1_benchmark"], self.summary)


if __name__ == "__main__":
    unittest.main()
