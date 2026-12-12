#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE="${RETRO68_IMAGE:-ghcr.io/autc04/retro68:latest}"

docker run --platform linux/amd64 --rm \
  -v "$ROOT_DIR":/src -w /src \
  "$IMAGE" bash -c '
    export PATH=/Retro68-build/toolchain/bin:$PATH
    cmake -B build -DCMAKE_TOOLCHAIN_FILE=/Retro68-build/toolchain/m68k-apple-macos/cmake/retro68.toolchain.cmake
    cmake --build build
  '

python3 "$ROOT_DIR/scripts/set_bundle_bit.py" "$ROOT_DIR/build"

ls -lh "$ROOT_DIR/build/ScimitarHarness.bin" "$ROOT_DIR/build/ScimitarHarness.dsk"
