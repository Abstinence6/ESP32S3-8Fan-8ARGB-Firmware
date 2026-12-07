#pragma once
#include "esp_err.h"
#include "Preferences.h"

using nvs_handle_t = unsigned;
constexpr esp_err_t ESP_ERR_NVS_NOT_FOUND = 0x1102, ESP_ERR_NVS_INVALID_LENGTH = 0x110c;
constexpr esp_err_t ESP_ERR_NVS_NO_FREE_PAGES = 0x110d, ESP_ERR_NVS_NEW_VERSION_FOUND = 0x1110;
enum nvs_open_mode_t { NVS_READWRITE };
enum nvs_type_t { NVS_TYPE_BLOB, NVS_TYPE_STR };

namespace nvs_mock {
inline Preferences store;
inline esp_err_t lookupError = ESP_OK, readError = ESP_OK;
inline nvs_type_t type = NVS_TYPE_BLOB;
}

inline esp_err_t nvs_open(const char* name, nvs_open_mode_t, nvs_handle_t* handle) {
    if (!nvs_mock::store.begin(name, false)) return ESP_FAIL;
    *handle = 1;
    return ESP_OK;
}
inline void nvs_close(nvs_handle_t) {}
inline esp_err_t nvs_find_key(nvs_handle_t, const char* key, nvs_type_t* type) {
    if (nvs_mock::lookupError != ESP_OK) return nvs_mock::lookupError;
    if (!nvs_mock::store.isKey(key)) return ESP_ERR_NVS_NOT_FOUND;
    *type = nvs_mock::type;
    return ESP_OK;
}
inline esp_err_t nvs_get_blob(nvs_handle_t, const char* key, void* data, size_t* length) {
    if (nvs_mock::readError != ESP_OK) return nvs_mock::readError;
    if (*length < nvs_mock::store.getBytesLength(key)) return ESP_ERR_NVS_INVALID_LENGTH;
    *length = nvs_mock::store.getBytes(key, data, *length);
    return ESP_OK;
}
inline esp_err_t nvs_set_blob(nvs_handle_t, const char* key, const void* data, size_t length) {
    if (nvs_mock::store.putBytes(key, data, length) != length) return ESP_FAIL;
    nvs_mock::type = NVS_TYPE_BLOB;
    return ESP_OK;
}
inline esp_err_t nvs_commit(nvs_handle_t) { return ESP_OK; }
