/*
 * wifi_manager — STA WiFi control for ESP32-P4 via ESP-Hosted (C6 co-proc).
 *
 * Boots the C6 co-processor via SDIO, upgrades its slave firmware from the
 * "c6_fw" partition if out-of-date, then exposes a small STA API for scan /
 * connect / disconnect + credential persistence in NVS (namespace "wifi").
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WIFI_MGR_SSID_MAX   33   /* 32 + NUL  */
#define WIFI_MGR_PSK_MAX    65   /* 64 + NUL  */

typedef struct {
    char     ssid[WIFI_MGR_SSID_MAX];
    int8_t   rssi;
    uint8_t  auth_open;   /* 1 = no password required */
} wifi_mgr_ap_t;

/* Progress callback for C6 SDIO-OTA on boot. pct is 0..100. */
typedef void (*wifi_mgr_ota_progress_cb_t)(int pct, void *user);

/*
 * Boot the C6 link. Blocks until the slave responds (a few hundred ms) or
 * the boot OTA has finished. Must be called exactly once, before anything
 * else in this module. The progress callback is optional.
 */
esp_err_t wifi_manager_init(wifi_mgr_ota_progress_cb_t on_ota_progress, void *user);

/* Saved-credential helpers (NVS). */
bool wifi_manager_has_saved_creds(void);
esp_err_t wifi_manager_get_saved_creds(char *ssid, size_t ssid_max,
                                       char *psk, size_t psk_max);
esp_err_t wifi_manager_save_creds(const char *ssid, const char *psk);
void wifi_manager_clear_creds(void);

/*
 * Start the STA stack (idempotent) and scan. Blocks up to ~4 s.
 * Writes up to max_aps entries into out and returns their count in *found.
 * De-duplicates by SSID, keeping the strongest RSSI.
 */
esp_err_t wifi_manager_scan(wifi_mgr_ap_t *out, int max_aps, int *found);

/*
 * Connect and wait for IP. Returns ESP_OK on success, ESP_ERR_TIMEOUT if
 * we did not get an IP within timeout_ms, or a propagated error.
 */
esp_err_t wifi_manager_connect(const char *ssid, const char *psk, int timeout_ms);

void wifi_manager_disconnect(void);
bool wifi_manager_is_connected(void);

/*
 * Fills buf with the STA IPv4 in dotted form, or "—" when not connected.
 * buf must be at least 16 bytes.
 */
void wifi_manager_get_ip(char *buf, size_t buf_len);

#ifdef __cplusplus
}
#endif
