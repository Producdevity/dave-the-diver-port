#!/usr/bin/env python3
import argparse
import hashlib
import pathlib
import re
import shutil
import subprocess
import tempfile


PACKAGE = "com.mintrocket.drmobile"


def adb(serial, *arguments):
    return subprocess.check_output(
        ["adb", "-s", serial, *arguments], text=True, timeout=600
    ).strip()


def apk_paths(serial):
    lines = adb(serial, "shell", "pm", "path", PACKAGE).splitlines()
    if not lines or any(not line.startswith("package:") for line in lines):
        raise RuntimeError("DAVE THE DIVER is not installed or its APKs are unavailable")
    paths = sorted(line.removeprefix("package:") for line in lines)
    if any(not re.fullmatch(r"/data/app/[A-Za-z0-9_./=+~-]+\.apk", path) for path in paths):
        raise RuntimeError("Unexpected installed APK path")
    names = [pathlib.PurePosixPath(path).name for path in paths]
    if "base.apk" not in names or len(set(names)) != len(names):
        raise RuntimeError("Incomplete or duplicate installed APK set")
    return paths


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def pull(serial, destination):
    paths = apk_paths(serial)
    destination = pathlib.Path(destination).absolute()
    if destination.exists() or destination.is_symlink():
        raise RuntimeError(f"Output already exists: {destination}")
    destination.parent.mkdir(parents=True, exist_ok=True)
    staging = pathlib.Path(tempfile.mkdtemp(prefix=f".{destination.name}-", dir=destination.parent))
    try:
        for remote in paths:
            name = pathlib.PurePosixPath(remote).name
            checksum = adb(serial, "shell", "sha256sum", remote).split()
            if len(checksum) != 2 or not re.fullmatch(r"[0-9a-f]{64}", checksum[0]) or checksum[1] != remote:
                raise RuntimeError(f"Cannot verify {name} on the phone")
            expected = checksum[0]
            print(f"Pulling {name}", flush=True)
            adb(serial, "pull", remote, str(staging / name))
            if digest(staging / name) != expected:
                raise RuntimeError(f"Checksum mismatch: {name}")
        if apk_paths(serial) != paths:
            raise RuntimeError("The installed game changed during extraction; retry")
        staging.rename(destination)
    finally:
        if staging.exists():
            shutil.rmtree(staging)
    print(f"Verified {len(paths)} APKs in {destination}")
    print("Copy all APKs to davethediver/apk on the handheld, then launch the port.")


def main():
    parser = argparse.ArgumentParser(description="Copy the installed DAVE THE DIVER APK set from one Android phone.")
    parser.add_argument("serial", help="phone serial shown by adb devices -l")
    parser.add_argument("output", nargs="?", default="dave-apk", help="new output directory (default: dave-apk)")
    args = parser.parse_args()
    if not args.serial or args.serial.startswith("-") or any(c.isspace() for c in args.serial):
        parser.error("invalid device serial")
    try:
        pull(args.serial, args.output)
    except (RuntimeError, OSError, subprocess.SubprocessError) as error:
        parser.exit(1, f"APK extraction failed: {error}\n")


if __name__ == "__main__":
    main()
