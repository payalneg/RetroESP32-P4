#!/usr/bin/env bash
# Build ZX Spectrum emulator
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BINS="$ROOT/firmware"
mkdir -p "$BINS"
cd "$ROOT/apps/spectrum"
[ "$1" = "--clean" ] && idf.py set-target esp32p4
idf.py build
cp build/spectrum_app.bin "$BINS/spectrum_app.bin"
echo "spectrum: OK"
