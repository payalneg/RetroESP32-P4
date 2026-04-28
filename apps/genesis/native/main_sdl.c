/*
 * Native (SDL2) front-end for the Gwenesis core that lives in
 * components/gwenesis/. Reuses the unmodified core C files — only the
 * platform glue here differs from the ESP32 build (apps/genesis/main).
 *
 * Build: see apps/genesis/native/Makefile  (make -C apps/genesis/native)
 * Run:   ./genesis_native <rom.md|.gen|.bin>
 *
 * Controls:
 *   Arrows         D-pad
 *   Z / X / C      Genesis A / B / C (3-button)
 *   A / S / D      Genesis X / Y / Z (6-button)
 *   Enter          Start
 *   Tab            Mode
 *   Esc            Quit
 */

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "m68k.h"
#include "z80inst.h"
#include "ym2612.h"
#include "gwenesis_bus.h"
#include "gwenesis_io.h"
#include "gwenesis_vdp.h"
#include "gwenesis_savestate.h"
#include "gwenesis_sn76489.h"

/* ── Config ──────────────────────────────────────────────────────── */
#define GEN_FB_W            320
#define GEN_FB_H_PAL        240
#define DEFAULT_SCALE       2

/* SN76489 / YM2612 native rate — both legacy paths emit at ≈53267 Hz.
 * SDL audio device is opened at the same rate so we don't resample. */
#define AUDIO_NATIVE_RATE   GWENESIS_AUDIO_FREQ_NTSC   /* 53267 */

/* Audio scratch buffers — sized for max samples/frame at PAL rates plus
 * slop. Legacy YM2612 + SN76489 stay around 1.1k/frame. */
#define AUDIO_BUF_LEN       2048

/* ── Gwenesis externs we provide storage for ──────────────────────── */
extern int zclk;
extern unsigned char *gwenesis_vdp_regs;
extern unsigned short gwenesis_vdp_status;
extern unsigned short *CRAM565;
extern int screen_width, screen_height;
extern int hint_pending;
extern unsigned char *ROM_DATA;
extern unsigned char *VRAM;
extern unsigned short *CRAM;
extern unsigned char *SAT_CACHE;
extern unsigned short *fifo;
extern unsigned short *VSRAM;
extern uint8_t *render_buffer;
extern uint8_t *sprite_buffer;
extern m68ki_cpu_core *m68k;
extern unsigned int *sin_tab;
extern uint8_t *OPNREGS;

unsigned char *M68K_RAM = NULL;
unsigned char *ZRAM     = NULL;
int16_t      *gwenesis_sn76489_buffer = NULL;
int           sn76489_index;
int           sn76489_clock;
int16_t      *gwenesis_ym2612_buffer = NULL;
int           ym2612_index;
int           ym2612_clock;
int32_t      *lfo_pm_table = NULL;     /* unused by Nuked OPN2, kept for ABI */
signed int   *tl_tab = NULL;
int           scan_line;

/* The ESP build uses these as "main loop" globals — the core doesn't
 * touch them, but our scanline loop below does. */
static int system_clock;
static int frame_counter = 0;

/* ── Save state helpers (no-op on native — keep core happy) ──────── */
SaveState *saveGwenesisStateOpenForRead (const char *fn) { (void)fn; return (SaveState *)1; }
SaveState *saveGwenesisStateOpenForWrite(const char *fn) { (void)fn; return (SaveState *)1; }
int  saveGwenesisStateGet (SaveState *s, const char *t)               { (void)s; (void)t; return 0; }
void saveGwenesisStateSet (SaveState *s, const char *t, int v)        { (void)s; (void)t; (void)v; }
void saveGwenesisStateGetBuffer (SaveState *s, const char *t, void *b, int l)        { (void)s; (void)t; (void)b; (void)l; }
void saveGwenesisStateSetBuffer (SaveState *s, const char *t, const void *b, int l)  { (void)s; (void)t; (void)b; (void)l; }

/* gwenesis core has an extern stub it expects from the platform layer */
void gwenesis_io_get_buttons(void) { /* input pushed from main loop */ }

/* ── Core state allocation ───────────────────────────────────────── */
static uint8_t  *gen_fb        = NULL;          /* indexed-color framebuffer */
static uint16_t  gen_palette[256];
static uint32_t *gen_argb      = NULL;          /* RGBA8888 staging buffer */

