/*
 * Odroid Input Compatibility Layer — ESP32-P4 Implementation
 *
 * Maps USB HID gamepad buttons to the native SNES layout plus
 * two touch-panel virtual buttons for menu and volume.
 *
 * Physical button mapping:
 *   D-pad / left-stick  → ODROID_INPUT_UP/DOWN/LEFT/RIGHT
 *   A (right face)      → ODROID_INPUT_A
 *   B (bottom face)     → ODROID_INPUT_B
 *   X (top face)        → ODROID_INPUT_X
 *   Y (left face)       → ODROID_INPUT_Y
 *   L1 / L2             → ODROID_INPUT_L
 *   R1 / R2             → ODROID_INPUT_R
 *   SELECT              → ODROID_INPUT_SELECT
 *   START               → ODROID_INPUT_START
 *
 * Touch virtual buttons (landscape orientation, portrait coords):
 *   Touch y < 170       → ODROID_INPUT_MENU   (left shoulder)
 *   Touch y > 630       → ODROID_INPUT_VOLUME (right shoulder)
 */

#include "odroid_input.h"
#include "pins_config.h"
#include "gamepad.h"
#include "gt911_touch.h"

#include <string.h>
#include "esp_log.h"
#include "esp_adc/adc_oneshot.h"
#include "soc/adc_channel.h"
#include "esp_timer.h"

#ifdef GAMEPAD_USE_GPIO
#include "driver/gpio.h"
#endif

/* Touch zone thresholds (GT911 portrait coords, 480×800) */
#define TOUCH_MENU_Y_MAX   170   /* y < 170 → left shoulder (landscape left)  */
#define TOUCH_VOL_Y_MIN    630   /* y > 630 → right shoulder (landscape right) */

/* Touch panel is sampled at most 2 Hz (every 500 ms) to avoid ~10% CPU overhead */
#define TOUCH_POLL_INTERVAL_US  500000LL

static const char *TAG = "odroid_input";
static bool s_initialized = false;

/* Cached touch state — updated at 2 Hz */
static volatile int s_touch_menu   = 0;
static volatile int s_touch_volume = 0;
static int64_t      s_touch_last_us = 0;

/* ─── Paddle ADC (GPIO 52 = ADC2_CH3 on ESP32-P4) ───────────────── */
#define PADDLE_ADC_UNIT    ADC_UNIT_2
#define PADDLE_ADC_CHANNEL ADC_CHANNEL_3   /* GPIO 52 */

volatile int odroid_paddle_adc_raw = -1;
bool odroid_input_xy_menu_disable = false;
bool odroid_input_touch_buttons_disable = false;
static adc_oneshot_unit_handle_t s_paddle_adc_handle = NULL;

/* ─── GPIO Gamepad ──────────────────────────────────────────────── */
#ifdef GAMEPAD_USE_GPIO
static const gpio_num_t s_gp_gpio_pins[] = {
    GP_GPIO_UP, GP_GPIO_DOWN, GP_GPIO_LEFT, GP_GPIO_RIGHT,
    GP_GPIO_GEN_A, GP_GPIO_GEN_B, GP_GPIO_GEN_C,
    GP_GPIO_GEN_X, GP_GPIO_GEN_Y, GP_GPIO_GEN_Z,
    GP_GPIO_START
};
#define GP_GPIO_COUNT (sizeof(s_gp_gpio_pins) / sizeof(s_gp_gpio_pins[0]))

static void gpio_gamepad_init(void)
{
    uint64_t pin_mask = 0;
    for (int i = 0; i < GP_GPIO_COUNT; i++)
        pin_mask |= (1ULL << s_gp_gpio_pins[i]);

    const gpio_config_t cfg = {
        .pin_bit_mask  = pin_mask,
        .mode          = GPIO_MODE_INPUT,
        .pull_up_en    = GPIO_PULLUP_ENABLE,
        .pull_down_en  = GPIO_PULLDOWN_DISABLE,
        .intr_type     = GPIO_INTR_DISABLE,
    };
    esp_err_t ret = gpio_config(&cfg);
    ESP_LOGI(TAG, "GPIO gamepad gpio_config() = %s", esp_err_to_name(ret));

    for (int i = 0; i < (int)GP_GPIO_COUNT; i++) {
        ESP_LOGI(TAG, "  GPIO %2d = %d", (int)s_gp_gpio_pins[i], gpio_get_level(s_gp_gpio_pins[i]));
    }
}

