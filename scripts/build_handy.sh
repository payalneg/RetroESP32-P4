#!/usr/bin/env bash
# Build Handy (Atari Lynx) emulator
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BINS="$ROOT/firmware"
mkdir -p "$BINS"
cd "$ROOT/apps/handy"
[ "$1" = "--clean" ] && idf.py set-target esp32p4
idf.py build
cp build/handy_app.bin "$BINS/handy_app.bin"
echo "handy: OK"
