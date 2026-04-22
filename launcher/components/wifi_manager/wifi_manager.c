#include "wifi_manager.h"

#include <string.h>
#include <inttypes.h>

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "esp_event.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_mac.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "esp_partition.h"
#include "esp_app_format.h"
#include "esp_app_desc.h"
#include "esp_image_format.h"

#include "esp_hosted.h"
#include "esp_hosted_ota.h"
#include "esp_hosted_api_types.h"

#define NVS_NS        "wifi"
#define NVS_K_SSID    "ssid"
#define NVS_K_PSK     "psk"
#define C6_FW_PART    "c6_fw"
#define OTA_CHUNK     1500

#define BIT_CONNECTED BIT0
#define BIT_GOT_IP    BIT1
#define BIT_FAILED    BIT2

static const char *TAG = "wifi_mgr";
static EventGroupHandle_t s_events;
static esp_netif_t *s_sta_netif;
static bool s_started;
static char s_ip_str[16] = "—";

/* ── Event plumbing ───────────────────────────────────────────────── */

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT) {
        if (id == WIFI_EVENT_STA_DISCONNECTED) {
            xEventGroupClearBits(s_events, BIT_CONNECTED | BIT_GOT_IP);
            xEventGroupSetBits(s_events, BIT_FAILED);
            strcpy(s_ip_str, "—");
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        snprintf(s_ip_str, sizeof(s_ip_str), IPSTR, IP2STR(&ev->ip_info.ip));
        xEventGroupSetBits(s_events, BIT_CONNECTED | BIT_GOT_IP);
    }
}

/* ── Boot-time slave firmware upgrade ─────────────────────────────── */

static esp_err_t parse_image_size(const esp_partition_t *p, size_t *out)
{
    esp_image_header_t hdr;
    esp_image_segment_header_t seg;
    size_t off = 0, total = 0;

    esp_err_t r = esp_partition_read(p, off, &hdr, sizeof(hdr));
    if (r != ESP_OK) return r;
    if (hdr.magic != ESP_IMAGE_HEADER_MAGIC) return ESP_ERR_INVALID_ARG;

    off = sizeof(hdr);
    total = sizeof(hdr);
    for (int i = 0; i < hdr.segment_count; i++) {
        r = esp_partition_read(p, off, &seg, sizeof(seg));
        if (r != ESP_OK) return r;
        total += sizeof(seg) + seg.data_len;
        off   += sizeof(seg) + seg.data_len;
    }
    /* Align to 16 bytes, then 1-byte checksum. */
    total += (16 - (total % 16)) % 16;
    total += 1;
    if (hdr.hash_appended) {
        total += (16 - (total % 16)) % 16;
        total += 32;
    }
    *out = total;
    return ESP_OK;
}

