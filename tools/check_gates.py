import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
import re
import shlex
import subprocess
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
MATRICES = ("headless", "headless-all")
RENDER_MODULES = (
    "MCUI_RENDER_VECTOR", "MCUI_RENDER_EFFECTS", "MCUI_RENDER_TTF",
    "MCUI_RENDER_CODEC_QOI", "MCUI_RENDER_CODEC_PNG", "MCUI_RENDER_CODEC_JPEG",
    "MCUI_RENDER_CODEC_GIF",
)
CORE_DIRS = {"src/render", "src/core", "src/kit"}
DIRTY_SOURCE = "src/render/dirty_tracker.cc"
DIRTY_FUNCTION = "DirtyTracker::Compute"
TTF_SOURCE = "src/render/ttf_font.cc"
KIT_STYLES_SOURCE = "src/kit/default_styles.cc"
KIT_PROBE_CONTROLS = {"DrawLabel", "DrawButton"}
KIT_DRAW_NAMES = KIT_PROBE_CONTROLS | {
    "DrawCard", "DrawDivider", "DrawProgressBar", "DrawProgressArc", "DrawSwitch", "DrawSlider",
    "DrawIcon", "DrawListItem", "DrawScrollbar", "DrawSegmented", "DrawImage", "DrawBackdrop",
    "DrawCheckbox", "DrawRadioItem", "DrawStepper", "DrawBadge", "DrawPageIndicator",
    "DrawSwitchItem", "DrawRoller", "DrawNumberFlow", "DefaultStyles",
}
KIT_DRAW_ENCODINGS = {f"{len(name)}{name}": name for name in sorted(KIT_DRAW_NAMES)}
KIT_DRAW_SYMBOL = re.compile(
    r"^_?_ZZ?N4mcui3kit(?:8internal)?(?:12_GLOBAL__N_1)?L?("
    + "|".join(KIT_DRAW_ENCODINGS) + r")E"
)
STDIO_SYMBOL = re.compile(r"_?(?:v?sn?printf|printf)|_{2,3}(?:v?sn?printf|printf)_chk")
KIT_PROBE_SOURCE = """\
#include "mooncake_ui/kit/builder.h"

int main() {
  mcui::render::DrawCmd commands[32];
  mcui::render::DisplayList list(commands, 32);
  const mcui::render::Rect viewport{0, 0, 128, 96};
  mcui::render::Canvas canvas(list, viewport);
  mcui::kit::PageBuilder page({.canvas = &canvas, .viewport = viewport});
  page.Label({.text = "A"});
  page.Button({.label = "B"});
  return list.Count() == 0;
}
"""
DIRTY_SIGNATURE = (
    "mcui::render::DirtyTracker::Compute",
    ("const mcui::render::DisplayList&", "const mcui::render::DisplayList&",
     "const mcui::render::DisplayCaps&"),
)
RATCHET_LIMITS = {}


TYPE_ALIASES = {
    "uint8_t": "unsigned char", "uint16_t": "unsigned short", "uint32_t": "unsigned int",
    "std::uint8_t": "unsigned char", "std::uint16_t": "unsigned short",
    "std::uint32_t": "unsigned int",
    "unsigned": "unsigned int", "long unsigned int": "unsigned long",
    "unsigned long int": "unsigned long", "short unsigned int": "unsigned short",
    "unsigned short int": "unsigned short",
    "long long unsigned int": "unsigned long long",
    "unsigned long long int": "unsigned long long",
}
SIZE_TYPES = {"unsigned char", "unsigned short", "unsigned int", "unsigned long",
              "unsigned long long"}
SIZE_TYPE_MACRO = re.compile(r"^#define __SIZE_TYPE__[ \t]+(.+)$", re.MULTILINE)
HEAP_SYMBOL = re.compile(r"(?:malloc|calloc|realloc|free)|_Zn[aw][mjy]\w*")
DELETING_DESTRUCTORS = {"_ZdlPv", "_ZdlPvm", "_ZdlPvj"}
CLANG_FRAME = re.compile(
    r"^(.+?):\d+(?::\d+)?: warning: stack frame size \((\d+)\) exceeds limit "
    r"\(\d+\) in '(.+)'(?: \[.*\])?$"
)
GCC_FRAME = re.compile(
    r"^(.+?):\d+(?::\d+)?: warning: the frame size of (\d+) bytes is larger than \d+ bytes"
)
GCC_CONTEXT = re.compile(r"^(\S.*?):(?:\d+(?::\d+)?:)? ([A-Z].*):$")
GCC_FUNCTION = re.compile(
    r"In (?:function|member function|static member function|lambda function|constructor|"
    r"destructor) (?:'(.+)'|‘(.+)’)"
)
FUNCTION_SIGNATURE = re.compile(
    r"(?:[^()]*\s)?((?:\w+::)+\w+)\(([^()]*)\)"
)


