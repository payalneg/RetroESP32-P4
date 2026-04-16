#!/usr/bin/env bash
# Build Stella (Atari 2600) emulator
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BINS="$ROOT/firmware"
mkdir -p "$BINS"
cd "$ROOT/apps/stella"
[ "$1" = "--clean" ] && idf.py set-target esp32p4
idf.py build
cp build/stella_app.bin "$BINS/stella_app.bin"
echo "stella: OK"
