/*
 * http_upload — tiny HTTP server that lets a browser upload files to the
 * SD card and browse what's already there. Designed for LAN use; no auth.
 */
#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t http_upload_start(void);
void      http_upload_stop(void);
bool      http_upload_is_running(void);

#ifdef __cplusplus
}
#endif
