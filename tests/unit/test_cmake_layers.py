import json
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]


class CMakeLayersTest(unittest.TestCase):
    def test_layer_targets_and_tests_follow_cached_options(self):
        with tempfile.TemporaryDirectory() as tmp:
            api = Path(tmp) / ".cmake/api/v1"
            (api / "query").mkdir(parents=True)
            (api / "query/codemodel-v2").touch()
            for flag, core, kit in (
                (None, True, True),
                ("MCUI_ENABLE_CORE=OFF", False, False),
                ("MCUI_ENABLE_CORE=ON", True, True),
                ("MCUI_ENABLE_KIT=OFF", True, False),
                ("MCUI_ENABLE_CORE=OFF", False, False),
                ("MCUI_ENABLE_CORE=ON", True, False),
            ):
                with self.subTest(flag=flag, core=core, kit=kit):
                    args = ["cmake", "-S", str(ROOT), "-B", tmp, "-DBUILD_TESTING=ON"]
                    if flag:
                        args.append(f"-D{flag}")
                    subprocess.run(args, check=True, stdout=subprocess.DEVNULL)
                    model = next((api / "reply").glob("codemodel-v2-*.json"))
                    config = json.loads(model.read_text())["configurations"][0]
                    targets = {target["name"] for target in config["targets"]}
                    self.assertIn("mcui_render", targets)
                    self.assertIn("test_compositor", targets)
                    self.assertEqual("mcui_core" in targets, core)
                    self.assertEqual("test_observable" in targets, core)
                    self.assertEqual("mcui_kit" in targets, kit)
                    self.assertEqual("test_kit_core" in targets, kit)
