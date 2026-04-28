/*
 * Native (non-ESP-IDF) stub for esp_attr.h.
 *
 * Gwenesis core sources include <esp_attr.h> for IRAM_ATTR / DRAM_ATTR.
 * On a host build those linker placement hints don't apply, so reduce
 * them to empty macros.
 */
#ifndef ESP_ATTR_H_NATIVE_STUB
#define ESP_ATTR_H_NATIVE_STUB

#ifndef IRAM_ATTR
#define IRAM_ATTR
#endif
#ifndef DRAM_ATTR
#define DRAM_ATTR
#endif
#ifndef RTC_DATA_ATTR
#define RTC_DATA_ATTR
#endif
#ifndef RTC_IRAM_ATTR
#define RTC_IRAM_ATTR
#endif

#endif
