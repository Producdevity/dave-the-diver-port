import pathlib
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
            "assets/bin/Data/datapack.unity3d": b"test",
            "assets/bin/Data/Managed/Metadata/global-metadata.dat": b"test",
            "assets/aa/settings.json": b"{}",
            "assets/other.xml": b"<test/>",
        }
        files.update({f"lib/arm64-v8a/{name}.so": header for name in ("libmain", "libunity", "libil2cpp")})
        return files

    def test_complete_set_and_input_preservation(self):
        files = self.payload()
        self.write_apk("game.apk", files | {"classes.dex": b"unused"})
        before = (self.apks / "game.apk").read_bytes()
        result = self.run_setup()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for path, data in files.items():
            if path == "assets/bin/Data/datapack.unity3d":
                path = "UnityDataAssetPack/" + path
            self.assertEqual((self.output / path).read_bytes(), data)
        self.assertFalse((self.output / "assets/bin/Data/datapack.unity3d").exists())
        self.assertFalse((self.output / "classes.dex").exists())
        self.assertEqual((self.apks / "game.apk").read_bytes(), before)

    def test_existing_output_is_untouched(self):
        self.output.mkdir()
        save = self.output / "save"
        save.write_text("preserve")
        self.assertNotEqual(self.run_setup().returncode, 0)
        self.assertEqual(save.read_text(), "preserve")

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
        self.assertEqual(self.run_setup().returncode, 0)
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
