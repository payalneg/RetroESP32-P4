#!/usr/bin/env bash
# Build Genesis/Mega Drive emulator
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BINS="$ROOT/firmware"
mkdir -p "$BINS"
cd "$ROOT/apps/genesis"
[ "$1" = "--clean" ] && idf.py set-target esp32p4
idf.py build
cp build/genesis_app.bin "$BINS/genesis_app.bin"
echo "genesis: OK"
