#!/usr/bin/env bash
# Build Duke Nukem 3D as a PSRAM .papp for RetroESP32-P4.
# Port of build_duke3d_papp.ps1 for macOS / Linux.
#
# Usage:
#   . $IDF_PATH/export.sh
#   ./tools/build_duke3d_papp.sh [--clean]

set -euo pipefail

CLEAN=0
for arg in "$@"; do
    case "$arg" in
        --clean) CLEAN=1 ;;
        *) echo "Unknown arg: $arg" >&2; exit 2 ;;
    esac
done

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
BUILD="$ROOT/build_papp/duke3d"
OUT="$ROOT/firmware/duke3d.papp"

CC="riscv32-esp-elf-gcc"
OBJCOPY="riscv32-esp-elf-objcopy"
NM="riscv32-esp-elf-nm"

for tool in "$CC" "$OBJCOPY" "$NM"; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "ERROR: $tool not on PATH. Source ESP-IDF export.sh first." >&2
        exit 1
    fi
done

ARCH_FLAGS=(
    -march=rv32imafc_zicsr_zifencei
    -mabi=ilp32f
    -mcmodel=medany
)

CFLAGS=(
    -DPAPP_APP_SIDE=1
    -DIRAM_ATTR=
    -DEXT_RAM_ATTR=
    -DPLATFORM_SUPPORTS_SDL=1
    -DPLATFORM_ESP32=1
    -DSTUB_NETWORKING=1
    -Os
    -fcommon
    -ffunction-sections
    -fdata-sections
    -Wall
    -Wno-format
    -Wno-unused-variable
    -Wno-unused-function
    -Wno-maybe-uninitialized
    -Wno-implicit-function-declaration
    -Wno-pointer-sign
    -Wno-int-conversion
    -Wno-incompatible-pointer-types
    -Wno-dangling-pointer
    -Wno-array-bounds
    -Wno-address
    -Wno-restrict
    -Wno-builtin-declaration-mismatch
    -Wno-char-subscripts
    -Wno-sign-compare
    -Wno-parentheses
    -Wno-missing-braces
    -Wno-return-type
    -Wno-stringop-overflow
    -Wno-stringop-truncation
)

DUKE3D_DIR="$ROOT/components/duke3d"
PAPP_DIR="$ROOT/apps/psram_duke3d"

INCLUDES=(
    "-I$PAPP_DIR/compat"
    "-I$ROOT/components/psram_app_loader/include"
    "-I$DUKE3D_DIR/Engine"
    "-I$DUKE3D_DIR/Game"
    "-I$DUKE3D_DIR/audiolib"
)

LD_SCRIPT="$ROOT/tools/psram_app.ld"
WRAP_FLAGS=(
    -Wl,--wrap=malloc
    -Wl,--wrap=free
    -Wl,--wrap=calloc
    -Wl,--wrap=realloc
    -Wl,--wrap=_malloc_r
    -Wl,--wrap=_free_r
    -Wl,--wrap=_calloc_r
    -Wl,--wrap=_realloc_r
    -Wl,--wrap=__retarget_lock_init
    -Wl,--wrap=__retarget_lock_init_recursive
    -Wl,--wrap=__retarget_lock_close
    -Wl,--wrap=__retarget_lock_close_recursive
    -Wl,--wrap=__retarget_lock_acquire
    -Wl,--wrap=__retarget_lock_try_acquire
    -Wl,--wrap=__retarget_lock_acquire_recursive
    -Wl,--wrap=__retarget_lock_try_acquire_recursive
    -Wl,--wrap=__retarget_lock_release
    -Wl,--wrap=__retarget_lock_release_recursive
)
LDFLAGS=(
    -nostartfiles
    -nodefaultlibs
    "-T$LD_SCRIPT"
    -Wl,--gc-sections
    -Wl,--entry=app_entry
    -Wl,--no-relax
    -Wl,--allow-multiple-definition
    "${WRAP_FLAGS[@]}"
    -lc -lgcc -lm
)

ENGINE_SRCS=(
    cache.c display.c draw.c dummy_multi.c
    engine.c filesystem.c fixedPoint_math.c
    tiles.c
)

GAME_SRCS=(
    actors.c animlib.c config.c console.c
    control.c cvar_defs.c cvars.c
    game.c gamedef.c global.c keyboard.c
    menues.c player.c premap.c rts.c
    scriplib.c sector.c sounds.c
    dummy_audiolib.c
)

