#pragma once
#include <cstddef>
#include <cstdint>
#include "esp_err.h"
#include "esp_system.h"
constexpr int OTA_WITH_SEQUENTIAL_WRITES = 0;
constexpr int ESP_PARTITION_TYPE_APP = 0, ESP_PARTITION_SUBTYPE_APP_OTA_0 = 16, ESP_PARTITION_SUBTYPE_APP_OTA_1 = 17;
using esp_ota_handle_t = unsigned;
struct esp_partition_t { uint32_t address, size; };
inline const esp_partition_t slot0{0x10000, 0x140000}, slot1{0x150000, 0x140000};
inline const esp_partition_t* bootSlot = &slot0;
inline const esp_partition_t* runningSlot = &slot0;
enum esp_ota_img_states_t { ESP_OTA_IMG_NEW, ESP_OTA_IMG_PENDING_VERIFY, ESP_OTA_IMG_VALID,
                            ESP_OTA_IMG_INVALID, ESP_OTA_IMG_ABORTED, ESP_OTA_IMG_UNDEFINED };
constexpr esp_err_t ESP_ERR_NOT_FOUND = 0x105;
inline esp_ota_img_states_t runningState = ESP_OTA_IMG_VALID;
inline esp_err_t stateResult = ESP_OK, confirmResult = ESP_OK, rollbackResult = ESP_OK,
                 stateAfterConfirmResult = ESP_OK;
inline bool hasFallback = true, confirmReadbackValid = true;
inline unsigned confirmations, rollbacks;
inline unsigned begins, aborts, ends, selections;
inline size_t written;
inline const esp_partition_t* esp_ota_get_running_partition() { return runningSlot; }
inline const esp_partition_t* esp_ota_get_boot_partition() { return bootSlot; }
inline esp_err_t esp_ota_get_state_partition(const esp_partition_t*, esp_ota_img_states_t* out) {
    if (stateResult == ESP_OK) *out = runningState;
    return stateResult;
}
inline bool esp_ota_check_rollback_is_possible() { return hasFallback; }
inline esp_err_t esp_ota_mark_app_valid_cancel_rollback() {
    ++confirmations;
    if (confirmResult == ESP_OK && confirmReadbackValid) runningState = ESP_OTA_IMG_VALID;
    if (confirmResult == ESP_OK) stateResult = stateAfterConfirmResult;
    return confirmResult;
}
inline esp_err_t esp_ota_mark_app_invalid_rollback_and_reboot() {
    ++rollbacks;
    if (!hasFallback) return ESP_FAIL;
    if (rollbackResult == ESP_OK) { runningState = ESP_OTA_IMG_INVALID; esp_restart(); }
    return rollbackResult;
}
inline const esp_partition_t* esp_partition_find_first(int, int subtype, const char*) { return subtype == 16 ? &slot0 : &slot1; }
inline int esp_ota_begin(const esp_partition_t* slot, size_t, esp_ota_handle_t* out) {
    if (slot != &slot1) return -1;
    ++begins; written = 0; *out = 1; return 0;
}
inline int esp_ota_write(esp_ota_handle_t, const void*, size_t n) { written += n; return 0; }
inline int esp_ota_abort(esp_ota_handle_t) { ++aborts; return 0; }
inline int esp_ota_end(esp_ota_handle_t) { ++ends; return 0; }
inline int esp_ota_set_boot_partition(const esp_partition_t* slot) { ++selections; bootSlot = slot; return 0; }
