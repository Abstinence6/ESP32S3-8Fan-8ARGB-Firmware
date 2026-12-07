#pragma once
#include <stdint.h>

constexpr int ESP_OK = 0;
enum esp_mac_type_t { ESP_MAC_WIFI_STA, ESP_MAC_EFUSE_FACTORY };
inline int esp_read_mac(uint8_t* mac, esp_mac_type_t type) {
    if (type != ESP_MAC_EFUSE_FACTORY) return -1;
    constexpr uint8_t factory[] = {0x02, 0xa1, 0xb2, 0x03, 0xdc, 0xfe};
    for (unsigned i = 0; i < sizeof(factory); ++i) mac[i] = factory[i];
    return ESP_OK;
}
