#pragma once

#include "sdkconfig.h"

/* LCD Resolution (same for both boards) */
#define LCD_H_RES 480
#define LCD_V_RES 800

#if defined(CONFIG_BOARD_WAVESHARE_P4_43)

/* ─── Waveshare ESP32-P4-WIFI6-Touch-LCD-4.3 ────────────────────── */

/* LCD */
#define LCD_RST            27
#define LCD_BK_LIGHT_GPIO  26

/* Touch I2C Pins */
#define TP_I2C_SDA  7
#define TP_I2C_SCL  8
#define TP_RST      23
#define TP_INT      -1

/* I2S / Audio Codec Pins */
#define I2S_MCLK_IO   13
#define I2S_BCLK_IO   12
#define I2S_WS_IO     10
#define I2S_DOUT_IO    9
#define I2S_DIN_IO    11
#define AUDIO_PA_IO   53

#else /* CONFIG_BOARD_GUITON_P4_43 (default) */

/* ─── Guiton ESP32-P4 4.3" (original board) ──────────────────────── */

/* LCD */
#define LCD_RST           -1
#define LCD_BK_LIGHT_GPIO  23

/* Touch I2C Pins */
#define TP_I2C_SDA  7
#define TP_I2C_SCL  8
#define TP_RST      -1
#define TP_INT      -1

/* I2S / ES8311 Audio Codec Pins */
#define I2S_MCLK_IO   13
#define I2S_BCLK_IO   12
#define I2S_WS_IO     10
#define I2S_DOUT_IO    9   /* ESP32 -> ES8311 SDIN */
#define I2S_DIN_IO    48   /* ES8311 DOUT -> ESP32 */
#define AUDIO_PA_IO   11   /* Power Amplifier enable (active high) */

#endif

/* ─── GPIO Gamepad (active-low, internal pull-up) ─────────────────
 * Directly wired buttons — Genesis 6-button layout.
 * OR'd with USB HID input, so both work simultaneously.
 * Comment out GAMEPAD_USE_GPIO to disable.                         */
#define GAMEPAD_USE_GPIO

#ifdef GAMEPAD_USE_GPIO
#define GP_GPIO_UP      51
#define GP_GPIO_DOWN    50
#define GP_GPIO_LEFT    49
#define GP_GPIO_RIGHT   35
#define GP_GPIO_GEN_A   34   /* → ODROID_INPUT_X → PAD_A */
#define GP_GPIO_GEN_B   32   /* → ODROID_INPUT_A → PAD_B */
#define GP_GPIO_GEN_C   28   /* → ODROID_INPUT_B → PAD_C */
#define GP_GPIO_GEN_X   33   /* → ODROID_INPUT_Y → PAD_X */
#define GP_GPIO_GEN_Y   31   /* → ODROID_INPUT_R → PAD_Y */
#define GP_GPIO_GEN_Z   30   /* → ODROID_INPUT_L → PAD_Z */
#define GP_GPIO_START   29
#define GP_GPIO_SELECT  52   /* physical SELECT button (active low) */
#endif

/* ESP32-C6 coprocessor reset line (ESP-Hosted Slot-1 default on P4).
 * Active-low — drive LOW to hold C6 in reset (stops WiFi, drops current). */
#define C6_RESET_GPIO  54

/* SD MMC Pins (same for both boards) */
#define SD_MMC_CLK  43
#define SD_MMC_CMD  44
#define SD_MMC_D0   39
#define SD_MMC_D1   40
#define SD_MMC_D2   41
#define SD_MMC_D3   42
