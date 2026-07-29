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
#include "odroid_settings.h"
#include "odroid_system.h"
#include "pins_config.h"
#include "gamepad.h"

#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"

#ifdef GAMEPAD_USE_GPIO
#include "driver/gpio.h"
#endif

static const char *TAG = "odroid_input";
static bool s_initialized = false;

/* ─── Auto power-off on inactivity ─────────────────────────────
 * Centralised here so the launcher and every emulator inherit the
 * behaviour from a single read path.  Timeout is read from NVS lazily
 * on the first read; the launcher calls _refresh() after the user
 * changes the value. */
static int64_t s_idle_timeout_us = 0;          /* 0 = disabled */
static int64_t s_last_input_us   = 0;
static bool    s_idle_timeout_loaded = false;

static void idle_load_timeout_from_nvs(void)
{
    int32_t min = odroid_settings_PowerOffTimeoutMin_get();
    s_idle_timeout_us = (int64_t)min * 60 * 1000000LL;
    s_last_input_us   = esp_timer_get_time();
    s_idle_timeout_loaded = true;
    ESP_LOGI(TAG, "Auto power-off timeout: %d min%s",
             (int)min, min > 0 ? "" : " (disabled)");
}

void odroid_input_idle_timeout_refresh(void)
{
    idle_load_timeout_from_nvs();
}

static void idle_check(const odroid_gamepad_state *state)
{
    if (!s_idle_timeout_loaded) idle_load_timeout_from_nvs();
    if (s_idle_timeout_us <= 0) return;

    /* Any active button resets the inactivity counter. */
    for (int i = 0; i < ODROID_INPUT_MAX; i++) {
        if (state->values[i]) {
            s_last_input_us = esp_timer_get_time();
            return;
        }
    }

    int64_t idle = esp_timer_get_time() - s_last_input_us;
    if (idle >= s_idle_timeout_us) {
        ESP_LOGW(TAG, "Idle for %lld s — powering off",
                 (long long)(idle / 1000000));
        odroid_system_sleep();   /* does not return */
    }
}

/* GPIO 52 is now a digital SELECT button (see pins_config.h), no longer a paddle ADC.
 * odroid_paddle_adc_raw is kept as a stub so consumers (Handy/Stella) still link. */
volatile int odroid_paddle_adc_raw = -1;
bool odroid_input_xy_menu_disable = false;
bool odroid_input_touch_buttons_disable = false;

/* ─── GPIO Gamepad ──────────────────────────────────────────────── */
#ifdef GAMEPAD_USE_GPIO
static const gpio_num_t s_gp_gpio_pins[] = {
    GP_GPIO_UP, GP_GPIO_DOWN, GP_GPIO_LEFT, GP_GPIO_RIGHT,
    GP_GPIO_GEN_A, GP_GPIO_GEN_B, GP_GPIO_GEN_C,
    GP_GPIO_GEN_X, GP_GPIO_GEN_Y, GP_GPIO_GEN_Z,
    GP_GPIO_START, GP_GPIO_SELECT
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
        { GP_GPIO_SELECT,ODROID_INPUT_SELECT,"SELECT"},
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
    }

    /* Touch-panel MENU/VOLUME shoulder zones removed — use START+SELECT combo. */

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

    /* START + SELECT simultaneously → open in-game menu. Swallow the
     * individual START/SELECT so the running game doesn't see them. */
    if (state->values[ODROID_INPUT_START] && state->values[ODROID_INPUT_SELECT]) {
        state->values[ODROID_INPUT_MENU]   = 1;
        state->values[ODROID_INPUT_START]  = 0;
        state->values[ODROID_INPUT_SELECT] = 0;
    }

    /* Auto power-off on inactivity — runs after all button mapping so
     * MENU/VOLUME synthesised from START+SELECT count as activity. */
    idle_check(state);
}

odroid_gamepad_state odroid_input_read_raw(void)
{
    odroid_gamepad_state state;
    odroid_input_gamepad_read(&state);
    return state;
}

void odroid_paddle_adc_init(void)
{
    /* GPIO 52 is now wired as a digital SELECT button — paddle ADC disabled. */
    ESP_LOGI(TAG, "Paddle ADC: disabled (GPIO 52 reassigned to SELECT button)");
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
