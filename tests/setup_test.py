import pathlib
import fcntl
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile

BINARY = str(pathlib.Path(sys.argv.pop(1)).resolve())


class SetupTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = pathlib.Path(self.temporary.name)
        self.apks = self.root / "apk"
        self.apks.mkdir()
        self.output = self.root / "gamedata"

    def run_setup(self):
        return subprocess.run(
            [BINARY, str(self.apks), str(self.output)],
            text=True, capture_output=True, timeout=30,
        )

    def write_apk(self, name, files):
        with zipfile.ZipFile(self.apks / name, "w", zipfile.ZIP_DEFLATED) as archive:
            for path, contents in files.items():
                archive.writestr(path, contents)

    def payload(self):
        ident = b"\x7fELF\x02\x01\x01" + bytes(9)
        header = struct.pack("<16sHHIQQQIHHHHHH", ident, 3, 183, 1, 0, 64, 0, 0, 64, 56, 1, 0, 0, 0)
        files = {
            "assets/bin/Data/boot.config": b"test",
            "assets/bin/Data/data.unity3d": b"test",
            "assets/bin/Data/Resources/unity default resources": b"test",
            "assets/bin/Data/resources.resource": b"test",
            "assets/bin/Data/sharedassets0.resource": b"test",
            "assets/bin/Data/datapack.unity3d": b"test",
            "assets/bin/Data/Managed/Metadata/global-metadata.dat": b"test",
            "assets/aa/settings.json": b"{}",
            "assets/other.xml": b"<test/>",
        }
        files.update({f"lib/arm64-v8a/{name}.so": header for name in ("libmain", "libunity", "libil2cpp")})
        return files

    def test_unsupported_version_preserves_input_and_removes_output(self):
        files = self.payload()
        self.write_apk("game.apk", files | {"classes.dex": b"unused"})
        before = (self.apks / "game.apk").read_bytes()
        result = self.run_setup()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("UnsupportedGameVersion", result.stdout)
        self.assertFalse(self.output.exists())
        self.assertEqual((self.apks / "game.apk").read_bytes(), before)

    def test_existing_output_is_untouched(self):
        self.output.mkdir()
        save = self.output / "save"
        save.write_text("preserve")
        self.assertNotEqual(self.run_setup().returncode, 0)
        self.assertEqual(save.read_text(), "preserve")

    def run_install(self):
        return subprocess.run(
            [BINARY, "--install", str(self.apks), str(self.output)],
            text=True, capture_output=True, timeout=30,
        )

    def prepared(self, destination, recipe):
        destination.mkdir(parents=True)
        for name, contents in self.payload().items():
            if name == "assets/bin/Data/datapack.unity3d":
                name = "UnityDataAssetPack/assets/bin/Data/datapack.unity3d"
            path = destination / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(contents)
        (destination / ".portmaster-prepared").write_text(
            f"DAVE THE DIVER Android 1.0.35; asset recipe {recipe}\n"
        )

    def snapshot(self, directory):
        return {str(p.relative_to(directory)): p.read_bytes()
                for p in directory.rglob("*") if p.is_file()}

    def test_current_recipe_is_idempotent_without_input(self):
        self.prepared(self.output, 10)
        before = self.snapshot(self.output)
        self.assertEqual(self.run_install().returncode, 0)
        self.assertEqual(self.snapshot(self.output), before)

    def test_failed_upgrade_preserves_previous_recipe_and_apk(self):
        self.prepared(self.output, 1)
        before = self.snapshot(self.output)
        self.write_apk("game.apk", self.payload())
        apk = (self.apks / "game.apk").read_bytes()
        result = self.run_install()
        self.assertIn("UnsupportedGameVersion", result.stdout)
        self.assertEqual(self.snapshot(self.output), before)
        self.assertEqual((self.apks / "game.apk").read_bytes(), apk)
        self.assertFalse((self.root / "gamedata.setup").exists())

    def test_failed_font_upgrade_preserves_recipe_two(self):
        self.prepared(self.output, 2)
        before = self.snapshot(self.output)
        self.assertIn("NoGameAssets", self.run_install().stdout)
        self.assertEqual(self.snapshot(self.output), before)
        self.assertFalse((self.root / "gamedata.setup").exists())

    def test_failed_phone_upgrade_preserves_recipe_three(self):
        self.prepared(self.output, 3)
        before = self.snapshot(self.output)
        self.assertIn("NoGameAssets", self.run_install().stdout)
        self.assertEqual(self.snapshot(self.output), before)
        self.assertFalse((self.root / "gamedata.setup").exists())

    def test_failed_fish_upgrade_preserves_recipe_four(self):
        self.prepared(self.output, 4)
        before = self.snapshot(self.output)
        self.assertIn("NoGameAssets", self.run_install().stdout)
        self.assertEqual(self.snapshot(self.output), before)
        self.assertFalse((self.root / "gamedata.setup").exists())

    def test_failed_effects_upgrade_preserves_recipe_five(self):
        self.prepared(self.output, 5)
        before = self.snapshot(self.output)
        self.assertIn("NoGameAssets", self.run_install().stdout)
        self.assertEqual(self.snapshot(self.output), before)
        self.assertFalse((self.root / "gamedata.setup").exists())

    def test_failed_pause_upgrade_preserves_recipe_six(self):
        self.prepared(self.output, 6)
        before = self.snapshot(self.output)
        self.assertIn("NoGameAssets", self.run_install().stdout)
        self.assertEqual(self.snapshot(self.output), before)
        self.assertFalse((self.root / "gamedata.setup").exists())

    def test_failed_coral_upgrade_preserves_recipe_seven(self):
        self.prepared(self.output, 7)
        before = self.snapshot(self.output)
        self.assertIn("NoGameAssets", self.run_install().stdout)
        self.assertEqual(self.snapshot(self.output), before)
        self.assertFalse((self.root / "gamedata.setup").exists())

    def test_failed_terrain_upgrade_preserves_recipe_eight(self):
        self.prepared(self.output, 8)
        before = self.snapshot(self.output)
        self.assertIn("NoGameAssets", self.run_install().stdout)
        self.assertEqual(self.snapshot(self.output), before)
        self.assertFalse((self.root / "gamedata.setup").exists())

    def test_failed_portrait_upgrade_preserves_recipe_nine(self):
        self.prepared(self.output, 9)
        before = self.snapshot(self.output)
        self.assertIn("NoGameAssets", self.run_install().stdout)
        self.assertEqual(self.snapshot(self.output), before)
        self.assertFalse((self.root / "gamedata.setup").exists())

    def test_interrupted_replacement_restores_previous_recipe(self):
        staging = self.root / "gamedata.setup"
        self.prepared(staging / "previous", 1)
        before = self.snapshot(staging / "previous")
        (staging / ".portmaster-setup").write_text("DAVE THE DIVER PortMaster setup\n")
        (staging / "gamedata").mkdir()
        (staging / "gamedata" / "partial").write_bytes(b"partial")
        result = self.run_install()
        self.assertIn("NoGameAssets", result.stdout)
        self.assertEqual(self.snapshot(self.output), before)
        self.assertFalse(staging.exists())

    def test_completed_replacement_cleans_previous_recipe(self):
        self.prepared(self.output, 10)
        before = self.snapshot(self.output)
        staging = self.root / "gamedata.setup"
        self.prepared(staging / "previous", 1)
        (staging / ".portmaster-setup").write_text("DAVE THE DIVER PortMaster setup\n")
        self.assertEqual(self.run_install().returncode, 0)
        self.assertEqual(self.snapshot(self.output), before)
        self.assertFalse(staging.exists())

    def test_recovery_preserves_both_trees_when_new_output_is_unrecognized(self):
        self.output.mkdir()
        (self.output / "original").write_bytes(b"preserve")
        staging = self.root / "gamedata.setup"
        self.prepared(staging / "previous", 1)
        before = self.snapshot(staging / "previous")
        (staging / ".portmaster-setup").write_text("DAVE THE DIVER PortMaster setup\n")
        result = self.run_install()
        self.assertIn("UnrecognizedSetupDirectory", result.stdout)
        self.assertEqual(self.snapshot(staging / "previous"), before)
        self.assertEqual((self.output / "original").read_bytes(), b"preserve")

    def test_install_recovers_owned_interruption(self):
        staging = self.root / "gamedata.setup"
        (staging / "gamedata").mkdir(parents=True)
        (staging / ".portmaster-setup").write_text("DAVE THE DIVER PortMaster setup\n")
        (staging / "gamedata" / "partial").write_text("interrupted")
        self.write_apk("game.apk", self.payload())
        original = (self.apks / "game.apk").read_bytes()
        result = self.run_install()
        self.assertIn("UnsupportedGameVersion", result.stdout)
        self.assertFalse(staging.exists())
        self.assertFalse(self.output.exists())
        self.assertEqual((self.apks / "game.apk").read_bytes(), original)

    def test_install_preserves_unrecognized_staging(self):
        staging = self.root / "gamedata.setup"
        staging.mkdir()
        note = staging / "original"
        note.write_bytes(b"preserve")
        result = self.run_install()
        self.assertIn("UnrecognizedSetupDirectory", result.stdout)
        self.assertEqual(note.read_bytes(), b"preserve")

    def test_install_preserves_existing_game_and_saves(self):
        self.output.mkdir()
        save = self.output / "save"
        save.write_bytes(b"preserve")
        self.assertIn("PathAlreadyExists", self.run_install().stdout)
        self.assertEqual(save.read_bytes(), b"preserve")

    def test_install_lock_excludes_second_process(self):
        with (self.root / "gamedata.setup.lock").open("w") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            self.assertIn("SetupAlreadyRunning", self.run_install().stdout)
        self.assertFalse((self.root / "gamedata.setup").exists())

    def test_install_rejects_symlink_staging(self):
        outside = self.root / "original"
        outside.mkdir()
        note = outside / ".portmaster-setup"
        note.write_text("DAVE THE DIVER PortMaster setup\n")
        (self.root / "gamedata.setup").symlink_to(outside)
        self.assertNotEqual(self.run_install().returncode, 0)
        self.assertTrue(note.exists())

    def test_install_rejects_symlink_ownership_marker(self):
        staging = self.root / "gamedata.setup"
        staging.mkdir()
        original = self.root / "marker"
        original.write_text("DAVE THE DIVER PortMaster setup\n")
        (staging / ".portmaster-setup").symlink_to(original)
        note = staging / "original"
        note.write_bytes(b"preserve")
        self.assertNotEqual(self.run_install().returncode, 0)
        self.assertEqual(note.read_bytes(), b"preserve")

    def test_launch_check_rejects_partial_preparation(self):
        self.output.mkdir()
        result = subprocess.run([BINARY, "--check", str(self.output)],
                                capture_output=True, text=True, timeout=30)
        self.assertIn("IncompleteSetup", result.stdout)
        (self.output / ".portmaster-prepared").write_text(
            "DAVE THE DIVER Android 1.0.35; asset recipe 1\n")
        result = subprocess.run([BINARY, "--check", str(self.output)],
                                capture_output=True, text=True, timeout=30)
        self.assertIn("IncompleteSetup", result.stdout)
        (self.output / ".portmaster-prepared").write_text(
            "DAVE THE DIVER Android 1.0.35; asset recipe 2\n")
        result = subprocess.run([BINARY, "--check", str(self.output)],
                                capture_output=True, text=True, timeout=30)
        self.assertIn("IncompleteSetup", result.stdout)
        (self.output / ".portmaster-prepared").write_text(
            "DAVE THE DIVER Android 1.0.35; asset recipe 3\n")
        result = subprocess.run([BINARY, "--check", str(self.output)],
                                capture_output=True, text=True, timeout=30)
        self.assertIn("IncompleteSetup", result.stdout)
        (self.output / ".portmaster-prepared").write_text(
            "DAVE THE DIVER Android 1.0.35; asset recipe 4\n")
        result = subprocess.run([BINARY, "--check", str(self.output)],
                                capture_output=True, text=True, timeout=30)
        self.assertIn("IncompleteSetup", result.stdout)
        (self.output / ".portmaster-prepared").write_text(
            "DAVE THE DIVER Android 1.0.35; asset recipe 5\n")
        result = subprocess.run([BINARY, "--check", str(self.output)],
                                capture_output=True, text=True, timeout=30)
        self.assertIn("IncompleteSetup", result.stdout)
        (self.output / ".portmaster-prepared").write_text(
            "DAVE THE DIVER Android 1.0.35; asset recipe 6\n")
        result = subprocess.run([BINARY, "--check", str(self.output)],
                                capture_output=True, text=True, timeout=30)
        self.assertIn("IncompleteSetup", result.stdout)
        (self.output / ".portmaster-prepared").write_text(
            "DAVE THE DIVER Android 1.0.35; asset recipe 7\n")
        result = subprocess.run([BINARY, "--check", str(self.output)],
                                capture_output=True, text=True, timeout=30)
        self.assertIn("IncompleteSetup", result.stdout)
        (self.output / ".portmaster-prepared").write_text(
            "DAVE THE DIVER Android 1.0.35; asset recipe 8\n")
        result = subprocess.run([BINARY, "--check", str(self.output)],
                                capture_output=True, text=True, timeout=30)
        self.assertIn("IncompleteSetup", result.stdout)
        (self.output / ".portmaster-prepared").write_text(
            "DAVE THE DIVER Android 1.0.35; asset recipe 9\n")
        result = subprocess.run([BINARY, "--check", str(self.output)],
                                capture_output=True, text=True, timeout=30)
        self.assertIn("IncompleteSetup", result.stdout)
        (self.output / ".portmaster-prepared").write_text(
            "DAVE THE DIVER Android 1.0.35; asset recipe 10\n")
        result = subprocess.run([BINARY, "--check", str(self.output)],
                                capture_output=True, text=True, timeout=30)
        self.assertIn("MissingAssetPack", result.stdout)

    def test_gamefiles_preserve_input_and_validate_version(self):
        files = self.payload()
        for name, contents in files.items():
            path = self.apks / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(contents)
        result = self.run_setup()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("UnsupportedGameVersion", result.stdout)
        self.assertFalse(self.output.exists())
        for name, contents in files.items():
            self.assertEqual((self.apks / name).read_bytes(), contents)

    def test_gamefiles_reject_symlinks(self):
        assets = self.apks / "assets"
        assets.mkdir()
        outside = self.root / "original"
        outside.write_bytes(b"preserve")
        (assets / "linked").symlink_to(outside)
        result = self.run_setup()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("InvalidAssetPath", result.stdout)
        self.assertFalse(self.output.exists())
        self.assertEqual(outside.read_bytes(), b"preserve")

    def test_gamefiles_reject_duplicate_data_pack(self):
        for name in ("assets/bin/Data/datapack.unity3d",
                     "UnityDataAssetPack/assets/bin/Data/datapack.unity3d"):
            path = self.apks / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b"original")
        result = self.run_setup()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("PathAlreadyExists", result.stdout)
        self.assertFalse(self.output.exists())

    def test_missing_split_removes_partial_output(self):
        self.write_apk("base.apk", {"assets/bin/Data/boot.config": b"test"})
        self.assertNotEqual(self.run_setup().returncode, 0)
        self.assertFalse(self.output.exists())

    def test_duplicate_payload_does_not_overwrite(self):
        self.write_apk("a.apk", self.payload())
        self.write_apk("b.apk", {"assets/bin/Data/boot.config": b"different"})
        self.assertNotEqual(self.run_setup().returncode, 0)
        self.assertFalse(self.output.exists())

    def test_traversal_cannot_escape_output(self):
        self.write_apk("game.apk", self.payload() | {"assets/../../../escaped": b"bad"})
        self.assertNotEqual(self.run_setup().returncode, 0)
        self.assertFalse((self.root / "escaped").exists())

    def test_corrupt_archive_removes_partial_output(self):
        self.write_apk("game.apk", self.payload())
        apk = self.apks / "game.apk"
        data = bytearray(apk.read_bytes())
        with zipfile.ZipFile(apk) as archive:
            offset = archive.infolist()[0].header_offset
        name_len, extra_len = struct.unpack_from("<HH", data, offset + 26)
        data[offset + 30 + name_len + extra_len] ^= 0xFF
        apk.write_bytes(data)
        self.assertNotEqual(self.run_setup().returncode, 0)
        self.assertFalse(self.output.exists())


if __name__ == "__main__":
    unittest.main()