/* OR GPIO buttons into state AFTER the X→MENU / Y→VOLUME mapping so
 * GPIO face buttons never accidentally trigger virtual MENU/VOLUME. */
static void gpio_gamepad_read(odroid_gamepad_state *state)
{
    static const struct {
        gpio_num_t pin;
        int        odroid_btn;
        const char *name;
    } map[] = {
        { GP_GPIO_UP,    ODROID_INPUT_UP,    "UP"    },
        { GP_GPIO_DOWN,  ODROID_INPUT_DOWN,  "DOWN"  },
        { GP_GPIO_LEFT,  ODROID_INPUT_LEFT,  "LEFT"  },
        { GP_GPIO_RIGHT, ODROID_INPUT_RIGHT, "RIGHT" },
        { GP_GPIO_GEN_A, ODROID_INPUT_X,     "GEN_A" },
        { GP_GPIO_GEN_B, ODROID_INPUT_A,     "GEN_B" },
        { GP_GPIO_GEN_C, ODROID_INPUT_B,     "GEN_C" },
        { GP_GPIO_GEN_X, ODROID_INPUT_Y,     "GEN_X" },
        { GP_GPIO_GEN_Y, ODROID_INPUT_R,     "GEN_Y" },
        { GP_GPIO_GEN_Z, ODROID_INPUT_L,     "GEN_Z" },
        { GP_GPIO_START, ODROID_INPUT_START, "START" },
    };
    static uint16_t prev_mask = 0;
    uint16_t cur_mask = 0;

    for (int i = 0; i < (int)(sizeof(map) / sizeof(map[0])); i++) {
        if (!gpio_get_level(map[i].pin)) {
            state->values[map[i].odroid_btn] = 1;
            cur_mask |= (1 << i);
        }
    }

    if (cur_mask != prev_mask) {
        if (cur_mask) {
            char buf[80];
            int pos = 0;
            for (int i = 0; i < (int)(sizeof(map) / sizeof(map[0])); i++) {
                if (cur_mask & (1 << i))
                    pos += snprintf(buf + pos, sizeof(buf) - pos, "%s%s",
                                    pos ? "+" : "", map[i].name);
            }
            ESP_LOGI(TAG, "GPIO btn: %s", buf);
        }
        prev_mask = cur_mask;
    }
}
#endif /* GAMEPAD_USE_GPIO */

void odroid_input_gamepad_init(void)
{
    if (s_initialized) return;

    /* USB gamepad is initialized in odroid_system_init() */
#ifdef GAMEPAD_USE_GPIO
    gpio_gamepad_init();
#endif
    s_initialized = true;
    ESP_LOGI(TAG, "Input subsystem ready (USB HID gamepad"
#ifdef GAMEPAD_USE_GPIO
             " + GPIO"
#endif
             ")");
}