static void core_alloc(void)
{
    m68k                 = calloc(1, sizeof(m68ki_cpu_core));
    M68K_RAM             = calloc(1, MAX_RAM_SIZE);
    ZRAM                 = calloc(1, MAX_Z80_RAM_SIZE);
    VRAM                 = calloc(1, VRAM_MAX_SIZE);
    CRAM                 = calloc(CRAM_MAX_SIZE,        sizeof(uint16_t));
    CRAM565              = calloc(CRAM_MAX_SIZE * 4,    sizeof(uint16_t));
    VSRAM                = calloc(VSRAM_MAX_SIZE,       sizeof(uint16_t));
    SAT_CACHE            = calloc(1, SAT_CACHE_MAX_SIZE);
    gwenesis_vdp_regs    = calloc(1, REG_SIZE);
    fifo                 = calloc(FIFO_SIZE,            sizeof(uint16_t));
    render_buffer        = calloc(1, SCREEN_WIDTH + PIX_OVERFLOW * 2);
    sprite_buffer        = calloc(1, SCREEN_WIDTH + PIX_OVERFLOW * 2);

    /* YM2612 — Nuked OPN2 path uses its own internal chip state, but
     * ym2612.c still allocates the legacy struct so OPNREGS / sin_tab /
     * tl_tab references compile. */
    extern YM2612 *ym2612;
    ym2612               = calloc(1, sizeof(YM2612));
    OPNREGS              = calloc(1, 512);
    sin_tab              = calloc(SIN_LEN,                       sizeof(unsigned int));
    tl_tab               = calloc(13 * 2 * 256,                  sizeof(signed int));
    lfo_pm_table         = calloc(128 * 8 * 32,                  sizeof(int32_t));

    gwenesis_sn76489_buffer = calloc(AUDIO_BUF_LEN, sizeof(int16_t));
    gwenesis_ym2612_buffer  = calloc(AUDIO_BUF_LEN, sizeof(int16_t));

    gen_fb     = calloc(1, GEN_FB_W * GEN_FB_H_PAL);
    gen_argb   = calloc(GEN_FB_W * GEN_FB_H_PAL,    sizeof(uint32_t));
}

/* ── RGB565 → RGBA8888 conversion ─────────────────────────────────── */
static uint32_t rgb565_to_rgba8888(uint16_t v)
{
    uint8_t r5 = (v >> 11) & 0x1F;
    uint8_t g6 = (v >>  5) & 0x3F;
    uint8_t b5 = (v      ) & 0x1F;
    uint8_t r = (r5 << 3) | (r5 >> 2);
    uint8_t g = (g6 << 2) | (g6 >> 4);
    uint8_t b = (b5 << 3) | (b5 >> 2);
    return ((uint32_t)0xFF << 24) | ((uint32_t)r << 16) |
           ((uint32_t)g << 8) | (uint32_t)b;
}

/* ── Audio: simple stereo mix at native rate, no resampling.
 * Both SN76489 and YM2612 emit at ≈53267 Hz; the SDL audio device is
 * opened at the same rate so we hand it raw samples. */
static SDL_AudioDeviceID s_audio_dev = 0;

static void audio_submit_frame(int sn_len, int ym_len)
{
    if (!s_audio_dev) return;
    int n = sn_len > ym_len ? sn_len : ym_len;
    if (n <= 0) return;

    static int16_t mix_out[AUDIO_BUF_LEN * 2];   /* stereo S16 */
    if (n > AUDIO_BUF_LEN) n = AUDIO_BUF_LEN;

    for (int i = 0; i < n; i++) {
        int32_t sn = (i < sn_len) ? gwenesis_sn76489_buffer[i] : 0;
        int32_t ym = (i < ym_len) ? gwenesis_ym2612_buffer[i]  : 0;
        int32_t v  = (sn + ym) >> 1;        /* 6 dB headroom */
        mix_out[i * 2 + 0] = (int16_t)v;
        mix_out[i * 2 + 1] = (int16_t)v;
    }

    SDL_QueueAudio(s_audio_dev, mix_out, n * 2 * sizeof(int16_t));
}

/* ── Keyboard → Genesis pad ──────────────────────────────────────── */
static void apply_input(const Uint8 *keys)
{
    for (int b = 0; b <= PAD_MODE; b++)
        gwenesis_io_pad_release_button(0, b);

    if (keys[SDL_SCANCODE_UP])     gwenesis_io_pad_press_button(0, PAD_UP);
    if (keys[SDL_SCANCODE_DOWN])   gwenesis_io_pad_press_button(0, PAD_DOWN);
    if (keys[SDL_SCANCODE_LEFT])   gwenesis_io_pad_press_button(0, PAD_LEFT);
    if (keys[SDL_SCANCODE_RIGHT])  gwenesis_io_pad_press_button(0, PAD_RIGHT);

    if (keys[SDL_SCANCODE_Z])      gwenesis_io_pad_press_button(0, PAD_A);
    if (keys[SDL_SCANCODE_X])      gwenesis_io_pad_press_button(0, PAD_B);
    if (keys[SDL_SCANCODE_C])      gwenesis_io_pad_press_button(0, PAD_C);

    if (keys[SDL_SCANCODE_A])      gwenesis_io_pad_press_button(0, PAD_X);
    if (keys[SDL_SCANCODE_S])      gwenesis_io_pad_press_button(0, PAD_Y);
    if (keys[SDL_SCANCODE_D])      gwenesis_io_pad_press_button(0, PAD_Z);

    if (keys[SDL_SCANCODE_RETURN]) gwenesis_io_pad_press_button(0, PAD_S);
    if (keys[SDL_SCANCODE_TAB])    gwenesis_io_pad_press_button(0, PAD_MODE);
}