@dataclass(frozen=True)
class StackFrame:
    file: str
    function: str
    size: int


@dataclass(frozen=True)
class HeadlessConfig:
    frames: int
    width: int = 468
    height: int = 466
    round: bool = True
    swapped: bool = True
    strip_rows: int = 16

    @property
    def format(self):
        return "rgb565_swapped" if self.swapped else "rgb565"

    @property
    def mode(self):
        return "strip" if self.strip_rows > 0 else "direct"


HEADLESS_EXAMPLES = (
    ("bench", "l1_benchmark", HeadlessConfig(frames=670)),
    ("meters", "l3_meters", HeadlessConfig(frames=1313)),
)


class GateError(Exception):
    pass


def run_command(argv, cwd):
    try:
        result = subprocess.run(
            argv, cwd=cwd, env={**os.environ, "LC_ALL": "C"}, text=True, errors="replace",
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
        )
    except OSError as error:
        raise GateError(f"{argv[0]}: {error.strerror}") from error
    if result.returncode != 0:
        raise GateError(f"{shlex.join(argv)} exited {result.returncode}\n{result.stdout.rstrip()}")
    return result.stdout


def check_matrix_cache(root, matrix):
    cache = root / "build" / matrix / "CMakeCache.txt"
    try:
        lines = cache.read_text(encoding="utf-8").splitlines()
    except (OSError, UnicodeError) as error:
        raise GateError(f"{cache}: {error}") from error
    values = {}
    for line in lines:
        entry, equals, value = line.partition("=")
        name, colon, _ = entry.partition(":")
        if name in RENDER_MODULES and equals and colon:
            if name in values:
                raise GateError(f"{cache}: duplicate {name}")
            values[name] = value
    expected = "OFF" if matrix == "headless" else "ON"
    mismatches = [f"{name} expected {expected}, found {values.get(name, '<missing>')}"
                  for name in RENDER_MODULES if values.get(name) != expected]
    if mismatches:
        raise GateError(f"{cache}: {', '.join(mismatches)}")


def build_and_test(root):
    results = {}
    errors = []
    for matrix in MATRICES:
        try:
            run_command(["cmake", "--preset", matrix], root)
            check_matrix_cache(root, matrix)
            run_command(["cmake", "--build", "--preset", matrix, "--parallel"], root)
            results[matrix] = run_command(
                ["ctest", "--preset", matrix, "--output-on-failure", "--no-tests=error",
                 "--parallel"], root
            ).strip()
        except GateError as error:
            errors.append(f"{matrix}: {error}")
    return {"matrices": results, "errors": errors}


def allocation_symbols(output):
    symbols = set()
    for line in output.splitlines():
        fields = line.split()
        if not fields or (len(fields) > 1 and fields[-2] not in {"U", "w", "v"}):
            continue
        symbol = fields[-1]
        normalized = symbol.partition("@")[0]
        if not normalized.startswith("_Z"):
            normalized = normalized.removeprefix("_")
        if HEAP_SYMBOL.fullmatch(normalized) or (
            normalized.startswith(("_Zdl", "_Zda")) and normalized not in DELETING_DESTRUCTORS
        ):
            symbols.add(symbol)
    return sorted(symbols)


def check_heap(root):
    archives = {}
    errors = []
    for matrix in MATRICES:
        for layer in ("render", "core"):
            archive = f"build/{matrix}/libmcui_{layer}.a"
            try:
                symbols = allocation_symbols(run_command(["nm", "-u", archive], root))
                archives[archive] = symbols
                if symbols:
                    errors.append(f"{archive}: undefined heap symbols {', '.join(symbols)}")
            except GateError as error:
                errors.append(f"{archive}: {error}")
    return {"archives": archives, "errors": errors}


