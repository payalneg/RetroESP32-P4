# Native build of the Gwenesis core for local testing on macOS / Linux.
# Reuses the same C sources as the ESP32 build (components/gwenesis/src/).
#
#   make            — build ./genesis_native
#   make run ROM=…  — build then launch with the given ROM
#   make clean

SDL2_CFLAGS := $(shell sdl2-config --cflags 2>/dev/null)
SDL2_LIBS   := $(shell sdl2-config --libs 2>/dev/null)

# Fallback to Homebrew if sdl2-config isn't on PATH (typical on macOS where
# `brew install sdl2` doesn't symlink sdl2-config).
ifeq ($(strip $(SDL2_CFLAGS)),)
  SDL2_CFLAGS := -I/opt/homebrew/include/SDL2 -D_THREAD_SAFE
  SDL2_LIBS   := -L/opt/homebrew/lib -lSDL2
endif

ROOT      := $(abspath $(CURDIR)/../../..)
GW        := $(ROOT)/components/gwenesis/src

INCLUDES := \
  -I$(CURDIR)/include \
  -I$(GW)/bus \
  -I$(GW)/cpus/M68K \
  -I$(GW)/cpus/Z80 \
  -I$(GW)/io \
  -I$(GW)/savestate \
  -I$(GW)/sound \
  -I$(GW)/sound/nuked_opn2 \
  -I$(GW)/vdp

CFLAGS  := -O2 -g -std=gnu11 \
           -Wno-unused-const-variable -Wno-unused-value -Wno-char-subscripts \
           -Wno-implicit-fallthrough -Wno-unused-function -Wno-unused-variable \
           -Wno-unused-parameter -Wno-pointer-sign -Wno-deprecated-declarations \
           -Wno-error=implicit-function-declaration \
           -Wno-implicit-function-declaration \
           -include stdlib.h -include stdint.h \
           -DGWENESIS_AUDIO_ACCURATE=0 \
           $(INCLUDES) $(SDL2_CFLAGS)

LDFLAGS := $(SDL2_LIBS) -lm

GW_SOURCES := \
  $(GW)/bus/gwenesis_bus.c \
  $(GW)/cpus/M68K/m68kcpu.c \
  $(GW)/cpus/Z80/Z80.c \
  $(GW)/cpus/Z80/Debug.c \
  $(GW)/cpus/Z80/ConDebug.c \
  $(GW)/io/gwenesis_io.c \
  $(GW)/savestate/gwenesis_savestate.c \
  $(GW)/sound/gwenesis_sn76489.c \
  $(GW)/sound/ym2612.c \
  $(GW)/sound/z80inst.c \
  $(GW)/sound/nuked_opn2/ym3438.c \
  $(GW)/vdp/gwenesis_vdp_gfx.c \
  $(GW)/vdp/gwenesis_vdp_mem.c

SOURCES := main_sdl.c $(GW_SOURCES)
OBJDIR  := build
OBJECTS := $(patsubst %.c,$(OBJDIR)/%.o,$(notdir $(SOURCES)))

# Map every source basename back to its directory so the pattern rules
# below can find it. Multiple sources with the same basename would clash —
# the gwenesis core has none, so this is fine in practice.
VPATH := . $(sort $(dir $(SOURCES)))

TARGET := genesis_native

all: $(TARGET)

$(TARGET): $(OBJECTS)
	$(CC) $(OBJECTS) $(LDFLAGS) -o $@

$(OBJDIR)/%.o: %.c | $(OBJDIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJDIR):
	@mkdir -p $(OBJDIR)

clean:
	rm -rf $(OBJDIR) $(TARGET)

run: $(TARGET)
	@if [ -z "$(ROM)" ]; then echo "usage: make run ROM=path/to/rom.md"; exit 1; fi
	./$(TARGET) "$(ROM)"

.PHONY: all clean run
