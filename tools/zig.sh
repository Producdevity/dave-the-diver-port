#!/bin/sh
set -eu

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
export PATH="$ROOT/.tools/bin:$PATH"
if [ -x "$ROOT/.tools/zig-0.14.1/zig" ]; then
    ZIG=${ZIG:-$ROOT/.tools/zig-0.14.1/zig}
else
    ZIG=${ZIG:-zig}
fi
if [ -d "$ROOT/.tools/MacOSX.sdk" ]; then
    export DAVE_MACOS_SDK="$ROOT/.tools/MacOSX.sdk"
fi
if [ "$("$ZIG" version)" != "0.14.1" ]; then
    echo "Zig 0.14.1 is required. Set ZIG to its executable." >&2
    exit 1
fi
export ZIG_GLOBAL_CACHE_DIR="${ZIG_GLOBAL_CACHE_DIR:-$ROOT/.zig-cache/global}"
exec "$ZIG" "$@"