def parse_stack_frames(output):
    context_file = function = None
    frames = []
    for line in output.splitlines():
        context = GCC_CONTEXT.match(line)
        if context:
            context_file = context[1]
            heading = GCC_FUNCTION.fullmatch(context[2])
            if heading:
                function = heading[1] or heading[2]
            elif context[2] == "In lambda function":
                function = "<lambda>"
            else:
                function = None
            continue
        if line.startswith("In file included from "):
            context_file = function = None
            continue
        clang = CLANG_FRAME.match(line)
        gcc = GCC_FRAME.match(line)
        if clang:
            frames.append(StackFrame(clang[1], clang[3], int(clang[2])))
            context_file = function = None
        elif gcc and function and Path(gcc[1]) == Path(context_file):
            frames.append(StackFrame(gcc[1], function, int(gcc[2])))
            context_file = function = None
        elif gcc or ("warning:" in line and "[-Wframe-larger-than" in line):
            raise GateError(f"Could not identify the function for stack diagnostic: {line}")
    return frames


def normalize_parameter(parameter, size_type=None):
    spelling = " ".join(parameter.split())
    suffix = spelling[-1:] if spelling.endswith(("&", "*")) else ""
    base = spelling.removesuffix(suffix).rstrip() if suffix else spelling
    qualifier = ""
    if base.startswith("const "):
        base = base.removeprefix("const ")
        qualifier = "const "
    elif base.endswith(" const"):
        base = base.removesuffix(" const")
        qualifier = "const "
    if size_type is not None and base in {"size_t", "std::size_t"}:
        base = size_type
    return qualifier + TYPE_ALIASES.get(base, base) + suffix


def stack_function(source, frame, size_type=None):
    if frame.file != source:
        return None
    signature = FUNCTION_SIGNATURE.fullmatch(frame.function)
    if signature is None:
        return None
    name, parameters = signature.groups()
    arguments = (
        tuple(normalize_parameter(p, size_type) for p in parameters.split(","))
        if parameters.strip() else ()
    )
    identity = (name, arguments)
    if source == DIRTY_SOURCE and identity == DIRTY_SIGNATURE:
        return DIRTY_FUNCTION
    ratchet = RATCHET_LIMITS.get(source)
    if ratchet is None or name != ratchet[0]:
        return None
    expected = ratchet[1]
    if source == TTF_SOURCE:
        if size_type is None:
            raise GateError(f"{source}: missing probed target __SIZE_TYPE__")
        expected = (*expected[:-1], normalize_parameter(expected[-1], size_type))
    if arguments != expected:
        return None
    return name.removeprefix("mcui::render::").removeprefix("mcui::kit::")


def stack_limit(source, frame, max_frame_bytes, max_dirty_compute_bytes, size_type=None):
    function = stack_function(source, frame, size_type)
    if function == DIRTY_FUNCTION:
        return min(max_frame_bytes, max_dirty_compute_bytes)
    if function is not None:
        return max(max_frame_bytes, RATCHET_LIMITS[source][2])
    return max_frame_bytes


def stack_exceeded(source, frame, max_frame_bytes, max_dirty_compute_bytes, size_type=None):
    return frame.size > stack_limit(
        source, frame, max_frame_bytes, max_dirty_compute_bytes, size_type
    )


def stack_commands(root, matrix):
    database = root / "build" / matrix / "compile_commands.json"
    with database.open(encoding="utf-8") as stream:
        entries = json.load(stream)
    commands = []
    for entry in entries:
        directory = Path(entry["directory"])
        path = (directory / entry["file"]).resolve()
        if not path.is_relative_to(root):
            continue
        source = path.relative_to(root)
        if source.suffix == ".cc" and source.parent.as_posix() in CORE_DIRS:
            argv = entry.get("arguments") or shlex.split(entry["command"])
            commands.append((source.as_posix(), directory, argv))
    sources = {source for source, _, _ in commands}
    if DIRTY_SOURCE not in sources or {str(Path(s).parent) for s in sources} != CORE_DIRS:
        raise GateError(f"Incomplete core translation unit list in {database}")
    return commands


def probe_size_type(argv, directory, source_path):
    command = argv.copy()
    try:
        command[command.index("-o") + 1] = "-"
        command[command.index("-c")] = "-E"
        source_index = next(index for index, arg in enumerate(command[1:], 1)
                            if (directory / arg).resolve() == source_path)
        command[source_index:source_index + 1] = ["-x", "c++", os.devnull]
        output = run_command([*command, "-dM"], directory)
    except (GateError, IndexError, StopIteration, ValueError) as error:
        raise GateError(f"{source_path}: could not probe target __SIZE_TYPE__: {error}") from error
    match = SIZE_TYPE_MACRO.search(output)
    if not match:
        raise GateError(f"{source_path}: compiler did not report target __SIZE_TYPE__")
    size_type = normalize_parameter(match[1])
    if size_type not in SIZE_TYPES:
        raise GateError(f"{source_path}: unsupported target __SIZE_TYPE__ {match[1]!r}")
    return size_type


