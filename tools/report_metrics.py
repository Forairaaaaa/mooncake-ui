import argparse
import json
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOOLS_DIR = Path(__file__).resolve().parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import check_gates as gates

SCHEMA_VERSION = 1
ARCHIVE_LAYERS = ("render", "core", "kit")
STACK_PROBE_SOURCE = ROOT / "tools" / "stack_probe.cc"
TOP_TU_COUNT = 10
STACK_WARN_DELTA = 32
TEXT_WARN_DELTA = 512


def find_gate(report, name):
    for gate in report.get("gates", []):
        if gate.get("name") == name:
            return gate
    return {}


def collect_archive_sizes(root, darwin):
    sizes = {}
    for matrix in gates.MATRICES:
        matrix_sizes = sizes[matrix] = {}
        for layer in ARCHIVE_LAYERS:
            archive = root / "build" / matrix / f"libmcui_{layer}.a"
            if archive.is_file():
                matrix_sizes[layer] = gates.text_size(root, archive, darwin)
    return sizes


def stack_probe_command(root, binary, archives):
    for source, directory, argv in gates.stack_commands(root, "headless-all"):
        if source != gates.KIT_STYLES_SOURCE:
            continue
        command = argv.copy()
        command[command.index("-o") + 1] = str(binary)
        command.remove("-c")
        source_index = next(
            (index for index, arg in enumerate(command[1:], 1)
             if (directory / arg).resolve() == root / source),
            None,
        )
        if source_index is None:
            raise gates.GateError(f"{source}: missing input in compile command")
        command[source_index] = str(STACK_PROBE_SOURCE)
        command += [
            f"-I{root}",
            f"-I{root / 'backends' / 'headless'}",
            "-std=c++20", "-O2", "-fno-exceptions", "-fno-rtti",
            *([] if sys.platform == "darwin" else ["-pthread"]),
            *archives,
        ]
        return command, directory
    raise gates.GateError(f"missing compile command for {gates.KIT_STYLES_SOURCE}")


def run_stack_probe(root):
    archives = [
        str(root / "build" / "headless-all" / f"libmcui_{layer}.a")
        for layer in ("kit", "core", "headless", "render")
    ]
    with tempfile.TemporaryDirectory() as tmp:
        binary = Path(tmp) / "stack_probe"
        command, directory = stack_probe_command(root, binary, archives)
        gates.run_command(command, directory)
        output = gates.run_command([str(binary)], root)
    parsed = json.loads(output)
    if not isinstance(parsed, dict) or not parsed:
        raise gates.GateError("stack_probe returned empty or invalid JSON")
    results = {}
    for name, entry in parsed.items():
        if not entry.get("ok") or type(entry.get("peak_stack_bytes")) is not int:
            raise gates.GateError(f"stack_probe case {name} failed: {entry}")
        if entry["peak_stack_bytes"] <= 0:
            raise gates.GateError(f"stack_probe case {name} reported non-positive stack")
        results[name] = {
            "peak_stack_bytes": entry["peak_stack_bytes"],
            "hash": str(entry.get("hash", "")),
        }
    return results


def collect_metrics(root, gates_report, label, skip_stack_probe=False, darwin=None):
    if darwin is None:
        darwin = sys.platform == "darwin"
    stack_gate = find_gate(gates_report, "C++ stack frames")
    kit_gate = find_gate(gates_report, "L3 link-time GC and symbol hygiene")
    headless_gate = find_gate(gates_report, "Headless pixel verification")

    stack_matrices = stack_gate.get("matrices", {})
    kit_matrices = kit_gate.get("matrices", {})

    metrics = {
        "schema_version": SCHEMA_VERSION,
        "label": label,
        "status": gates_report.get("status", "UNKNOWN"),
        "archive_text_bytes": collect_archive_sizes(root, darwin),
        "kit_gc": {
            matrix: {
                "probe_text_bytes": data.get("probe_text_bytes"),
                "default_styles_text_bytes": data.get("default_styles_text_bytes"),
            }
            for matrix, data in kit_matrices.items()
        },
        "stack_frames": {
            matrix: {
                "maxima_bytes": dict(data.get("maxima_bytes", {})),
                "functions_bytes": dict(data.get("functions_bytes", {})),
            }
            for matrix, data in stack_matrices.items()
        },
        "call_chain_stack": {} if skip_stack_probe else run_stack_probe(root),
        "headless": dict(headless_gate.get("examples", {})),
    }
    return metrics


