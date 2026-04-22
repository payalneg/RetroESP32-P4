#!/usr/bin/env bash
# generate_merged_bin.sh — Combine all firmware binaries into a single flashable image
#
# Output: RetroESP32_P4_v1.bin (flash at address 0x0)
#
# Usage: ./generate_merged_bin.sh
set -e

ROOT="$(cd "$(dirname "$0")" && pwd)"
BINS="$ROOT/firmware"
OUT="$ROOT/RetroESP32_P4_v1.bin"

# Flash map (must match partitions_ota.csv)
OFFSETS=(0x2000 0x8000 0xD000 0x10000 0x190000 0x300000 0x3A0000 0x440000 0x590000 0x650000 0x790000 0x830000 0x8D0000 0x980000 0xB00000 0xBF0000)
FILES=(bootloader.bin partition-table.bin ota_data_initial.bin launcher.bin c6_fw.bin nes_app.bin gb_app.bin sms_app.bin spectrum_app.bin stella_app.bin prosystem_app.bin handy_app.bin pce_app.bin atari800_app.bin snes_app.bin genesis_app.bin)
DESCS=("Bootloader" "Partition Table" "OTA Data" "Launcher (factory)" "C6 WiFi firmware" "NES (ota_0)" "GB/GBC (ota_1)" "SMS/GG/COL (ota_2)" "ZX Spectrum (ota_3)" "Stella (ota_4)" "ProSystem (ota_5)" "Handy (ota_6)" "PC Engine (ota_7)" "Atari 800 (ota_8)" "SNES (ota_10)" "Genesis (ota_11)")

echo ""
echo "=== RetroESP32-P4 Merged Binary Generator ==="
echo "Output: $OUT"
echo ""

MERGE_ARGS=(--chip esp32p4 merge_bin --output "$OUT" --flash_mode dio --flash_size 16MB --flash_freq 80m --force)
# --force relaxes esptool's chip-id validation so that c6_fw.bin (an
# ESP32-C6 image stored in a data partition) can be merged into the
# ESP32-P4 output image.
MISSING=0

for i in "${!OFFSETS[@]}"; do
    bin_path="$BINS/${FILES[$i]}"
    if [ -f "$bin_path" ]; then
        size_kb=$(( $(wc -c < "$bin_path") / 1024 ))
        printf "  %-10s %-25s (%dKB)  %s\n" "${OFFSETS[$i]}" "${FILES[$i]}" "$size_kb" "${DESCS[$i]}"
        MERGE_ARGS+=("${OFFSETS[$i]}" "$bin_path")
    else
        echo "  MISSING: ${FILES[$i]} - ${DESCS[$i]}"
        MISSING=$((MISSING + 1))
    fi
done

if [ "$MISSING" -gt 0 ]; then
    echo ""
    echo "WARNING: $MISSING missing binaries skipped"
fi

echo ""
echo "Running merge_bin..."
python -m esptool "${MERGE_ARGS[@]}"

size_mb=$(awk "BEGIN {printf \"%.2f\", $(wc -c < "$OUT") / 1024 / 1024}")
echo ""
echo "=== SUCCESS ==="
echo "Output : $OUT"
echo "Size   : ${size_mb} MB"
echo "Flash  : address 0x00000000"
echo ""
echo "To flash:"
echo "  python -m esptool --chip esp32p4 -p /dev/cu.usbserial* -b 460800 write_flash 0x0 $OUT"