AUDIO_SRCS=(
    fx_man.c dsl.c ll_man.c multivoc.c
    mv_mix.c mvreverb.c nodpmi.c pitch.c
    user.c nomusic.c
)

PAPP_SRCS=(
    papp_main.c
    papp_syscalls.c
    papp_sdl_video.c
    papp_sdl_audio.c
    papp_sdl_event.c
    papp_sdl_system.c
    papp_overlay.c
)

if [[ $CLEAN -eq 1 && -d "$BUILD" ]]; then
    rm -rf "$BUILD"
fi
mkdir -p "$BUILD" "$(dirname "$OUT")"

ALL_OBJS=()
errors=0

compile_one() {
    local src="$1" srcdir="$2" prefix="$3"
    local obj="$BUILD/${prefix}${src%.c}.o"
    local srcpath="$srcdir/$src"
    if ! "$CC" "${ARCH_FLAGS[@]}" "${CFLAGS[@]}" "${INCLUDES[@]}" -c -o "$obj" "$srcpath" 2>"$BUILD/${prefix}${src}.err"; then
        echo "  FAIL: $src"
        head -n 10 "$BUILD/${prefix}${src}.err"
        errors=$((errors+1))
    fi
    ALL_OBJS+=("$obj")
}

echo "Compiling BUILD Engine (${#ENGINE_SRCS[@]} files)..."
for src in "${ENGINE_SRCS[@]}"; do compile_one "$src" "$DUKE3D_DIR/Engine" "eng_"; done

echo "Compiling Game (${#GAME_SRCS[@]} files)..."
for src in "${GAME_SRCS[@]}"; do compile_one "$src" "$DUKE3D_DIR/Game" "game_"; done

echo "Compiling Audiolib (${#AUDIO_SRCS[@]} files)..."
for src in "${AUDIO_SRCS[@]}"; do compile_one "$src" "$DUKE3D_DIR/audiolib" "aud_"; done

echo "Compiling PSRAM shims (${#PAPP_SRCS[@]} files)..."
for src in "${PAPP_SRCS[@]}"; do compile_one "$src" "$PAPP_DIR" "papp_"; done

if [[ $errors -gt 0 ]]; then
    echo
    echo "$errors file(s) failed to compile. Aborting." >&2
    exit 1
fi

echo "Compiled ${#ALL_OBJS[@]} object files."

ELF="$BUILD/duke3d.elf"
echo "Linking..."
if ! "$CC" "${ARCH_FLAGS[@]}" "${ALL_OBJS[@]}" "${LDFLAGS[@]}" -o "$ELF" 2>"$BUILD/link.err"; then
    echo "  Link FAILED:" >&2
    head -n 40 "$BUILD/link.err" >&2
    exit 1
fi
echo "  Linked: $ELF"

BIN="$BUILD/duke3d.bin"
"$OBJCOPY" -O binary "$ELF" "$BIN"
if [[ ! -f "$BIN" ]]; then
    echo "  objcopy FAILED" >&2
    exit 1
fi
bin_size=$(wc -c < "$BIN" | tr -d ' ')
echo "  Binary: $BIN ($bin_size bytes)"

bss_end_hex=$("$NM" "$ELF" 2>/dev/null | awk '/[[:space:]]_bss_end$/{print $1; exit}')
if [[ -n "${bss_end_hex:-}" ]]; then
    bss_end=$((16#$bss_end_hex))
    link_base=$((0x4A000000))
    binary_end=$((link_base + bin_size))
    if (( bss_end > binary_end )); then
        bss_to_zero=$((bss_end - binary_end))
    else
        bss_to_zero=0
    fi
    printf '  _bss_end=0x%X, binary covers 0x%X-0x%X\n' "$bss_end" "$link_base" "$binary_end"
    echo "  BSS to zero: $bss_to_zero bytes"
else
    bss_to_zero=0
    echo "  Warning: _bss_end not found in ELF; bss_size=0"
fi

echo "Packing .papp..."
python3 "$ROOT/tools/pack_papp.py" "$BIN" "$OUT" --bss-size "$bss_to_zero"
out_size=$(wc -c < "$OUT" | tr -d ' ')
echo "  Output: $OUT ($out_size bytes)"

echo
echo "Build complete! Copy $OUT to /sd/roms/papp/ on the SD card."
