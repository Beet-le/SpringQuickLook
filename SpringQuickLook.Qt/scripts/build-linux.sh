#!/bin/bash
# Build SpringQuickLook.Qt on Linux (tested on Ubuntu 24.04 + system Qt 6.4 + Ninja).
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="${BUILD_DIR:-$ROOT/build-linux}"
cmake -S "$ROOT" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release "$@"
cmake --build "$BUILD"
