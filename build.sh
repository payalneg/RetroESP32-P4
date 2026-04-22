#!/usr/bin/env bash
# build.sh — Incremental build for launcher and/or emulator apps
#
# Usage:
#   ./build.sh                  # build everything (incremental)
#   ./build.sh launcher         # build only launcher
#   ./build.sh nes snes         # build only nes and snes
#   ./build.sh --clean nes      # full rebuild of nes (set-target + build)
#   ./build.sh --flash          # build everything + flash
#   ./build.sh --flash nes      # build nes + flash all
set -e

ROOT="$(cd "$(dirname "$0")" && pwd)"
BINS="$ROOT/firmware"
mkdir -p "$BINS"

# Verify idf.py is available
if ! command -v idf.py &>/dev/null; then
    echo "ERROR: idf.py not found. Run 'get_idf' or 'source \$IDF_PATH/export.sh' first."
    exit 1
fi

# Parse flags
CLEAN=false
FLASH=false
TARGETS=()
for arg in "$@"; do
    case "$arg" in
        --clean) CLEAN=true ;;
        --flash) FLASH=true ;;
        *) TARGETS+=("$arg") ;;
    esac
done

# If no targets specified, build everything
if [ ${#TARGETS[@]} -eq 0 ]; then
    TARGETS=(launcher nes gb sms spectrum stella prosystem handy pce atari800 snes genesis)
fi

# Map app name -> output binary name
bin_name() {
    case "$1" in
        launcher) echo "launcher.bin" ;;
        *) echo "${1}_app.bin" ;;
    esac
}

FAILED=()
for target in "${TARGETS[@]}"; do
    echo ""
    echo "=== Building $target ==="

    if [ "$target" = "launcher" ]; then
        cd "$ROOT/launcher"
    else
        cd "$ROOT/apps/$target"
    fi

    if $CLEAN; then
        idf.py set-target esp32p4
    fi

    if idf.py build 2>&1 | tail -5; then
        bin=$(bin_name "$target")
        cp "build/$bin" "$BINS/$bin"

        # Copy boot files + C6 WiFi slave firmware from launcher
        if [ "$target" = "launcher" ]; then
            cp build/bootloader/bootloader.bin "$BINS/bootloader.bin"
            cp build/partition_table/partition-table.bin "$BINS/partition-table.bin"
            cp build/ota_data_initial.bin "$BINS/ota_data_initial.bin"
            cp "$ROOT/launcher/main/c6_slave/network_adapter_esp32c6.bin" "$BINS/c6_fw.bin"
        fi

        echo "$target: OK"
    else
        echo "$target: FAILED"
        FAILED+=("$target")
    fi
done

echo ""
if [ ${#FAILED[@]} -gt 0 ]; then
    echo "=== FAILED: ${FAILED[*]} ==="
    exit 1
fi

echo "=== Build complete ==="

if $FLASH; then
    echo ""
    cd "$ROOT"
    ./flash_all.sh
fi
