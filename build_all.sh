#!/usr/bin/env bash
# build_all.sh — Build the launcher and all emulator apps (macOS/Linux)
# Usage: ./build_all.sh
# Requires: source ESP-IDF export.sh first (or use 'get_idf' alias)
set -e

ROOT="$(cd "$(dirname "$0")" && pwd)"
BINS="$ROOT/firmware"
mkdir -p "$BINS"

# Verify idf.py is available
if ! command -v idf.py &>/dev/null; then
    echo "ERROR: idf.py not found. Run 'get_idf' or 'source \$IDF_PATH/export.sh' first."
    exit 1
fi

# ── Build Launcher ──────────────────────────────────────────────
echo ""
echo "=== Building Launcher ==="
cd "$ROOT/launcher"
idf.py set-target esp32p4
idf.py build
cp build/launcher.bin           "$BINS/launcher.bin"
cp build/bootloader/bootloader.bin "$BINS/bootloader.bin"
cp build/partition_table/partition-table.bin "$BINS/partition-table.bin"
cp build/ota_data_initial.bin   "$BINS/ota_data_initial.bin"
cp "$ROOT/launcher/main/c6_slave/network_adapter_esp32c6.bin" "$BINS/c6_fw.bin"
echo "Launcher: OK"

# ── Build Emulator Apps ────────────────────────────────────────
declare -a APP_NAMES=(nes gb sms spectrum stella prosystem handy pce atari800 snes genesis)
declare -a APP_BINS=(nes_app.bin gb_app.bin sms_app.bin spectrum_app.bin stella_app.bin prosystem_app.bin handy_app.bin pce_app.bin atari800_app.bin snes_app.bin genesis_app.bin)

for i in "${!APP_NAMES[@]}"; do
    name="${APP_NAMES[$i]}"
    bin="${APP_BINS[$i]}"
    echo ""
    echo "=== Building $name ==="
    cd "$ROOT/apps/$name"
    idf.py set-target esp32p4
    idf.py build
    cp "build/$bin" "$BINS/$bin"
    echo "$name: OK"
done

# ── Generate merged binary ─────────────────────────────────────
echo ""
echo "=== Generating merged binary ==="
cd "$ROOT"
bash "$ROOT/generate_merged_bin.sh"

echo ""
echo "=== All builds complete! ==="
echo "Binaries in: $BINS"
ls -lh "$BINS"/*.bin
