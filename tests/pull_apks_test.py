import hashlib
import importlib.util
import pathlib
import sys
import tempfile
import unittest
from unittest.mock import patch


ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("pull_apks", ROOT / "tools/pull-apks.py")
pull_apks = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pull_apks)


class PullApksTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.destination = pathlib.Path(self.temporary.name) / "apk"
        self.files = {
            "/data/app/~~install==/com.mintrocket.drmobile-build==/base.apk": b"base",
            "/data/app/~~install==/com.mintrocket.drmobile-build==/split_UnityDataAssetPack.apk": b"assets",
        }
        self.paths = list(self.files)
        self.path_queries = 0
        self.corrupt_pull = False
        self.changed_paths = False

    def command(self, argv, **kwargs):
        self.assertEqual(argv[:3], ["adb", "-s", "REDMAGIC_SERIAL"])
        args = argv[3:]
        if args == ["shell", "pm", "path", pull_apks.PACKAGE]:
            self.path_queries += 1
            paths = self.paths
            if self.changed_paths and self.path_queries > 1:
                paths = paths[:-1]
            return "\r\n".join("package:" + path for path in paths) + "\r\n"
        if args[:2] == ["shell", "sha256sum"]:
            path = args[2]
            return hashlib.sha256(self.files[path]).hexdigest() + "  " + path + "\n"
        if args[0] == "pull":
            data = b"corrupt" if self.corrupt_pull else self.files[args[1]]
            pathlib.Path(args[2]).write_bytes(data)
            return "1 file pulled\n"
        self.fail(f"Unexpected device command: {argv}")

    def pull(self):
        with patch.object(pull_apks.subprocess, "check_output", side_effect=self.command):
            pull_apks.pull("REDMAGIC_SERIAL", self.destination)

    def assert_no_partial_output(self):
        self.assertEqual(list(self.destination.parent.iterdir()), [])

    def test_complete_split_set_is_verified_from_selected_phone(self):
        self.pull()
        self.assertEqual(
            {file.name: file.read_bytes() for file in self.destination.iterdir()},
            {pathlib.PurePosixPath(name).name: data for name, data in self.files.items()},
        )

    def test_checksum_failure_removes_only_own_staging(self):
        self.corrupt_pull = True
        with self.assertRaisesRegex(RuntimeError, "Checksum mismatch"):
            self.pull()
        self.assert_no_partial_output()

    def test_existing_output_is_preserved(self):
        self.destination.mkdir()
        original = self.destination / "save"
        original.write_bytes(b"preserve")
        with self.assertRaisesRegex(RuntimeError, "Output already exists"):
            self.pull()
        self.assertEqual(original.read_bytes(), b"preserve")
        self.assertEqual(list(self.destination.parent.iterdir()), [self.destination])

    def test_game_update_during_pull_does_not_publish(self):
        self.changed_paths = True
        with self.assertRaisesRegex(RuntimeError, "changed during extraction"):
            self.pull()
        self.assert_no_partial_output()

    def test_missing_base_or_duplicate_names_reject_before_pull(self):
        for paths in [self.paths[1:], [self.paths[0], self.paths[0]]]:
            with self.subTest(paths=paths):
                self.paths = paths
                with self.assertRaisesRegex(RuntimeError, "Incomplete or duplicate"):
                    self.pull()
                self.assert_no_partial_output()

    def test_shell_characters_in_apk_path_reject_before_pull(self):
        self.paths = ["/data/app/base.apk;command"]
        with self.assertRaisesRegex(RuntimeError, "Unexpected installed APK path"):
            self.pull()
        self.assert_no_partial_output()


if __name__ == "__main__":
    unittest.main()