void odroid_input_gamepad_read(odroid_gamepad_state *state)
{
    memset(state, 0, sizeof(odroid_gamepad_state));

    gamepad_state_t gp;
    gamepad_get_state(&gp);

    if (gp.connected) {
        /* D-pad — from dpad bitmask */
        state->values[ODROID_INPUT_UP]    = (gp.dpad & GAMEPAD_DPAD_UP)    ? 1 : 0;
        state->values[ODROID_INPUT_DOWN]  = (gp.dpad & GAMEPAD_DPAD_DOWN)  ? 1 : 0;
        state->values[ODROID_INPUT_LEFT]  = (gp.dpad & GAMEPAD_DPAD_LEFT)  ? 1 : 0;
        state->values[ODROID_INPUT_RIGHT] = (gp.dpad & GAMEPAD_DPAD_RIGHT) ? 1 : 0;

        /* Also map left analog stick as d-pad (threshold ±64 out of ±128) */
        if (gp.axis_ly < -64) state->values[ODROID_INPUT_UP]    = 1;
        if (gp.axis_ly >  64) state->values[ODROID_INPUT_DOWN]  = 1;
        if (gp.axis_lx < -64) state->values[ODROID_INPUT_LEFT]  = 1;
        if (gp.axis_lx >  64) state->values[ODROID_INPUT_RIGHT] = 1;

        /* Face buttons — native SNES layout (A=right, B=bottom, X=top, Y=left) */
        state->values[ODROID_INPUT_A]      = (gp.buttons & GAMEPAD_BTN_A)      ? 1 : 0;
        state->values[ODROID_INPUT_B]      = (gp.buttons & GAMEPAD_BTN_B)      ? 1 : 0;
        state->values[ODROID_INPUT_X]      = (gp.buttons & GAMEPAD_BTN_X)      ? 1 : 0;
        state->values[ODROID_INPUT_Y]      = (gp.buttons & GAMEPAD_BTN_Y)      ? 1 : 0;

        /* Shoulder buttons — L1 and L2 both trigger L; R1 and R2 both trigger R */
        state->values[ODROID_INPUT_L]      = ((gp.buttons & GAMEPAD_BTN_L1) ||
                                              (gp.buttons & GAMEPAD_BTN_L2)) ? 1 : 0;
        state->values[ODROID_INPUT_R]      = ((gp.buttons & GAMEPAD_BTN_R1) ||
                                              (gp.buttons & GAMEPAD_BTN_R2)) ? 1 : 0;

        /* System buttons */
        state->values[ODROID_INPUT_SELECT] = (gp.buttons & GAMEPAD_BTN_SELECT) ? 1 : 0;
        state->values[ODROID_INPUT_START]  = (gp.buttons & GAMEPAD_BTN_START)  ? 1 : 0;

        /* Read paddle potentiometer if ADC has been initialised */
        if (s_paddle_adc_handle) {
            int raw = 0;
            if (adc_oneshot_read(s_paddle_adc_handle, PADDLE_ADC_CHANNEL, &raw) == ESP_OK) {
                odroid_paddle_adc_raw = raw;
            }
        }
    }

    /* Touch-panel virtual shoulder buttons — sampled at 2 Hz to avoid CPU overhead.
     * Disabled when touch keyboard is active (odroid_input_touch_buttons_disable). */
    if (!odroid_input_touch_buttons_disable) {
        int64_t now = esp_timer_get_time();
        if (now - s_touch_last_us >= TOUCH_POLL_INTERVAL_US) {
            s_touch_last_us = now;
            uint16_t tx = 0, ty = 0;
            int menu = 0, vol = 0;
            if (gt911_touch_get_xy(&tx, &ty)) {
                if (ty < TOUCH_MENU_Y_MAX)
                    menu = 1;
                else if (ty > TOUCH_VOL_Y_MIN)
                    vol = 1;
            }
            s_touch_menu   = menu;
            s_touch_volume = vol;
        }
        state->values[ODROID_INPUT_MENU]   |= s_touch_menu;
        state->values[ODROID_INPUT_VOLUME] |= s_touch_volume;
    } else {
        s_touch_menu = 0;
        s_touch_volume = 0;
    }

    /* X → Menu, Y → Volume for emulators that lack native X/Y (skip for SNES) */
    if (!odroid_input_xy_menu_disable) {
        state->values[ODROID_INPUT_MENU]   |= state->values[ODROID_INPUT_X];
        state->values[ODROID_INPUT_VOLUME] |= state->values[ODROID_INPUT_Y];
    }

#ifdef GAMEPAD_USE_GPIO
    /* GPIO buttons OR'd AFTER X→MENU/Y→VOLUME mapping so that
     * GPIO face buttons never accidentally trigger MENU/VOLUME. */
    gpio_gamepad_read(state);
#endif
}

odroid_gamepad_state odroid_input_read_raw(void)
{
    odroid_gamepad_state state;
    odroid_input_gamepad_read(&state);
    return state;
}

void odroid_paddle_adc_init(void)
{
    if (s_paddle_adc_handle) return;  /* already initialised */

    adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id = PADDLE_ADC_UNIT,
    };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&unit_cfg, &s_paddle_adc_handle));

    adc_oneshot_chan_cfg_t chan_cfg = {
        .atten  = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(s_paddle_adc_handle,
                                               PADDLE_ADC_CHANNEL, &chan_cfg));
    ESP_LOGI(TAG, "Paddle ADC initialised: ADC2_CH3 (GPIO 52), 12-bit, 12dB atten");
}

void odroid_input_battery_level_init(void)
{
    /* No battery on ESP32-P4 — stub */
    ESP_LOGI(TAG, "Battery monitor: not available (no battery on P4)");
}

void odroid_input_battery_level_read(odroid_battery_state *state)
{
    if (!state) return;
    /* Always report full "battery" */
    state->millivolts = 4200;
    state->percentage = 100;
}

void odroid_input_battery_monitor_enabled_set(bool enabled)
{
    /* Stub — no battery on ESP32-P4 */
    (void)enabled;
}
