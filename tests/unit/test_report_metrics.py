import json
import shlex
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch


sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
try:
    import check_gates as gates
    import report_metrics as metrics
finally:
    sys.path.pop(0)


SAMPLE_GATES = {
    "status": "PASS",
    "gates": [
        {
            "name": "C++ stack frames",
            "status": "PASS",
            "matrices": {
                "headless": {
                    "maxima_bytes": {"src/render/dirty_tracker.cc": 480},
                    "functions_bytes": {"DirtyTracker::Compute": 480},
                },
                "headless-all": {
                    "maxima_bytes": {
                        "src/render/ttf_font.cc": 912,
                        "src/render/codec_gif.cc": 864,
                        "src/render/compositor.cc": 832,
                        "src/render/software_rasterizer.cc": 688,
                        "src/render/canvas.cc": 560,
                        "src/render/vector_rasterizer.cc": 544,
                        "src/render/text_layout.cc": 544,
                        "src/render/codec_png.cc": 544,
                        "src/kit/builder.cc": 528,
                        "src/render/codec_qoi.cc": 496,
                        "src/core/id.cc": 128,
                    },
                    "functions_bytes": {"DirtyTracker::Compute": 480},
                },
            },
        },
        {
            "name": "L3 link-time GC and symbol hygiene",
            "status": "PASS",
            "matrices": {
                "headless": {"probe_text_bytes": 27084, "default_styles_text_bytes": 27256},
                "headless-all": {"probe_text_bytes": 47500, "default_styles_text_bytes": 29308},
            },
        },
        {
            "name": "Headless pixel verification",
            "status": "PASS",
            "examples": {
                "l1_benchmark": {
                    "frames_executed": 670, "rendered_frames": 618, "idle_frames": 52,
                    "pixel_mismatches": 0,
                },
            },
        },
    ],
}


class ReportMetricsTest(unittest.TestCase):
    def test_format_delta_thresholds_and_signs(self):
        self.assertEqual(metrics.format_delta(100, None, 32), "—")
        self.assertEqual(metrics.format_delta(None, 100, 32), "—")
        self.assertEqual(metrics.format_delta(100, 100, 32), "0")
        self.assertEqual(metrics.format_delta(84, 100, 32), "✅ -16 B")
        self.assertEqual(metrics.format_delta(116, 100, 32), "+16 B")
        self.assertEqual(metrics.format_delta(132, 100, 32), "⚠️ +32 B")

    def test_render_markdown_without_and_with_baseline_diff(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            current = metrics.collect_metrics(
                root, SAMPLE_GATES, "Linux GCC", skip_stack_probe=True, darwin=False
            )
            current["archive_text_bytes"] = {
                "headless": {"render": 90000, "core": 19000, "kit": 88000},
                "headless-all": {"render": 300000, "core": 19000, "kit": 90000},
            }
            current["call_chain_stack"] = {
                "vector_fill": {"peak_stack_bytes": 3072, "hash": "a9d739dc"},
                "vector_trim_wrap_open": {"peak_stack_bytes": 3600, "hash": "deadbeef"},
            }

            no_base = metrics.render_markdown(current)
            self.assertIn("No `main` baseline available yet", no_base)
            self.assertIn("`vector_fill` | 3,072 B | — | — | `a9d739dc`", no_base)

            baseline = json.loads(json.dumps(current))
            baseline["call_chain_stack"]["vector_fill"]["peak_stack_bytes"] = 3200
            baseline["call_chain_stack"]["vector_trim_wrap_open"] = {
                "peak_stack_bytes": 3552, "hash": "adde043a",
            }
            baseline["stack_frames"]["headless-all"]["maxima_bytes"]["src/core/id.cc"] = 0
            baseline["archive_text_bytes"]["headless"]["render"] = 89000

            with_base = metrics.render_markdown(current, baseline)
            self.assertIn("✅ -128 B", with_base)
            self.assertIn("⚠️ +48 B", with_base)
            self.assertIn("⚠️ `deadbeef` (was `adde043a`)", with_base)
            self.assertIn("`src/core/id.cc` | 128 B | 0 B | ⚠️ +128 B", with_base)
            self.assertIn("⚠️ +1,000 B", with_base)

    def test_stack_probe_command_links_archives_in_elf_order(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            build = root / "build" / "headless-all"
            build.mkdir(parents=True)
            entries = []
            for source in (gates.DIRTY_SOURCE, "src/core/id.cc", gates.KIT_STYLES_SOURCE):
                argv = ["/usr/bin/c++", "-DMCUI_RENDER_VECTOR=1", f"-I{root / 'include'}",
                        "-o", "out.o", "-c", str(root / source)]
                entries.append({
                    "directory": str(build), "file": str(root / source),
                    "command": shlex.join(argv),
                })
            (build / "compile_commands.json").write_text(json.dumps(entries), encoding="utf-8")
            archives = [str(build / f"libmcui_{layer}.a")
                        for layer in ("kit", "core", "headless", "render")]
            command, cwd = metrics.stack_probe_command(root, build / "stack_probe", archives)
            self.assertEqual(cwd, build)
            self.assertNotIn("-c", command)
            self.assertIn(str(metrics.STACK_PROBE_SOURCE), command)
            self.assertEqual(command[-4:], archives)

    def test_run_stack_probe_validates_case_status(self):
        fake_cmd = (["c++", "stack_probe.cc"], gates.ROOT)
        with (
            patch.object(metrics, "stack_probe_command", return_value=fake_cmd),
            patch.object(
                gates, "run_command",
                side_effect=["", '{"vector_fill": {"ok": false, "peak_stack_bytes": 128}}'],
            ),
        ):
            with self.assertRaisesRegex(gates.GateError, "vector_fill failed"):
                metrics.run_stack_probe(gates.ROOT)

    def test_cli_writes_json_and_markdown(self):
        with tempfile.TemporaryDirectory() as directory:
            tmp = Path(directory)
            gates_json = tmp / "gates.json"
            out_json = tmp / "metrics.json"
            out_md = tmp / "summary.md"
            gates_json.write_text(json.dumps(SAMPLE_GATES), encoding="utf-8")
            argv = [
                "report_metrics.py", "--gates-json", str(gates_json), "--label", "macOS Clang",
                "--baseline", str(tmp / "missing.json"), "--out-json", str(out_json),
                "--out-md", str(out_md), "--skip-stack-probe",
            ]
            with (
                patch.object(sys, "argv", argv),
                patch.object(metrics, "collect_archive_sizes", return_value={}),
            ):
                self.assertEqual(metrics.main(), 0)
            saved = json.loads(out_json.read_text(encoding="utf-8"))
            self.assertEqual(saved["schema_version"], metrics.SCHEMA_VERSION)
            self.assertEqual(saved["label"], "macOS Clang")
            self.assertIn("Metrics Summary — macOS Clang", out_md.read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