/* ── Main ────────────────────────────────────────────────────────── */
int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <rom.md|.gen|.bin>\n", argv[0]);
        return 1;
    }

    FILE *fp = fopen(argv[1], "rb");
    if (!fp) { perror(argv[1]); return 1; }
    fseek(fp, 0, SEEK_END);
    long rom_size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (rom_size <= 0 || rom_size > MAX_ROM_SIZE) {
        fprintf(stderr, "ROM size out of range: %ld\n", rom_size);
        fclose(fp);
        return 1;
    }
    unsigned char *rom = malloc(rom_size);
    if (!rom || fread(rom, 1, rom_size, fp) != (size_t)rom_size) {
        fprintf(stderr, "Failed to read ROM\n");
        fclose(fp);
        return 1;
    }
    fclose(fp);

    core_alloc();

    /* Initialize gwenesis */
    extern int gwenesis_io_pad_6button;
    gwenesis_io_pad_6button = 1;
    load_cartridge(rom, rom_size);
    power_on();
    reset_emulation();
    gwenesis_vdp_set_buffer(gen_fb);

    /* SDL — Metal renderer crashes inside CFPreferences on macOS when the
     * binary is not packaged as a .app bundle (no Info.plist / bundle id),
     * so prefer OpenGL. Override with SDL_RENDER_DRIVER=metal if your
     * setup is happy with Metal. */
#ifdef __APPLE__
    if (!SDL_GetHint(SDL_HINT_RENDER_DRIVER))
        SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengl");