static esp_err_t maybe_upgrade_slave(wifi_mgr_ota_progress_cb_t cb, void *user)
{
    esp_hosted_coprocessor_fwver_t cur = {0};
    esp_err_t r = esp_hosted_get_coprocessor_fwversion(&cur);
    if (r != ESP_OK) {
        ESP_LOGW(TAG, "get_coprocessor_fwversion: %s — forcing OTA", esp_err_to_name(r));
    } else {
        ESP_LOGI(TAG, "C6 slave running v%" PRIu32 ".%" PRIu32 ".%" PRIu32,
                 cur.major1, cur.minor1, cur.patch1);
    }

    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                                        ESP_PARTITION_SUBTYPE_ANY,
                                                        C6_FW_PART);
    if (!p) {
        ESP_LOGW(TAG, "c6_fw partition missing — skipping slave OTA");
        return ESP_OK;
    }

    size_t img_size = 0;
    r = parse_image_size(p, &img_size);
    if (r != ESP_OK) {
        ESP_LOGW(TAG, "c6_fw partition: invalid image (%s) — skipping OTA", esp_err_to_name(r));
        return ESP_OK;
    }

    /* Grab the app_desc to know what version we're shipping. */
    esp_app_desc_t desc = {0};
    esp_partition_read(p, sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t),
                       &desc, sizeof(desc));
    ESP_LOGI(TAG, "c6_fw partition carries v%s (%u bytes)", desc.version, (unsigned)img_size);

    if (r == ESP_OK && cur.major1 == ESP_HOSTED_VERSION_MAJOR_1 &&
        cur.minor1 == ESP_HOSTED_VERSION_MINOR_1 &&
        cur.patch1 == ESP_HOSTED_VERSION_PATCH_1) {
        ESP_LOGI(TAG, "Slave firmware already matches host — no OTA.");
        return ESP_OK;
    }

    ESP_LOGW(TAG, "Upgrading C6 slave firmware over SDIO-OTA…");
    r = esp_hosted_slave_ota_begin();
    if (r != ESP_OK) return r;

    uint8_t chunk[OTA_CHUNK];
    size_t off = 0;
    while (off < img_size) {
        size_t n = (img_size - off > OTA_CHUNK) ? OTA_CHUNK : (img_size - off);
        r = esp_partition_read(p, off, chunk, n);
        if (r != ESP_OK) { esp_hosted_slave_ota_end(); return r; }
        r = esp_hosted_slave_ota_write(chunk, n);
        if (r != ESP_OK) { esp_hosted_slave_ota_end(); return r; }
        off += n;
        if (cb) cb((int)(off * 100 / img_size), user);
    }

    r = esp_hosted_slave_ota_end();
    if (r != ESP_OK) return r;

    /* activate API exists in v2.6+ only */
    if ((cur.major1 > 2) || (cur.major1 == 2 && cur.minor1 > 5)) {
        esp_hosted_slave_ota_activate();
    }

    ESP_LOGW(TAG, "C6 OTA complete — restarting host to resync…");
    vTaskDelay(pdMS_TO_TICKS(1500));
    esp_restart();
    return ESP_OK;  /* unreachable */
}

/* ── Public API ──────────────────────────────────────────────────── */

esp_err_t wifi_manager_init(wifi_mgr_ota_progress_cb_t cb, void *user)
{
    if (s_started) return ESP_OK;
    s_events = xEventGroupCreate();

    /* NVS may already be inited by main (launcher calls nvs_flash_init); that's fine. */
    esp_err_t r = nvs_flash_init();
    if (r == ESP_ERR_NVS_NO_FREE_PAGES || r == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }

    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(esp_netif_init());

    ESP_LOGI(TAG, "Bringing up ESP-Hosted link to C6…");
    ESP_ERROR_CHECK(esp_hosted_init());
    ESP_ERROR_CHECK(esp_hosted_connect_to_slave());

    /* Update slave if needed — this may call esp_restart(). */
    maybe_upgrade_slave(cb, user);

    s_sta_netif = esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &on_wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &on_wifi_event, NULL));

    ESP_ERROR_CHECK(esp_wifi_start());
    s_started = true;
    return ESP_OK;
}

/* ── NVS credential storage ──────────────────────────────────────── */

bool wifi_manager_has_saved_creds(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return false;
    size_t len = 0;
    esp_err_t r = nvs_get_str(h, NVS_K_SSID, NULL, &len);
    nvs_close(h);
    return r == ESP_OK && len > 1;
}

esp_err_t wifi_manager_get_saved_creds(char *ssid, size_t ssid_max,
                                       char *psk, size_t psk_max)
{
    nvs_handle_t h;
    esp_err_t r = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (r != ESP_OK) return r;
    size_t n1 = ssid_max, n2 = psk_max;
    r = nvs_get_str(h, NVS_K_SSID, ssid, &n1);
    if (r == ESP_OK) {
        esp_err_t r2 = nvs_get_str(h, NVS_K_PSK, psk, &n2);
        if (r2 == ESP_ERR_NVS_NOT_FOUND) { psk[0] = 0; r2 = ESP_OK; }
        r = r2;
    }
    nvs_close(h);
    return r;
}

esp_err_t wifi_manager_save_creds(const char *ssid, const char *psk)
{
    nvs_handle_t h;
    esp_err_t r = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (r != ESP_OK) return r;
    r = nvs_set_str(h, NVS_K_SSID, ssid);
    if (r == ESP_OK) r = nvs_set_str(h, NVS_K_PSK, psk ? psk : "");
    if (r == ESP_OK) r = nvs_commit(h);
    nvs_close(h);
    return r;
}

