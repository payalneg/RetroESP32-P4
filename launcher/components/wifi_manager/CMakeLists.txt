idf_component_register(
    SRCS "wifi_manager.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_wifi esp_event esp_netif nvs_flash esp_partition
             esp_app_format bootloader_support esp_hosted esp_wifi_remote
)
