#!/usr/bin/env bash
# Build ProSystem (Atari 7800) emulator
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BINS="$ROOT/firmware"
mkdir -p "$BINS"
cd "$ROOT/apps/prosystem"
[ "$1" = "--clean" ] && idf.py set-target esp32p4
idf.py build
cp build/prosystem_app.bin "$BINS/prosystem_app.bin"
echo "prosystem: OK"
