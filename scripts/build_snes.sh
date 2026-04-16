#!/usr/bin/env bash
# Build SNES emulator
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BINS="$ROOT/firmware"
mkdir -p "$BINS"
cd "$ROOT/apps/snes"
[ "$1" = "--clean" ] && idf.py set-target esp32p4
idf.py build
cp build/snes_app.bin "$BINS/snes_app.bin"
echo "snes: OK"
