#!/usr/bin/env bash
# Build launcher
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BINS="$ROOT/firmware"
mkdir -p "$BINS"
cd "$ROOT/launcher"
[ "$1" = "--clean" ] && idf.py set-target esp32p4
idf.py build
cp build/launcher.bin "$BINS/launcher.bin"
cp build/bootloader/bootloader.bin "$BINS/bootloader.bin"
cp build/partition_table/partition-table.bin "$BINS/partition-table.bin"
cp build/ota_data_initial.bin "$BINS/ota_data_initial.bin"
echo "launcher: OK"
