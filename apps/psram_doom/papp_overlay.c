/*
 * In-game overlay for DOOM: volume / brightness sliders.
 *
 * Invoked when PAPP_INPUT_MENU (= START+SELECT) fires. Pauses the game,
 * paints two horizontal bars on top of the last rendered Doom frame, and
 * adjusts settings live via app_services_t::audio_set_volume /
 * display_set_brightness (ABI v2).
 *
 * Layout (in the 320×240 conv buffer that I_FinishUpdate uses):
 *   Volume    bar: y= 92..112,  x=24..296   (green)
 *   Brightness bar: y=132..152, x=24..296   (yellow)
 *   Selected row gets a white frame around its bar.
 */
#include "psram_app.h"
#include <string.h>
#include <stdint.h>

extern const app_services_t *_papp_svc;
extern uint16_t *papp_conv_buf;          /* 320×240 RGB565, from papp_i_video.c */

#define CONV_W 320
#define CONV_H 240

#define VOL_MAX  20  /* ODROID_VOLUME_LEVEL_COUNT - 1 */
#define BRI_MAX  9   /* 10 brightness levels */

#define BAR_X     24
#define BAR_W     272
#define BAR_H     20
#define BAR_Y_VOL 92
#define BAR_Y_BRI 132

#define COL_BG       0x18C3   /* dark grey/blue */
#define COL_TRACK    0x4208   /* lighter grey */
#define COL_FILL_VOL 0x07E0   /* green */
#define COL_FILL_BRI 0xFFE0   /* yellow */
#define COL_FRAME    0xFFFF   /* white */
#define COL_DIM      0x4208   /* dim overlay over background */

static uint16_t *s_snapshot = NULL;       /* one-shot copy of the last frame */

static void fill_rect(uint16_t *fb, int x, int y, int w, int h, uint16_t c)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > CONV_W) w = CONV_W - x;
    if (y + h > CONV_H) h = CONV_H - y;
    if (w <= 0 || h <= 0) return;
    for (int row = 0; row < h; row++) {
        uint16_t *p = fb + (y + row) * CONV_W + x;
        for (int col = 0; col < w; col++) p[col] = c;
    }
}

static void frame_rect(uint16_t *fb, int x, int y, int w, int h, uint16_t c)
{
    fill_rect(fb, x,         y,         w, 1, c);
    fill_rect(fb, x,         y + h - 1, w, 1, c);
    fill_rect(fb, x,         y,         1, h, c);
    fill_rect(fb, x + w - 1, y,         1, h, c);
}

/* Tint every pixel toward dark blue/grey (50% mix with COL_DIM) — RGB565
 * masks keep components independent, average via shift. */
static void dim_buffer(uint16_t *fb, int count)
{
    const uint16_t MASK = 0xF7DE;  /* drop LSB of each component */
    for (int i = 0; i < count; i++) {
        uint16_t p = fb[i];
        fb[i] = ((p & MASK) >> 1) + ((COL_DIM & MASK) >> 1);
    }
}

static void draw_bar(uint16_t *fb, int y, int value, int max,
                     uint16_t fill_color, int selected)
{
    fill_rect(fb, BAR_X, y, BAR_W, BAR_H, COL_TRACK);
    int fill_w = (value * BAR_W) / max;
    if (fill_w > 0)
        fill_rect(fb, BAR_X, y, fill_w, BAR_H, fill_color);
    if (selected)
        frame_rect(fb, BAR_X - 3, y - 3, BAR_W + 6, BAR_H + 6, COL_FRAME);

    /* Tick marks above each unit so user gets a feel for the scale */
    int ticks = max;
    if (ticks > 0) {
        for (int t = 1; t < ticks; t++) {
            int tx = BAR_X + (t * BAR_W) / ticks;
            fb[(y - 1) * CONV_W + tx] = COL_FRAME;
        }
    }
}

static void render(int row, int vol, int bri)
{
    uint16_t *fb = papp_conv_buf;
    if (!fb || !s_snapshot) return;

    memcpy(fb, s_snapshot, CONV_W * CONV_H * sizeof(uint16_t));
    dim_buffer(fb, CONV_W * CONV_H);

    /* Title strip */
    fill_rect(fb, 0, 60, CONV_W, 16, COL_BG);
    fill_rect(fb, 0, 60, CONV_W, 1,  COL_FRAME);
    fill_rect(fb, 0, 75, CONV_W, 1,  COL_FRAME);

    draw_bar(fb, BAR_Y_VOL, vol, VOL_MAX, COL_FILL_VOL, row == 0);
    draw_bar(fb, BAR_Y_BRI, bri, BRI_MAX, COL_FILL_BRI, row == 1);

    _papp_svc->display_write_frame_custom(fb, CONV_W, CONV_H, 2.4f, false);
}

/* Edge-detect helper */
static int just_pressed(int cur, int *prev)
{
    int pressed = cur && !*prev;
    *prev = cur;
    return pressed;
}

void papp_overlay_show(void)
{
    if (!papp_conv_buf || !_papp_svc->audio_set_volume ||
        !_papp_svc->display_set_brightness)
        return;

    if (!s_snapshot) {
        s_snapshot = (uint16_t *)_papp_svc->mem_caps_alloc(
            CONV_W * CONV_H * sizeof(uint16_t), PAPP_MEM_CAP_SPIRAM);
        if (!s_snapshot) return;
    }
    memcpy(s_snapshot, papp_conv_buf, CONV_W * CONV_H * sizeof(uint16_t));

    int32_t vol = _papp_svc->settings_volume_get();
    int32_t bri = _papp_svc->settings_brightness_get();
    if (vol < 0) vol = 0; if (vol > VOL_MAX) vol = VOL_MAX;
    if (bri < 0) bri = 0; if (bri > BRI_MAX) bri = BRI_MAX;

    int row = 0;  /* 0 = volume, 1 = brightness */

    /* Wait for MENU release before letting MENU close us */
    int menu_released = 0;
    int prev_up = 1, prev_down = 1, prev_left = 1, prev_right = 1;

    while (1) {
        papp_gamepad_state_t st;
        _papp_svc->input_gamepad_read(&st);

        if (!st.values[PAPP_INPUT_MENU]) menu_released = 1;
        else if (menu_released) break;  /* MENU pressed again → close */

        if (just_pressed(st.values[PAPP_INPUT_UP],   &prev_up))   row = 0;
        if (just_pressed(st.values[PAPP_INPUT_DOWN], &prev_down)) row = 1;

        if (just_pressed(st.values[PAPP_INPUT_LEFT], &prev_left)) {
            if (row == 0 && vol > 0) {
                vol--;
                _papp_svc->audio_set_volume(vol);
            } else if (row == 1 && bri > 0) {
                bri--;
                _papp_svc->display_set_brightness(bri);
            }
        }
        if (just_pressed(st.values[PAPP_INPUT_RIGHT], &prev_right)) {
            if (row == 0 && vol < VOL_MAX) {
                vol++;
                _papp_svc->audio_set_volume(vol);
            } else if (row == 1 && bri < BRI_MAX) {
                bri++;
                _papp_svc->display_set_brightness(bri);
            }
        }

        render(row, (int)vol, (int)bri);
        _papp_svc->delay_ms(33);  /* ~30 Hz */
    }

    /* Force the game to redraw a clean frame next tic */
    if (papp_conv_buf)
        memcpy(papp_conv_buf, s_snapshot, CONV_W * CONV_H * sizeof(uint16_t));
}
