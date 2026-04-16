#!/usr/bin/env bash
# Flash launcher (factory) + bootloader + partition table + OTA data
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BINS="$ROOT/firmware"
PORT="${1:-$(ls /dev/cu.usbserial* /dev/cu.usbmodem* 2>/dev/null | head -1)}"
[ -z "$PORT" ] && { echo "ERROR: No port found. Usage: $0 [PORT]"; exit 1; }
echo "Flashing launcher to $PORT"
python -m esptool --chip esp32p4 -p "$PORT" -b 460800 \
    --before default_reset --after hard_reset write_flash \
    --flash_mode dio --flash_size 16MB --flash_freq 80m \
    0x2000   "$BINS/bootloader.bin" \
    0x8000   "$BINS/partition-table.bin" \
    0xD000   "$BINS/ota_data_initial.bin" \
    0x10000  "$BINS/launcher.bin"
echo "launcher: FLASHED"
