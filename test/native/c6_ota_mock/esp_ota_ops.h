#pragma once
#include <cstddef>
#include <cstdint>
#include "esp_err.h"
constexpr int OTA_WITH_SEQUENTIAL_WRITES = 0;
constexpr int ESP_PARTITION_TYPE_APP = 0, ESP_PARTITION_SUBTYPE_APP_OTA_0 = 16, ESP_PARTITION_SUBTYPE_APP_OTA_1 = 17;
using esp_ota_handle_t = unsigned;
struct esp_partition_t { uint32_t address, size; };
inline const esp_partition_t slot0{0x10000, 0x140000}, slot1{0x150000, 0x140000};
inline const esp_partition_t* bootSlot = &slot0;
inline unsigned begins, aborts, ends, selections;
inline size_t written;
inline const esp_partition_t* esp_ota_get_running_partition() { return &slot0; }
inline const esp_partition_t* esp_ota_get_boot_partition() { return bootSlot; }
inline const esp_partition_t* esp_partition_find_first(int, int subtype, const char*) { return subtype == 16 ? &slot0 : &slot1; }
inline int esp_ota_begin(const esp_partition_t* slot, size_t, esp_ota_handle_t* out) {
    if (slot != &slot1) return -1;
    ++begins; written = 0; *out = 1; return 0;
}
inline int esp_ota_write(esp_ota_handle_t, const void*, size_t n) { written += n; return 0; }
inline int esp_ota_abort(esp_ota_handle_t) { ++aborts; return 0; }
inline int esp_ota_end(esp_ota_handle_t) { ++ends; return 0; }
inline int esp_ota_set_boot_partition(const esp_partition_t* slot) { ++selections; bootSlot = slot; return 0; }