void wifi_manager_clear_creds(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_erase_all(h);
        nvs_commit(h);
        nvs_close(h);
    }
}

/* ── Scan / connect / disconnect ─────────────────────────────────── */

esp_err_t wifi_manager_scan(wifi_mgr_ap_t *out, int max_aps, int *found)
{
    if (found) *found = 0;

    wifi_scan_config_t cfg = { .show_hidden = false };
    esp_err_t r = esp_wifi_scan_start(&cfg, true);   /* blocking */
    if (r != ESP_OK) return r;

    uint16_t num = 0;
    esp_wifi_scan_get_ap_num(&num);
    if (num == 0) return ESP_OK;

    wifi_ap_record_t *recs = calloc(num, sizeof(*recs));
    if (!recs) return ESP_ERR_NO_MEM;
    esp_wifi_scan_get_ap_records(&num, recs);

    /* De-dup by SSID, keep strongest RSSI. */
    int kept = 0;
    for (int i = 0; i < num && kept < max_aps; i++) {
        if (recs[i].ssid[0] == 0) continue;
        int dup = -1;
        for (int j = 0; j < kept; j++) {
            if (strncmp((char *)recs[i].ssid, out[j].ssid, WIFI_MGR_SSID_MAX - 1) == 0) {
                dup = j; break;
            }
        }
        if (dup >= 0) {
            if (recs[i].rssi > out[dup].rssi) {
                out[dup].rssi = recs[i].rssi;
                out[dup].auth_open = (recs[i].authmode == WIFI_AUTH_OPEN);
            }
            continue;
        }
        strncpy(out[kept].ssid, (char *)recs[i].ssid, WIFI_MGR_SSID_MAX - 1);
        out[kept].ssid[WIFI_MGR_SSID_MAX - 1] = 0;
        out[kept].rssi = recs[i].rssi;
        out[kept].auth_open = (recs[i].authmode == WIFI_AUTH_OPEN);
        kept++;
    }
    free(recs);

    /* Sort by RSSI descending. */
    for (int i = 0; i < kept - 1; i++)
        for (int j = i + 1; j < kept; j++)
            if (out[j].rssi > out[i].rssi) {
                wifi_mgr_ap_t t = out[i]; out[i] = out[j]; out[j] = t;
            }

    if (found) *found = kept;
    return ESP_OK;
}

esp_err_t wifi_manager_connect(const char *ssid, const char *psk, int timeout_ms)
{
    if (!ssid || !ssid[0]) return ESP_ERR_INVALID_ARG;

    wifi_config_t cfg = {0};
    strncpy((char *)cfg.sta.ssid, ssid, sizeof(cfg.sta.ssid) - 1);
    if (psk) strncpy((char *)cfg.sta.password, psk, sizeof(cfg.sta.password) - 1);
    cfg.sta.threshold.authmode = psk && psk[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;

    esp_wifi_disconnect();
    xEventGroupClearBits(s_events, BIT_CONNECTED | BIT_GOT_IP | BIT_FAILED);
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));

    esp_err_t r = esp_wifi_connect();
    if (r != ESP_OK) return r;

    EventBits_t bits = xEventGroupWaitBits(s_events,
                                           BIT_GOT_IP | BIT_FAILED,
                                           pdFALSE, pdFALSE,
                                           pdMS_TO_TICKS(timeout_ms));
    if (bits & BIT_GOT_IP)  return ESP_OK;
    if (bits & BIT_FAILED)  return ESP_FAIL;
    return ESP_ERR_TIMEOUT;
}

void wifi_manager_disconnect(void)
{
    esp_wifi_disconnect();
    xEventGroupClearBits(s_events, BIT_CONNECTED | BIT_GOT_IP);
    strcpy(s_ip_str, "—");
}

bool wifi_manager_is_connected(void)
{
    if (!s_events) return false;
    return (xEventGroupGetBits(s_events) & BIT_GOT_IP) != 0;
}

void wifi_manager_get_ip(char *buf, size_t buf_len)
{
    if (buf_len == 0) return;
    strncpy(buf, s_ip_str, buf_len - 1);
    buf[buf_len - 1] = 0;
}
