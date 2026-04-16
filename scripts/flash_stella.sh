#!/usr/bin/env bash
# Flash Stella / Atari 2600 emulator (ota_4 @ 0x410000)
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BINS="$ROOT/firmware"
PORT="${1:-$(ls /dev/cu.usbserial* /dev/cu.usbmodem* 2>/dev/null | head -1)}"
[ -z "$PORT" ] && { echo "ERROR: No port found. Usage: $0 [PORT]"; exit 1; }
echo "Flashing stella to $PORT"
python -m esptool --chip esp32p4 -p "$PORT" -b 460800 \
    --before default_reset --after hard_reset write_flash \
    --flash_mode dio --flash_size 16MB --flash_freq 80m \
    0x410000 "$BINS/stella_app.bin"
echo "stella: FLASHED"
