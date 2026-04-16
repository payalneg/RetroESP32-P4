#!/usr/bin/env bash
# Build Atari 800 emulator
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BINS="$ROOT/firmware"
mkdir -p "$BINS"
cd "$ROOT/apps/atari800"
[ "$1" = "--clean" ] && idf.py set-target esp32p4
idf.py build
cp build/atari800_app.bin "$BINS/atari800_app.bin"
echo "atari800: OK"
