#!/usr/bin/env bash
# Build Quake (WinQuake) as a PSRAM .papp for RetroESP32-P4.
# Port of build_quake_papp.ps1 for macOS / Linux.
#
# Usage:
#   . $IDF_PATH/export.sh
#   ./tools/build_quake_papp.sh [--clean]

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
BUILD="$ROOT/build_papp/quake"
OUT="$ROOT/firmware/quake.papp"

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
    -DESP32_QUAKE=1
    -DESP_PLATFORM=1
    -DCONFIG_IDF_TARGET_ESP32P4=1
    -DCONFIG_IDF_TARGET_ARCH_RISCV=1
    -Os
    -fcommon
    -ffunction-sections
    -fdata-sections
    -Wall
    -Wno-format
    -Wno-format-overflow
    -Wno-unused-variable
    -Wno-unused-function
    -Wno-maybe-uninitialized
    -Wno-implicit-function-declaration
    -Wno-pointer-sign
    -Wno-int-conversion
    -Wno-incompatible-pointer-types
    -Wno-dangling-pointer
    -Wno-dangling-else
    -Wno-array-bounds
    -Wno-address
    -Wno-restrict
    -Wno-builtin-declaration-mismatch
    -Wno-char-subscripts
    -Wno-sign-compare
    -Wno-parentheses
    -Wno-missing-braces
    -Wno-missing-field-initializers
    -Wno-trigraphs
)

QUAKE_DIR="$ROOT/components/quake"
PAPP_DIR="$ROOT/apps/psram_quake"

INCLUDES=(
    "-I$PAPP_DIR/compat"
    "-I$ROOT/components/psram_app_loader/include"
    "-I$QUAKE_DIR/winquake"
    "-I$QUAKE_DIR/esp32quake"
    "-I$QUAKE_DIR"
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

WINQUAKE_SRCS=(
    chase.c cmd.c common.c console.c crc.c cvar.c draw.c
    host.c host_cmd.c keys.c mathlib.c menu.c model.c
    nonintel.c screen.c sbar.c zone.c view.c wad.c world.c
    cl_demo.c cl_input.c cl_main.c cl_parse.c cl_tent.c
    d_edge.c d_fill.c d_init.c d_modech.c d_part.c
    d_polyse.c d_scan.c d_sky.c d_sprite.c d_surf.c
    d_vars.c d_zpoint.c
    net_loop.c net_main.c net_vcr.c
    pr_cmds.c pr_edict.c pr_exec.c
    r_aclip.c r_alias.c r_bsp.c r_light.c r_draw.c
    r_efrag.c r_edge.c r_misc.c r_main.c r_sky.c
    r_sprite.c r_surf.c r_part.c r_vars.c
    sv_main.c sv_phys.c sv_move.c sv_user.c
    cd_null.c net_none.c snd_mem.c
)

PAPP_SRCS=(
    papp_main.c
    papp_vid.c
    papp_snd.c
    papp_input.c
    papp_sys.c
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
        head -n 10 "$BUILD/$src.err"
        errors=$((errors+1))
    fi
    ALL_OBJS+=("$obj")
}

echo "Compiling WinQuake engine (${#WINQUAKE_SRCS[@]} files)..."
for src in "${WINQUAKE_SRCS[@]}"; do compile_one "$src" "$QUAKE_DIR/winquake"; done

echo "Compiling PSRAM app shims (${#PAPP_SRCS[@]} files)..."
for src in "${PAPP_SRCS[@]}"; do compile_one "$src" "$PAPP_DIR"; done

if [[ $errors -gt 0 ]]; then
    echo
    echo "$errors file(s) failed to compile. Aborting." >&2
    exit 1
fi

echo "Compiled ${#ALL_OBJS[@]} object files."

ELF="$BUILD/quake.elf"
echo "Linking..."
if ! "$CC" "${ARCH_FLAGS[@]}" "${ALL_OBJS[@]}" "${LDFLAGS[@]}" -o "$ELF" 2>"$BUILD/link.err"; then
    echo "  Link FAILED:" >&2
    head -n 30 "$BUILD/link.err" >&2
    exit 1
fi
echo "  Linked: $ELF"

BIN="$BUILD/quake.bin"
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
