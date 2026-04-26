#!/usr/bin/env bash
# Flash PC Engine emulator (ota_7 @ 0x8D0000)
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BINS="$ROOT/firmware"
PORT="${1:-$(ls /dev/cu.usbserial* /dev/cu.usbmodem* 2>/dev/null | head -1)}"
[ -z "$PORT" ] && { echo "ERROR: No port found. Usage: $0 [PORT]"; exit 1; }
echo "Flashing pce to $PORT"
python -m esptool --chip esp32p4 -p "$PORT" -b 460800 \
    --before default_reset --after hard_reset write_flash \
    --flash_mode dio --flash_size 16MB --flash_freq 80m \
    0x8D0000 "$BINS/pce_app.bin"
echo "pce: FLASHED"