#endif

    /* Allow opting out of audio for debugging: GENESIS_NATIVE_NO_AUDIO=1 */
    bool audio_enabled = !getenv("GENESIS_NATIVE_NO_AUDIO");
    Uint32 sdl_flags = SDL_INIT_VIDEO | SDL_INIT_EVENTS;
    if (audio_enabled) sdl_flags |= SDL_INIT_AUDIO;

    if (SDL_Init(sdl_flags) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }

    int win_w = GEN_FB_W * DEFAULT_SCALE;
    int win_h = 224 * DEFAULT_SCALE;
    SDL_Window *win = SDL_CreateWindow("Gwenesis (native)",
                                       SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       win_w, win_h, SDL_WINDOW_RESIZABLE);
    SDL_Renderer *rdr = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!rdr) {
        fprintf(stderr, "Accelerated renderer failed (%s), falling back to software\n",
                SDL_GetError());
        rdr = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!rdr) {
        fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_RenderSetLogicalSize(rdr, GEN_FB_W, 224);
    SDL_Texture *tex = SDL_CreateTexture(rdr, SDL_PIXELFORMAT_ARGB8888,
                                         SDL_TEXTUREACCESS_STREAMING,
                                         GEN_FB_W, GEN_FB_H_PAL);

    /* Audio — open SDL device at gwenesis native rate. CoreAudio (or
     * ALSA on Linux) handles the final resample to the hardware rate. */
    int audio_rate = REG1_PAL ? GWENESIS_AUDIO_FREQ_PAL : GWENESIS_AUDIO_FREQ_NTSC;
    if (audio_enabled) {
        SDL_AudioSpec want = { 0 }, have = { 0 };
        want.freq     = audio_rate;
        want.format   = AUDIO_S16SYS;
        want.channels = 2;
        want.samples  = 1024;
        s_audio_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
        if (s_audio_dev == 0) {
            fprintf(stderr, "SDL_OpenAudioDevice: %s\n", SDL_GetError());
        } else {
            SDL_PauseAudioDevice(s_audio_dev, 0);
        }
    }
    fprintf(stderr, "Audio sample rate: %d Hz\n", audio_rate);

    bool quit = false;
    Uint64 perf_freq = SDL_GetPerformanceFrequency();
    Uint64 next_frame_target = SDL_GetPerformanceCounter();
    Uint64 fps_log_t0 = next_frame_target;
    int    fps_frames = 0;

    while (!quit) {
        /* Pump events */
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) quit = true;
            if (ev.type == SDL_KEYDOWN && ev.key.keysym.scancode == SDL_SCANCODE_ESCAPE)
                quit = true;
        }
        apply_input(SDL_GetKeyboardState(NULL));

        /* Run one Genesis frame — copy of the per-scanline loop from
         * apps/genesis/main/genesis_run.c, FreeRTOS bits removed. */
        int lines_per_frame = REG1_PAL ? LINES_PER_FRAME_PAL : LINES_PER_FRAME_NTSC;
        int hint_counter = gwenesis_vdp_regs[10];
        screen_width  = REG12_MODE_H40 ? 320 : 256;
        screen_height = REG1_PAL ? 240 : 224;

        gwenesis_vdp_render_config();

        system_clock  = 0;
        zclk          = 0;
        ym2612_clock  = 0;
        ym2612_index  = 0;
        sn76489_clock = 0;
        sn76489_index = 0;
        scan_line     = 0;

        while (scan_line < lines_per_frame) {
            system_clock += VDP_CYCLES_PER_LINE;

            m68k_run(system_clock);
            z80_run(system_clock);

            gwenesis_SN76489_run(system_clock);
            ym2612_run(system_clock);

            if (scan_line < (int)screen_height)
                gwenesis_vdp_render_line(scan_line);

            if ((scan_line == 0) || (scan_line > (int)screen_height))
                hint_counter = REG10_LINE_COUNTER;

            if (--hint_counter < 0) {
                if ((REG0_LINE_INTERRUPT != 0) && (scan_line <= (int)screen_height)) {
                    hint_pending = 1;
                    if ((gwenesis_vdp_status & STATUS_VIRQPENDING) == 0)
                        m68k_update_irq(4);
                }
                hint_counter = REG10_LINE_COUNTER;
            }

            scan_line++;

            if (scan_line == (int)screen_height) {
                if (REG1_VBLANK_INTERRUPT != 0) {
                    gwenesis_vdp_status |= STATUS_VIRQPENDING;
                    m68k_set_irq(6);
                }
                z80_irq_line(1);
            }
            if (scan_line == (int)screen_height + 1)
                z80_irq_line(0);
        }
        m68k->cycles -= system_clock;

        /* Convert palette CRAM565 → ARGB8888 once */
        for (int i = 0; i < 256; i++)
            gen_palette[i] = CRAM565[i];

        /* Indexed framebuffer → RGBA staging */
        int w = (screen_width == 256) ? 256 : 320;
        int h = (int)screen_height;
        for (int y = 0; y < h; y++) {
            const uint8_t *src = gen_fb + y * GEN_FB_W;
            uint32_t *dst = gen_argb + y * GEN_FB_W;
            for (int x = 0; x < w; x++)
                dst[x] = rgb565_to_rgba8888(gen_palette[src[x]]);
            for (int x = w; x < GEN_FB_W; x++)
                dst[x] = 0xFF000000;
        }

        SDL_UpdateTexture(tex, NULL, gen_argb, GEN_FB_W * 4);
        SDL_Rect src_rect = { 0, 0, w, h };
        SDL_RenderClear(rdr);
        SDL_RenderCopy(rdr, tex, &src_rect, NULL);
        SDL_RenderPresent(rdr);

        audio_submit_frame(sn76489_index, ym2612_index);

        frame_counter++;
        fps_frames++;

        /* Rough frame pacing — VSync already paces present, audio queue
         * also throttles. Add a soft cap so that windowed Vsync-off
         * setups don't blow past 1000 fps. */
        Uint64 frame_us = REG1_PAL ? 20000 : 16667;
        next_frame_target += (Uint64)((double)frame_us * perf_freq / 1000000.0);
        Uint64 now = SDL_GetPerformanceCounter();
        if (next_frame_target > now) {
            double rem_ms = (double)(next_frame_target - now) * 1000.0 / perf_freq;
            if (rem_ms > 1.0) SDL_Delay((Uint32)rem_ms);
        } else {
            next_frame_target = now;
        }

        /* Audio pressure relief: if SDL queue grows beyond ~500 ms drop
         * the oldest data so we don't drift forever. */
        if (s_audio_dev) {
            Uint32 q = SDL_GetQueuedAudioSize(s_audio_dev);
            if (q > (Uint32)audio_rate * 2u * (Uint32)sizeof(int16_t) / 2u)
                SDL_ClearQueuedAudio(s_audio_dev);
        }

        if (now - fps_log_t0 >= perf_freq * 2) {
            double secs = (double)(now - fps_log_t0) / perf_freq;
            printf("FPS: %.1f  (%s, %dx%d)\n",
                   fps_frames / secs, REG1_PAL ? "PAL" : "NTSC", w, h);
            fflush(stdout);
            fps_frames = 0;
            fps_log_t0 = now;
        }
    }

    if (s_audio_dev) SDL_CloseAudioDevice(s_audio_dev);
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(rdr);
    SDL_DestroyWindow(win);
    SDL_Quit();

    free(rom);
    return 0;
}