def format_bytes(value):
    return "—" if value is None else f"{value:,} B"


def format_delta(current, previous, warn_threshold):
    if current is None or previous is None:
        return "—"
    delta = current - previous
    if delta == 0:
        return "0"
    if delta < 0:
        return f"✅ {delta:+,} B"
    if delta >= warn_threshold:
        return f"⚠️ {delta:+,} B"
    return f"{delta:+,} B"


def render_markdown(metrics, baseline=None):
    has_base = isinstance(baseline, dict)
    base_label = baseline.get("label", "main") if has_base else None
    lines = [f"## Metrics Summary — {metrics['label']}"]
    if has_base:
        lines.append(f"_Comparing against latest `main` baseline ({base_label})._")
    else:
        lines.append("_No `main` baseline available yet; this run establishes reference values._")
    lines.append("")

    call_chain = metrics.get("call_chain_stack", {})
    if call_chain:
        base_chain = (baseline or {}).get("call_chain_stack", {})
        lines.append("### Cumulative Call-Chain Peak Stack (`headless-all`, `-O2`)")
        lines.append("")
        lines.append("| Case | Current | `main` | Δ | Pixel Hash |")
        lines.append("| :--- | ---: | ---: | ---: | :--- |")
        for name, entry in call_chain.items():
            curr_val = entry.get("peak_stack_bytes")
            base_entry = base_chain.get(name) or {}
            base_val = base_entry.get("peak_stack_bytes")
            curr_hash = entry.get("hash", "")
            base_hash = base_entry.get("hash", "")
            hash_cell = f"`{curr_hash}`"
            if base_hash and curr_hash and base_hash != curr_hash:
                hash_cell = f"⚠️ `{curr_hash}` (was `{base_hash}`)"
            lines.append(
                f"| `{name}` | {format_bytes(curr_val)} | {format_bytes(base_val)} | "
                f"{format_delta(curr_val, base_val, STACK_WARN_DELTA)} | {hash_cell} |"
            )
        lines.append("")

    all_stack = metrics.get("stack_frames", {}).get("headless-all", {})
    base_all_stack = (baseline or {}).get("stack_frames", {}).get("headless-all", {})
    maxima = all_stack.get("maxima_bytes", {})
    base_maxima = base_all_stack.get("maxima_bytes", {})
    dirty_curr = all_stack.get("functions_bytes", {}).get(gates.DIRTY_FUNCTION)
    dirty_base = base_all_stack.get("functions_bytes", {}).get(gates.DIRTY_FUNCTION)
    if maxima or dirty_curr is not None:
        lines.append("### Single-Function Stack Frames (`headless-all`, `-O2`, limit 1,024 B)")
        lines.append("")
        lines.append("| Target | Current | `main` | Δ |")
        lines.append("| :--- | ---: | ---: | ---: |")
        if dirty_curr is not None:
            lines.append(
                f"| `{gates.DIRTY_FUNCTION}` (limit 512 B) | {format_bytes(dirty_curr)} | "
                f"{format_bytes(dirty_base)} | "
                f"{format_delta(dirty_curr, dirty_base, STACK_WARN_DELTA)} |"
            )
        top_sources = sorted(maxima.items(), key=lambda item: (-item[1], item[0]))[:TOP_TU_COUNT]
        shown = {src for src, _ in top_sources}
        changed = [
            (src, val) for src, val in sorted(maxima.items())
            if src not in shown and src in base_maxima and base_maxima[src] != val
        ]
        for src, val in [*top_sources, *changed]:
            base_val = base_maxima.get(src)
            lines.append(
                f"| `{src}` | {format_bytes(val)} | {format_bytes(base_val)} | "
                f"{format_delta(val, base_val, STACK_WARN_DELTA)} |"
            )
        lines.append("")

    archives = metrics.get("archive_text_bytes", {})
    base_archives = (baseline or {}).get("archive_text_bytes", {})
    kit_gc = metrics.get("kit_gc", {})
    base_kit_gc = (baseline or {}).get("kit_gc", {})
    if archives or kit_gc:
        lines.append("### Code Size (`.text` bytes)")
        lines.append("")
        lines.append("| Matrix / Artifact | Current | `main` | Δ |")
        lines.append("| :--- | ---: | ---: | ---: |")
        for matrix in gates.MATRICES:
            for layer in ARCHIVE_LAYERS:
                curr_val = archives.get(matrix, {}).get(layer)
                if curr_val is None:
                    continue
                base_val = base_archives.get(matrix, {}).get(layer)
                lines.append(
                    f"| `{matrix}` / `libmcui_{layer}.a` | {format_bytes(curr_val)} | "
                    f"{format_bytes(base_val)} | "
                    f"{format_delta(curr_val, base_val, TEXT_WARN_DELTA)} |"
                )
            for field, label_name in (
                ("probe_text_bytes", "L3 minimal probe"),
                ("default_styles_text_bytes", "L3 default_styles.o"),
            ):
                curr_val = kit_gc.get(matrix, {}).get(field)
                if curr_val is None:
                    continue
                base_val = base_kit_gc.get(matrix, {}).get(field)
                lines.append(
                    f"| `{matrix}` / {label_name} | {format_bytes(curr_val)} | "
                    f"{format_bytes(base_val)} | "
                    f"{format_delta(curr_val, base_val, TEXT_WARN_DELTA)} |"
                )
        lines.append("")

    headless = metrics.get("headless", {})
    if headless:
        lines.append("### Headless Pixel Verification")
        lines.append("")
        lines.append("| App | Frames | Rendered / Idle | Mismatches |")
        lines.append("| :--- | ---: | ---: | ---: |")
        for app, summary in headless.items():
            lines.append(
                f"| `{app}` | {summary.get('frames_executed', '—')} | "
                f"{summary.get('rendered_frames', '—')} / {summary.get('idle_frames', '—')} | "
                f"{summary.get('pixel_mismatches', '—')} |"
            )
        lines.append("")

    return "\n".join(lines)