def inspect_stack_tu(root, source, directory, argv, target):
    size_type = (probe_size_type(argv, directory, root / source)
                 if source == TTF_SOURCE else None)
    command = argv.copy()
    command[command.index("-o") + 1] = target
    command += ["-O2", "-fno-exceptions", "-fno-rtti", "-Wno-error", "-Wframe-larger-than=0",
                "-fdiagnostics-color=never"]
    frames = parse_stack_frames(run_command(command, directory))
    return source, directory, size_type, frames


def check_stack(root, max_frame_bytes, max_dirty_compute_bytes):
    matrices = {}
    errors = []
    workers = max(1, os.cpu_count() or 1)
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(max_workers=workers) as pool:
        for matrix in MATRICES:
            maxima = {}
            functions = {}
            matrices[matrix] = {"maxima_bytes": maxima, "functions_bytes": functions}
            try:
                check_matrix_cache(root, matrix)
                commands = stack_commands(root, matrix)
                futures = [
                    pool.submit(
                        inspect_stack_tu, root, source, directory, argv,
                        str(Path(tmp) / f"{matrix}-{index}.o"),
                    )
                    for index, (source, directory, argv) in enumerate(commands)
                ]
                for future in futures:
                    source, directory, size_type, frames = future.result()
                    maximum = max((frame.size for frame in frames), default=0)
                    maxima[source] = max(maxima.get(source, 0), maximum)
                    for frame in frames:
                        path = (directory / frame.file).resolve()
                        file = (path.relative_to(root).as_posix()
                                if path.is_relative_to(root) else str(path))
                        frame = StackFrame(file, frame.function, frame.size)
                        function = stack_function(source, frame, size_type)
                        if function is not None:
                            functions[function] = max(functions.get(function, 0), frame.size)
                        if stack_exceeded(source, frame, max_frame_bytes,
                                          max_dirty_compute_bytes, size_type):
                            limit = stack_limit(source, frame, max_frame_bytes,
                                                max_dirty_compute_bytes, size_type)
                            errors.append(
                                f"{matrix} {source}: {frame.function}: "
                                f"{frame.size} B exceeds {limit} B ({frame.file})"
                            )
                if DIRTY_FUNCTION not in functions:
                    errors.append(f"{matrix} {DIRTY_SOURCE}: no frame size for {DIRTY_FUNCTION}")
            except (GateError, OSError, ValueError, KeyError, IndexError, TypeError) as error:
                errors.append(f"{matrix}: {error}")
    return {"matrices": matrices, "errors": errors}


def nm_symbols(output, undefined_only=False):
    symbols = set()
    for line in output.splitlines():
        fields = line.split()
        if len(fields) == 1 and undefined_only and not fields[0].endswith(":"):
            symbols.add(fields[0])
        elif len(fields) in (2, 3) and len(fields[-2]) == 1:
            if not undefined_only or fields[-2] in {"U", "w", "v"}:
                symbols.add(fields[-1])
    return symbols


def stdio_symbols(symbols):
    return sorted(symbol for symbol in symbols if STDIO_SYMBOL.fullmatch(symbol.partition("@")[0]))


def kit_draw_symbols(symbols):
    return {KIT_DRAW_ENCODINGS[match[1]] for symbol in symbols
            if (match := KIT_DRAW_SYMBOL.match(symbol))}


def text_size(root, binary, darwin):
    if darwin:
        flags = ["-m", "-arch", "all"]
        pattern = r"^\s*Section (?:__text|\(__TEXT,\s*__text\)):\s*(\d+)\s*$"
    else:
        flags = ["-A"]
        pattern = r"^\s*\.text(?:\.\S+)?\s+(\d+)\s+\d+\s*$"
    output = run_command(["size", *flags, str(binary)], root)
    sizes = re.findall(pattern, output, re.MULTILINE)
    if not sizes:
        raise GateError(f"{binary}: could not read text section size\n{output.rstrip()}")
    return sum(map(int, sizes))


