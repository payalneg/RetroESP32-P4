#!/usr/bin/env bash
# flash_all.sh — Flash all binaries to ESP32-P4
#
# Usage: ./flash_all.sh [PORT]
#   PORT defaults to first /dev/cu.usbserial* or /dev/cu.usbmodem* found
#
# Requires: source ESP-IDF export.sh first (or use 'get_idf' alias)
set -e

ROOT="$(cd "$(dirname "$0")" && pwd)"
BINS="$ROOT/firmware"

# Auto-detect port or use argument
if [ -n "$1" ]; then
    PORT="$1"
else
    PORT=$(ls /dev/cu.usbserial* /dev/cu.usbmodem* 2>/dev/null | head -1 || true)
    if [ -z "$PORT" ]; then
        echo "ERROR: No USB serial port found. Connect the device or pass port as argument."
        echo "Usage: $0 /dev/cu.usbserial-XXXX"
        exit 1
    fi
fi

echo "Using port: $PORT"

# Verify esptool is available
if ! python -m esptool version &>/dev/null; then
    echo "ERROR: esptool not found. Run 'get_idf' or 'source \$IDF_PATH/export.sh' first."
    exit 1
fi

# Flash map (must match partitions_ota.csv)
OFFSETS=(0x2000 0x8000 0xD000 0x10000 0x190000 0x300000 0x3A0000 0x440000 0x590000 0x650000 0x790000 0x830000 0x8D0000 0x980000 0xB00000 0xBF0000)
FILES=(bootloader.bin partition-table.bin ota_data_initial.bin launcher.bin c6_fw.bin nes_app.bin gb_app.bin sms_app.bin spectrum_app.bin stella_app.bin prosystem_app.bin handy_app.bin pce_app.bin atari800_app.bin snes_app.bin genesis_app.bin)
DESCS=("Bootloader" "Partition Table" "OTA Data" "Launcher (factory)" "C6 WiFi firmware" "NES (ota_0)" "GB/GBC (ota_1)" "SMS/GG/COL (ota_2)" "ZX Spectrum (ota_3)" "Stella (ota_4)" "ProSystem (ota_5)" "Handy (ota_6)" "PC Engine (ota_7)" "Atari 800 (ota_8)" "SNES (ota_10)" "Genesis (ota_11)")

FLASH_ARGS=(
    --chip esp32p4
    -p "$PORT"
    -b 460800
    --before default_reset
    --after hard_reset
    write_flash
    --flash_mode dio
    --flash_size 16MB
    --flash_freq 80m
    --force
)
# --force disables esptool's per-file chip-id check so that the C6 slave
# firmware (c6_fw.bin) can be written into its data partition on the P4.

MISSING=0
echo ""
for i in "${!OFFSETS[@]}"; do
    bin_path="$BINS/${FILES[$i]}"
    if [ -f "$bin_path" ]; then
        size_kb=$(( $(wc -c < "$bin_path") / 1024 ))
        printf "  %-25s %-25s (%4dKB) @ %s\n" "${DESCS[$i]}" "${FILES[$i]}" "$size_kb" "${OFFSETS[$i]}"
        FLASH_ARGS+=("${OFFSETS[$i]}" "$bin_path")
    else
        echo "  MISSING: ${FILES[$i]} — ${DESCS[$i]} — skipping"
        MISSING=$((MISSING + 1))
    fi
done

if [ "$MISSING" -gt 0 ]; then
    echo ""
    echo "WARNING: $MISSING missing binaries skipped"
fi

echo ""
echo "=== Flashing to $PORT ==="
python -m esptool "${FLASH_ARGS[@]}"

echo ""
echo "=== Flash complete! ==="
