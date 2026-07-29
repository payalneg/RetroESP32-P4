/*
 * Odroid System Compatibility Layer for ESP32-P4
 *
 * System initialization and OTA application switching stubs.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize the system (I2C, PPA, LCD, Touch, Audio, Gamepad).
 * This sets up all hardware peripherals for the ESP32-P4 platform.
 */
void odroid_system_init(void);

/**
 * @brief Set the OTA application slot to boot on next restart.
 * On the P4, this is a stub that logs the requested slot.
 * Future: will implement actual emulator switching.
 *
 * @param slot OTA slot number (1-10 = emulator, 0 = launcher)
 */
void odroid_system_application_set(int slot);

/**
 * @brief Power the board off by entering deep sleep.
 *
 * Turns off LCD backlight + audio PA, holds the ESP32-C6 coprocessor
 * in reset, then calls esp_deep_sleep_start(). On Guition JC4880P443C
 * the IP5306 PMIC detects the drop in load (<45 mA for ~32 s) and cuts
 * Vout entirely. Wake by pressing SW1 (cold boot).
 *
 * Does not return.
 */
void odroid_system_sleep(void) __attribute__((noreturn));

/**
 * @brief Set the indicator LED (stub on P4 — no LED).
 * @param value 0=off, 1=on
 */
void odroid_system_led_set(int value);

#ifdef __cplusplus
}
#endif
