#!/usr/bin/env bash
# Build Doom (prboom-go) as a PSRAM .papp for RetroESP32-P4.
# Port of build_doom_papp.ps1 for macOS / Linux.
#
# Usage:
#   . $IDF_PATH/export.sh   # or sources/exports.sh — must put riscv32-esp-elf-* on PATH
#   ./tools/build_doom_papp.sh [--clean]

set -euo pipefail

CLEAN=0
for arg in "$@"; do
    case "$arg" in
        --clean) CLEAN=1 ;;
        *) echo "Unknown arg: $arg" >&2; exit 2 ;;
    esac
done

# Resolve repo root from this script's location
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
BUILD="$ROOT/build_papp/doom"
OUT="$ROOT/firmware/doom.papp"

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
    -DRETRO_GO=1
    -DHAVE_CONFIG_H=1
    -Os
    -fno-common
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
)

PRBOOM_DIR="$ROOT/components/prboom"
PAPP_DIR="$ROOT/apps/psram_doom"

INCLUDES=(
    "-I$PAPP_DIR/compat"
    "-I$ROOT/components/psram_app_loader/include"
    "-I$PRBOOM_DIR"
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
    "${WRAP_FLAGS[@]}"
    -lc -lgcc -lm
)

GAME_SRCS=(
    am_map.c d_client.c d_deh.c d_items.c d_main.c d_server.c
    dbopl.c doomdef.c doomstat.c dstrings.c
    f_finale.c f_wipe.c g_game.c
    hu_lib.c hu_stuff.c info.c lprintf.c
    m_argv.c m_bbox.c m_cheat.c m_menu.c m_misc.c m_random.c
    midifile.c mus2mid.c opl.c opl_queue.c oplplayer.c
    p_ceilng.c p_doors.c p_enemy.c p_floor.c p_genlin.c
    p_inter.c p_lights.c p_map.c p_maputl.c p_mobj.c
    p_plats.c p_pspr.c p_saveg.c p_setup.c p_sight.c
    p_spec.c p_switch.c p_telept.c p_tick.c p_user.c
    r_bsp.c r_data.c r_demo.c r_draw.c r_filter.c r_fps.c
    r_main.c r_patch.c r_plane.c r_segs.c r_sky.c r_things.c
    s_sound.c sounds.c st_lib.c st_stuff.c tables.c
    v_video.c version.c w_wad.c wi_stuff.c z_zone.c
)

PAPP_SRCS=(
    papp_main.c
    papp_i_video.c
    papp_i_sound.c
    papp_i_system.c
    papp_overlay.c
    papp_rg_stubs.c
    papp_syscalls.c
)

if [[ $CLEAN -eq 1 && -d "$BUILD" ]]; then
    rm -rf "$BUILD"
fi
mkdir -p "$BUILD" "$(dirname "$OUT")"

ALL_OBJS=()
errors=0

compile_one() {
    local src="$1" srcdir="$2"
    local obj="$BUILD/${src%.c}.o"
    local srcpath="$srcdir/$src"
    if ! "$CC" "${ARCH_FLAGS[@]}" "${CFLAGS[@]}" "${INCLUDES[@]}" -c -o "$obj" "$srcpath" 2>"$BUILD/$src.err"; then
        echo "  FAIL: $src"
        head -n 5 "$BUILD/$src.err"
        errors=$((errors+1))
    fi
    ALL_OBJS+=("$obj")
}

echo "Compiling prboom engine (${#GAME_SRCS[@]} files)..."
for src in "${GAME_SRCS[@]}"; do compile_one "$src" "$PRBOOM_DIR"; done

echo "Compiling PSRAM app shims (${#PAPP_SRCS[@]} files)..."
for src in "${PAPP_SRCS[@]}"; do compile_one "$src" "$PAPP_DIR"; done

if [[ $errors -gt 0 ]]; then
    echo
    echo "$errors file(s) failed to compile. Aborting." >&2
    exit 1
fi

echo "Compiled ${#ALL_OBJS[@]} object files."

ELF="$BUILD/doom.elf"
echo "Linking..."
if ! "$CC" "${ARCH_FLAGS[@]}" "${ALL_OBJS[@]}" "${LDFLAGS[@]}" -o "$ELF" 2>"$BUILD/link.err"; then
    echo "  Link FAILED:" >&2
    head -n 30 "$BUILD/link.err" >&2
    exit 1
fi
echo "  Linked: $ELF"

BIN="$BUILD/doom.bin"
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
