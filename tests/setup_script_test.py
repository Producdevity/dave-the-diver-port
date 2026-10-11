import pathlib
import shutil
import subprocess
import tempfile
import unittest

SCRIPT = pathlib.Path(__file__).resolve().parents[1] / "packaging/portmaster/davethediver/davethediver/tools/setup"


class SetupScriptTest(unittest.TestCase):
    def run_script(self, status):
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            (root / "tools").mkdir()
            shutil.copyfile(SCRIPT, root / "tools/setup")
            binary = root / "dave-setup"
            binary.write_text(f'#!/bin/sh\nprintf "%s\\n" "conversion output"\nexit {status}\n')
            binary.chmod(0o755)
            result = subprocess.run(["bash", str(root / "tools/setup")], capture_output=True, text=True, timeout=10)
            self.assertEqual((root / "setup.log").read_text(), "conversion output\n")
            return result

    def test_success_retains_converter_output(self):
        result = self.run_script(0)
        self.assertEqual(result.returncode, 0)
        self.assertEqual(result.stdout, "conversion output\n")

    def test_failure_reaches_patcher_and_log(self):
        result = self.run_script(7)
        self.assertEqual(result.returncode, 1)
        self.assertEqual(result.stdout, "conversion output\nPATCH_FAIL_MSG:Game setup failed. See setup.log.\nPatching process failed!\n")


if __name__ == "__main__":
    unittest.main()
