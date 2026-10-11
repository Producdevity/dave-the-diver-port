#!/bin/sh
set -eu
umask 022

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
OUTPUT=${1:-$ROOT/zig-out/davethediver.zip}
PORTMASTER_NEW=${PORTMASTER_NEW:?set PORTMASTER_NEW to a current PortMaster-New checkout}
SOURCE="$ROOT/packaging/portmaster/davethediver"
for path in "$ROOT/zig-out/bin/dave.aarch64" "$ROOT/zig-out/bin/dave-setup" "$ROOT/zig-out/bin/jni-library.so" \
    "$SOURCE/screenshot.png" "$SOURCE/cover.png" "$PORTMASTER_NEW/tools/build_release.py"; do
    [ -f "$path" ] || { echo "Missing package input: $path" >&2; exit 1; }
done
case "$OUTPUT" in /*) ;; *) OUTPUT="$ROOT/$OUTPUT" ;; esac

stage=$(mktemp -d "${TMPDIR:-/tmp}/davethediver-port.XXXXXX")
trap 'rm -rf "$stage"' EXIT
trap 'exit 1' HUP INT TERM
mkdir -p "$stage/ports" "$stage/releases" "$(dirname -- "$OUTPUT")"
cp -R "$PORTMASTER_NEW/tools" "$stage/tools"
cp "$PORTMASTER_NEW/SOURCE_SETUP.txt" "$stage/SOURCE_SETUP.txt"
cp -R "$SOURCE" "$stage/ports/davethediver"
payload="$stage/ports/davethediver/davethediver"
mkdir -p "$payload/licenses"
cp "$ROOT/LICENSE" "$payload/licenses/LICENSE.Port.txt"
cp "$ROOT/third_party/libjnivm/LICENSE" "$payload/licenses/LICENSE.libjnivm.txt"
cp "$ROOT/third_party/libjnivm/LICENSE.jni.txt" "$payload/licenses/LICENSE.JNI.txt"
cp "$ROOT/third_party/tinyxml2/LICENSE.txt" "$payload/licenses/LICENSE.TinyXML2.txt"
cp "$ROOT/third_party/lz4/LICENSE" "$payload/licenses/LICENSE.LZ4.txt"
cp "$ROOT/third_party/zstd/LICENSE" "$payload/licenses/LICENSE.Zstandard.txt"
cp "$ROOT/third_party/astcenc/LICENSE.txt" "$payload/licenses/LICENSE.astcenc.txt"
cp "$ROOT/third_party/llvm/LICENSE.libcxx.txt" "$payload/licenses/LICENSE.libcxx.txt"
cp "$ROOT/third_party/llvm/LICENSE.libcxxabi.txt" "$payload/licenses/LICENSE.libcxxabi.txt"
cp "$ROOT/third_party/khronos/LICENSE.txt" "$payload/licenses/LICENSE.Khronos.txt"
cp "$ROOT/zig-out/bin/dave.aarch64" "$ROOT/zig-out/bin/dave-setup" "$ROOT/zig-out/bin/jni-library.so" "$payload/"
find "$stage/ports" -type f -exec chmod 644 {} +
: > "$stage/.github_check"
(
    cd "$stage"
    python3 tools/build_release.py --do-check
    python3 tools/build_gameinfo.py
    python3 tools/build_release.py --quick-build davethediver
)
mv "$stage/releases/davethediver.zip" "$OUTPUT"
printf 'Packaged: %s\n' "$OUTPUT"