def load_optional_json(path):
    if path is None or not path.is_file():
        return None
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
        return data if isinstance(data, dict) else None
    except (OSError, ValueError):
        return None


def main():
    parser = argparse.ArgumentParser(description="Collect and summarize mooncake-ui metrics.")
    parser.add_argument("--gates-json", type=Path, required=True)
    parser.add_argument("--label", default="local")
    parser.add_argument("--baseline", type=Path)
    parser.add_argument("--out-json", type=Path)
    parser.add_argument("--out-md", type=Path)
    parser.add_argument("--skip-stack-probe", action="store_true")
    args = parser.parse_args()

    gates_report = json.loads(args.gates_json.read_text(encoding="utf-8"))
    metrics = collect_metrics(
        ROOT, gates_report, args.label, skip_stack_probe=args.skip_stack_probe
    )
    baseline = load_optional_json(args.baseline)
    markdown = render_markdown(metrics, baseline)

    if args.out_json is not None:
        args.out_json.parent.mkdir(parents=True, exist_ok=True)
        args.out_json.write_text(json.dumps(metrics, indent=2) + "\n", encoding="utf-8")
    if args.out_md is not None:
        args.out_md.parent.mkdir(parents=True, exist_ok=True)
        with args.out_md.open("a", encoding="utf-8") as stream:
            stream.write(markdown)
            if not markdown.endswith("\n"):
                stream.write("\n")
    else:
        print(markdown)
    return 0


if __name__ == "__main__":
    sys.exit(main())
