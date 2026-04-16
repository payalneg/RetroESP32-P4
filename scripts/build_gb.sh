#!/usr/bin/env bash
# Build GB/GBC emulator
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BINS="$ROOT/firmware"
mkdir -p "$BINS"
cd "$ROOT/apps/gb"
[ "$1" = "--clean" ] && idf.py set-target esp32p4
idf.py build
cp build/gb_app.bin "$BINS/gb_app.bin"
echo "gb: OK"
