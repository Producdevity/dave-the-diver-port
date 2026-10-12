#!/usr/bin/env python3
import hashlib
import json
from pathlib import Path
import platform
import shutil
import subprocess
import tempfile
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
TOOLS = ROOT / ".tools"
ZIG_VERSION = "0.14.1"
DEPENDENCIES = (
    ("sdl2", "https://codeload.github.com/libsdl-org/SDL/tar.gz/98d1f3a45aae568ccd6ed5fec179330f47d4d356",
     "be55f7015a5599faa869b20078de83df7e83c35585ee1c3ee203a0e58eefebbd", "include"),
    ("egl", "https://codeload.github.com/KhronosGroup/EGL-Registry/tar.gz/db3425b8246136faccb5e2782b5694960bd6edf1",
     "3d6b42b23da8030f5b29ade07d7384c5f885e713f17f04650f6cd4b8329b88e8", "api"),
    ("gles", "https://codeload.github.com/KhronosGroup/OpenGL-Registry/tar.gz/6af574a14089ccfee87efe230ebcdd8742859813",
     "fa80b86e5c2d91c3088b67a128d4070f2520dac6bb823f0538f4870ec9e50942", "api/GLES3"),
    ("ffmpeg", "https://ffmpeg.org/releases/ffmpeg-4.4.4.tar.xz",
     "e80b380d595c809060f66f96a5d849511ef4a76a26b76eacf5778b94c3570309", None),
)


def download(url, digest):
    path = TOOLS / "downloads" / digest
    path.parent.mkdir(exist_ok=True)
    if not path.exists():
        print(f"Downloading {url}", flush=True)
        partial = path.with_suffix(".part")
        with urllib.request.urlopen(url, timeout=60) as source, partial.open("wb") as dest:
            shutil.copyfileobj(source, dest, 1024 * 1024)
        partial.rename(path)
    with path.open("rb") as source:
        actual = hashlib.sha256()
        for block in iter(lambda: source.read(1024 * 1024), b""):
            actual.update(block)
    if actual.hexdigest() != digest:
        path.unlink()
        raise RuntimeError(f"Checksum mismatch: {url}")
    return path


def unpack(archive, destination):
    subprocess.run(["tar", "-xf", str(archive), "--strip-components=1", "-C", str(destination)], check=True)


def compiler():
    destination = TOOLS / f"zig-{ZIG_VERSION}"
    executable = destination / "zig"
    if not executable.exists():
        machines = {"arm64": "aarch64", "aarch64": "aarch64", "x86_64": "x86_64"}
        systems = {"Darwin": "macos", "Linux": "linux"}
        target = f"{machines[platform.machine()]}-{systems[platform.system()]}"
        with urllib.request.urlopen("https://ziglang.org/download/index.json", timeout=30) as source:
            release = json.load(source)[ZIG_VERSION][target]
        archive = download(release["tarball"], release["shasum"])
        with tempfile.TemporaryDirectory(dir=TOOLS) as temporary:
            unpack(archive, Path(temporary))
            Path(temporary).rename(destination)
    return executable


def macos_sdk():
    if platform.system() != "Darwin" or platform.machine() != "arm64":
        return
    sdk = Path(subprocess.check_output(["/usr/bin/xcrun", "--sdk", "macosx", "--show-sdk-path"], text=True).strip())
    if "arm64e-macos" not in (sdk / "usr/lib/libSystem.tbd").read_text():
        return
    destination = TOOLS / "MacOSX.sdk"
    if not destination.exists():
        with tempfile.TemporaryDirectory(dir=TOOLS) as temporary:
            stage = Path(temporary)
            (stage / "usr/lib").mkdir(parents=True)
            # Zig 0.14.1 cannot select the arm64e-only targets in recent macOS SDK stubs.
            for source in (sdk / "usr/lib").rglob("*.tbd"):
                target = stage / "usr/lib" / source.relative_to(sdk / "usr/lib")
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_text(source.read_text().replace("arm64e-macos", "arm64-macos"))
            for relative in ("usr/include", "System"):
                (stage / relative).symlink_to(sdk / relative, target_is_directory=True)
            stage.rename(destination)
    # Recent SDKs request math constants from a float.h protocol absent in Zig 0.14.1.
    include = destination / "usr/include"
    if include.is_symlink():
        original = include.resolve()
        include.unlink()
        include.mkdir()
        for header in original.iterdir():
            if header.name != "math.h":
                (include / header.name).symlink_to(header, target_is_directory=header.is_dir())
    math_header = include / "math.h"
    if math_header.is_symlink():
        math_header.unlink()
    math_header.write_text(
        '#include "' + str(sdk / "usr/include/math.h") + '"\n'
        '#ifndef INFINITY\n#define INFINITY __builtin_huge_valf()\n#endif\n'
        '#ifndef NAN\n#define NAN __builtin_nanf("0x7fc00000")\n#endif\n'
    )
    shim = TOOLS / "bin/xcrun"
    shim.parent.mkdir(exist_ok=True)
    shim.write_text('#!/bin/sh\ncase " $* " in *" --show-sdk-path "*)\n'
                    '    if [ -n "${DAVE_MACOS_SDK:-}" ]; then printf "%s\\n" "$DAVE_MACOS_SDK"; exit 0; fi ;;\n'
                    'esac\nexec /usr/bin/xcrun "$@"\n')
    shim.chmod(0o755)


def headers(zig):
    deps = TOOLS / "deps"
    deps.mkdir(exist_ok=True)
    for name, url, digest, selected in DEPENDENCIES:
        destination = deps / name
        if destination.exists():
            continue
        archive = download(url, digest)
        with tempfile.TemporaryDirectory(dir=TOOLS) as temporary:
            stage = Path(temporary)
            unpack(archive, stage)
            if name == "ffmpeg":
                subprocess.run([str(stage / "configure"), "--disable-all", "--disable-autodetect",
                                "--disable-x86asm", "--enable-cross-compile", "--arch=aarch64", "--target-os=linux",
                                f"--cc={zig} cc -target aarch64-linux-gnu"], cwd=stage, check=True,
                               stdout=subprocess.DEVNULL)
                stage.rename(destination)
            else:
                source = stage / selected
                prepared = stage / "headers"
                prepared.mkdir()
                shutil.copytree(source, prepared / ("GLES3" if name == "gles" else selected))
                prepared.rename(destination)
    graphics = deps / "khronos"
    graphics.mkdir(exist_ok=True)
    for source in (deps / "egl/api/EGL", deps / "egl/api/KHR", deps / "gles/GLES3"):
        shutil.copytree(source, graphics / source.name, dirs_exist_ok=True)


def main():
    TOOLS.mkdir(exist_ok=True)
    zig = compiler()
    macos_sdk()
    headers(zig)
    print("Build dependencies ready. Run tools/zig.sh build package -Doptimize=ReleaseSafe.")


if __name__ == "__main__":
    main()
