#!/usr/bin/env bash
# Build NES emulator
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BINS="$ROOT/firmware"
mkdir -p "$BINS"
cd "$ROOT/apps/nes"
[ "$1" = "--clean" ] && idf.py set-target esp32p4
idf.py build
cp build/nes_app.bin "$BINS/nes_app.bin"
echo "nes: OK"
