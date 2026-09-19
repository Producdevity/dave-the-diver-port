#!/bin/sh
set -eu

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
ZIG=${ZIG:-zig}
if [ "$("$ZIG" version)" != "0.14.1" ]; then
    echo "Zig 0.14.1 is required. Set ZIG to its executable." >&2
    exit 1
fi
export ZIG_GLOBAL_CACHE_DIR="${ZIG_GLOBAL_CACHE_DIR:-$ROOT/.zig-cache/global}"
exec "$ZIG" "$@"