def kit_probe_command(root, matrix, probe, binary, archives, darwin):
    for source, directory, argv in stack_commands(root, matrix):
        if source != KIT_STYLES_SOURCE:
            continue
        command = argv.copy()
        output_index = command.index("-o") + 1
        styles_object = directory / command[output_index]
        command[output_index] = str(binary)
        command.remove("-c")
        source_index = next((index for index, arg in enumerate(command[1:], 1)
                             if (directory / arg).resolve() == root / source), None)
        if source_index is None:
            raise GateError(f"{source}: missing input in compile command")
        command[source_index] = str(probe)
        gc_flag = "-Wl,-dead_strip" if darwin else "-Wl,--gc-sections"
        command += ["-std=c++20", "-O2", "-fno-exceptions", "-fno-rtti",
                    "-ffunction-sections", "-fdata-sections", *archives, gc_flag]
        return command, directory, styles_object
    raise GateError(f"missing compile command for {KIT_STYLES_SOURCE}")


def check_kit_gc(root):
    darwin = sys.platform == "darwin"
    nm = ["nm", "-arch", "all"] if darwin else ["nm"]
    matrices = {}
    errors = []
    with tempfile.TemporaryDirectory() as tmp:
        probe = Path(tmp) / "probe.cc"
        probe.write_text(KIT_PROBE_SOURCE, encoding="utf-8")
        for matrix in MATRICES:
            archives = [str(root / "build" / matrix / f"libmcui_{layer}.a")
                        for layer in ("kit", "core", "render")]
            binary = Path(tmp) / f"probe-{matrix}"
            metrics = matrices[matrix] = {}
            try:
                archive_symbols = nm_symbols(run_command([*nm, "-u", archives[0]], root),
                                             undefined_only=True)
                stdio = metrics["archive_stdio_symbols"] = stdio_symbols(archive_symbols)
                if stdio:
                    errors.append(f"{matrix} libmcui_kit.a: undefined stdio symbols "
                                  f"{', '.join(stdio)}")
            except GateError as error:
                errors.append(f"{matrix} libmcui_kit.a: {error}")
            try:
                check_matrix_cache(root, matrix)
                command, directory, styles_object = kit_probe_command(
                    root, matrix, probe, binary, archives, darwin
                )
                run_command(command, directory)
                symbols = nm_symbols(run_command([*nm, str(binary)], root))
                stdio = metrics["probe_stdio_symbols"] = stdio_symbols(symbols)
                widgets = kit_draw_symbols(symbols)
                retained = metrics["retained_widget_symbols"] = sorted(widgets - KIT_PROBE_CONTROLS)
                missing = sorted(KIT_PROBE_CONTROLS - widgets)
                for label, names in (
                    ("retained stdio symbols", stdio),
                    ("retained unused widget symbols", retained),
                    ("missing default draw symbols", missing),
                ):
                    if names:
                        errors.append(f"{matrix} probe: {label} {', '.join(names)}")
                metrics["probe_text_bytes"] = text_size(root, binary, darwin)
                metrics["default_styles_text_bytes"] = (
                    text_size(root, styles_object, darwin) if styles_object.is_file() else None
                )
            except (GateError, OSError, ValueError, KeyError, IndexError, TypeError) as error:
                errors.append(f"{matrix} probe: {error}")
    return {"matrices": matrices, "errors": errors}


def test_python(root):
    checks = (
        ("output", [sys.executable, "-B", "-m", "unittest", "discover",
                    "-s", "tests/unit", "-p", "test_*.py"]),
        ("skill_refs", [sys.executable, "-B", "tools/sync_skill_refs.py", "--check"]),
    )
    result = {}
    errors = []
    for field, argv in checks:
        try:
            result[field] = run_command(argv, root).strip()
        except GateError as error:
            errors.append(str(error))
    if errors:
        raise GateError("\n".join(errors))
    return result


def headless_field_error(report, name, expected):
    actual = repr(report[name]) if name in report else "<missing>"
    return GateError(f"headless JSON {name} expected {expected}, found {actual}")


