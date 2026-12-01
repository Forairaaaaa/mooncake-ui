import contextlib
import io
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch


sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
try:
    import sync_skill_refs as sync
finally:
    sys.path.pop(0)


SOURCE_SENTENCE = (
    "Default skin tokens and geometry are documented in "
    "[`docs/L3_DEFAULT_THEME.md`](../L3_DEFAULT_THEME.md)."
)
TARGET_SENTENCE = (
    "Styling and craft guidelines are in "
    "[`craft-and-anti-slop.md`](../craft-and-anti-slop.md)."
)


class RepositorySkillRefsTest(unittest.TestCase):
    def test_repository_skill_refs_are_in_sync(self):
        result = subprocess.run(
            [sys.executable, "-B", str(Path(sync.__file__)), "--check"],
            capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "OK: 7 API reference files in sync.\n")


class SkillRefSyncTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        root = Path(directory.name)
        self.source = root / "docs" / "api"
        self.destination = root / "skills" / "mooncake-ui" / "references" / "api"
        for field, path in (("SRC_DIR", self.source), ("DST_DIR", self.destination)):
            path.mkdir(parents=True)
            override = patch.object(sync, field, path)
            override.start()
            self.addCleanup(override.stop)

    def run_sync(self, *args):
        with (
            patch.object(sys, "argv", ["sync_skill_refs.py", *args]),
            contextlib.redirect_stdout(io.StringIO()) as stdout,
            contextlib.redirect_stderr(io.StringIO()) as stderr,
        ):
            status = sync.main()
        return status, stdout.getvalue(), stderr.getvalue()

    def test_rewrites_sentence_before_link_targets(self):
        (self.source / "kit.md").write_text(f"> API · {SOURCE_SENTENCE}\n", encoding="utf-8")
        (self.destination / "kit.md").write_text(f"> API · {TARGET_SENTENCE}\n", encoding="utf-8")
        self.assertEqual(self.run_sync("--check"), (0, "OK: 1 API reference files in sync.\n", ""))

    def test_stale_rule_fails_both_modes_before_writing_files(self):
        (self.source / "core.md").write_bytes(b"new content\n")
        original = {"core.md": b"old content\n", "extra.md": b"keep this file\n"}
        for name, content in original.items():
            (self.destination / name).write_bytes(content)

        for count in (0, 2):
            (self.source / "kit.md").write_text((SOURCE_SENTENCE + "\n") * count, encoding="utf-8")
            for args in (("--check",), ()):
                with self.subTest(count=count, args=args):
                    status, stdout, stderr = self.run_sync(*args)
                    self.assertNotEqual(status, 0)
                    self.assertEqual(stdout, "")
                    self.assertEqual(stderr, f"STALE_REWRITE: kit.md: {SOURCE_SENTENCE[:40]}\n")
                    self.assertEqual(
                        {path.name: path.read_bytes() for path in self.destination.iterdir()},
                        original,
                    )

    def test_rewrites_all_four_link_targets_in_files_without_sentence_rules(self):
        (self.source / "core.md").write_bytes(
            b"[Architecture](../ARCHITECTURE.md)\n"
            b"[Rendering](../L1_ARCHITECTURE.md)\n"
            b"[Style](../L3_DEFAULT_THEME.md)\n"
            b"[Development](../DEVELOPMENT.md)\n"
        )
        (self.destination / "core.md").write_bytes(
            b"[Architecture](../architecture-and-layering.md)\n"
            b"[Rendering](../hardware-and-acceleration.md)\n"
            b"[Style](../craft-and-anti-slop.md)\n"
            b"[Development](../simulator-and-hil-testing.md)\n"
        )
        self.assertEqual(self.run_sync("--check"), (0, "OK: 1 API reference files in sync.\n", ""))

    def test_reports_differing_missing_and_extra_files(self):
        (self.source / "core.md").write_bytes(b"expected content\n")
        (self.source / "render.md").write_bytes(b"missing content\n")
        (self.destination / "core.md").write_bytes(b"different content\n")
        (self.destination / "extra.md").write_bytes(b"extra content\n")
        self.assertEqual(self.run_sync("--check"), (
            1, "", "DRIFT_DETECTED: differs: core.md, missing: render.md, extra: extra.md\n",
        ))


if __name__ == "__main__":
    unittest.main()
