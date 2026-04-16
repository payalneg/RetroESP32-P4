#!/usr/bin/env bash
# Build SMS/GG/COL emulator
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BINS="$ROOT/firmware"
mkdir -p "$BINS"
cd "$ROOT/apps/sms"
[ "$1" = "--clean" ] && idf.py set-target esp32p4
idf.py build
cp build/sms_app.bin "$BINS/sms_app.bin"
echo "sms: OK"