def read_headless_summary(output, report_path, expected_app, config):
    markers = {field.strip() for line in output.splitlines() for field in line.split(" | ")}
    for marker in ("PIXEL_VERIFY: PASS", "RESULT: PASS"):
        if marker not in markers:
            raise GateError(f"missing {marker}\n{output.rstrip()}")
    try:
        report = json.loads(report_path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise GateError(f"could not read headless JSON: {error}") from error
    if not isinstance(report, dict):
        raise GateError("expected a headless JSON object")
    expected_fields = {
        "app": expected_app,
        "status": "PASS",
        "pixel_verify_enabled": True,
        "pixel_mismatches": 0,
        "width": config.width,
        "height": config.height,
        "strip_rows": config.strip_rows,
        "round": config.round,
        "format": config.format,
        "mode": config.mode,
        "frames_executed": config.frames,
    }
    for name, expected in expected_fields.items():
        value = report.get(name)
        if type(value) is not type(expected) or value != expected:
            raise headless_field_error(report, name, repr(expected))
    for name in ("rendered_frames", "idle_frames", "total_dirty_pixels", "total_replayed_pixels"):
        value = report.get(name)
        if type(value) is not int or value < 0:
            raise headless_field_error(report, name, "a non-negative integer")
    accounted_frames = report["rendered_frames"] + report["idle_frames"]
    if accounted_frames != config.frames:
        raise GateError(f"headless JSON rendered_frames + idle_frames expected {config.frames}, "
                        f"found {accounted_frames}")
    if report["rendered_frames"] == 0:
        raise headless_field_error(report, "rendered_frames", "at least 1")
    return {name: report[name] for name in (
        "rendered_frames", "idle_frames", "pixel_mismatches", "frames_executed",
        "format", "mode", "strip_rows", "round",
    )}


def check_headless(root, skip_build):
    examples = {}
    errors = []
    with tempfile.TemporaryDirectory() as tmp:
        for suffix, app, config in HEADLESS_EXAMPLES:
            build_dir = f"build/examples/headless-{suffix}"
            binary = root / build_dir / "mcui_example_headless"
            report = Path(tmp) / f"{app}.json"
            try:
                if not skip_build:
                    run_command(
                        ["cmake", "-S", "examples/platforms/headless", "-B", build_dir,
                         "--no-warn-unused-cli", f"-DMCUI_EXAMPLE_APP={app}",
                         "-DMCUI_EXAMPLE_FETCH_ASSETS=OFF"],
                        root,
                    )
                    run_command(["cmake", "--build", build_dir, "--parallel"], root)
                if not binary.is_file():
                    raise GateError(f"missing executable {binary}")
                argv = [str(binary), "--width", str(config.width), "--height", str(config.height)]
                if config.round:
                    argv.append("--round")
                if config.swapped:
                    argv.append("--swapped")
                if config.strip_rows > 0:
                    argv.extend(["--strip-rows", str(config.strip_rows)])
                argv.extend(["--frames", str(config.frames), "--verify-pixels", "--json",
                             str(report)])
                output = run_command(argv, root)
                examples[app] = read_headless_summary(output, report, app, config)
            except GateError as error:
                errors.append(f"{app}: {error}")
    return {"examples": examples, "errors": errors}


def run_gate(name, check):
    try:
        result = check()
    except GateError as error:
        result = {"errors": [str(error)]}
    return {"name": name, "status": "FAIL" if result.get("errors") else "PASS", **result}


def byte_limit(value):
    limit = int(value)
    if limit < 0:
        raise argparse.ArgumentTypeError("expected a non-negative byte limit")
    return limit


def main():
    parser = argparse.ArgumentParser(description="Run the mooncake-ui release gates.")
    parser.add_argument("--skip-build", action="store_true")
    parser.add_argument("--skip-headless", action="store_true")
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--max-frame-bytes", type=byte_limit, default=1024)
    parser.add_argument("--max-dirty-compute-bytes", type=byte_limit, default=512)
    args = parser.parse_args()

    build_name = "CMake build and CTest"
    headless_name = "Headless pixel verification"
    gates = [
        {"name": build_name, "status": "SKIP"} if args.skip_build else
        run_gate(build_name, lambda: build_and_test(ROOT)),
        run_gate("Undefined heap symbols", lambda: check_heap(ROOT)),
        run_gate("C++ stack frames", lambda: check_stack(
            ROOT, args.max_frame_bytes, args.max_dirty_compute_bytes
        )),
        run_gate("L3 link-time GC and symbol hygiene", lambda: check_kit_gc(ROOT)),
        run_gate("Python unit tests", lambda: test_python(ROOT)),
        {"name": headless_name, "status": "SKIP"} if args.skip_headless else
        run_gate(headless_name, lambda: check_headless(ROOT, args.skip_build)),
    ]
    failed = any(gate["status"] == "FAIL" for gate in gates)
    if args.json:
        print(json.dumps({"status": "FAIL" if failed else "PASS", "gates": gates}, indent=2))
    else:
        for gate in gates:
            print(f"{gate['status']} {gate['name']}")
            for error in gate.get("errors", []):
                print(error)
        passed = sum(gate["status"] == "PASS" for gate in gates)
        print(f"{passed}/{len(gates)} PASS")
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
