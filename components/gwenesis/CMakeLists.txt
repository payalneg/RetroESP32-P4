idf_component_register(
    SRC_DIRS
        "src/bus"
        "src/cpus/M68K"
        "src/cpus/Z80"
        "src/io"
        "src/savestate"
        "src/sound"
        "src/sound/nuked_opn2"
        "src/vdp"
    INCLUDE_DIRS
        "src/bus"
        "src/cpus/M68K"
        "src/cpus/Z80"
        "src/io"
        "src/savestate"
        "src/sound"
        "src/sound/nuked_opn2"
        "src/vdp"
    LDFRAGMENTS "linker.lf"
)

target_compile_options(${COMPONENT_LIB} PRIVATE -O3 -Wno-unused-const-variable -Wno-unused-value -Wno-char-subscripts -Wno-implicit-fallthrough -Wno-unused-function -Wno-unused-variable)
target_compile_definitions(${COMPONENT_LIB} PRIVATE GWENESIS_AUDIO_ACCURATE=0)

# Use Nuked-OPN2 (cycle-accurate die-shot core) instead of legacy MAME
# YM2612. Re-enable by uncommenting; left off until the Nuked path is
# audio-clean (timing/divisor issue produced 7× chip-speed playback).
# target_compile_definitions(${COMPONENT_LIB} PRIVATE GWENESIS_USE_NUKED_OPN2=1)
