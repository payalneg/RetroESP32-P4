#!/usr/bin/env bash
# Build PC Engine emulator
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BINS="$ROOT/firmware"
mkdir -p "$BINS"
cd "$ROOT/apps/pce"
[ "$1" = "--clean" ] && idf.py set-target esp32p4
idf.py build
cp build/pce_app.bin "$BINS/pce_app.bin"
echo "pce: OK"
