#pragma once
#include "BoardConfig.h"

// Only the known N16R8 native-USB operational hardware targets, with no
// compile-time auxiliary GPIOs. Unknown/custom hardware builds require USB.
#if defined(ARDUINO_ARCH_ESP32) && FANARGB_N16R8_SAFE && FANARGB_N16R8_FAN2_REROUTED && defined(FANARGB_NATIVE_USB_BUILD) && FANARGB_NATIVE_USB_BUILD && !PC_POWER_ENABLED && !HARDWARE_TEMP_ENABLED
#define FANARGB_LAN_OTA 1
#include <WiFi.h>
#include <Preferences.h>
#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>
#include "FanController.h"
#include "CoolingController.h"
#include "PcPowerController.h"

namespace lanota {
const char* targetMarker();
class Service {
public:
    bool begin();
    bool setKey(const char* hexOrOff);
    void status(Stream& out) const;
    bool discoveryReady() { return ready_ && keyed_ && listening_ && !uploading_ && !rebooting_ && static_cast<bool>(server_); }
    // True while writing/committing/rebooting: caller must suppress every
    // normal command and PWM-control path, keeping fans at full power.
    bool poll(FanController& fans, CoolingController& cooling,
              PcPowerController& pc, uint32_t now);
private:
    Preferences storage_;
    WiFiServer server_{8765};
    WiFiClient client_;
    bool ready_ = false, keyed_ = false, listening_ = false;
    bool uploading_ = false, rebooting_ = false;
    uint8_t key_[32] = {};
    char nonce_[65] = {};
    uint32_t nonceMs_ = 0, startedMs_ = 0, activityMs_ = 0, rebootMs_ = 0;
    char header_[2048] = {};
    size_t headerSize_ = 0, expected_ = 0, received_ = 0, markerMatch_ = 0;
    bool markerFound_ = false;
    uint8_t expectedHash_[32] = {};
    mbedtls_sha256_context sha_;
    esp_ota_handle_t handle_ = 0;
    const esp_partition_t* destination_ = nullptr;
    void respond(const char* status, const char* body, const char* type = "text/plain");
    void abortUpload(const char* body);
    bool startRequest(FanController&, CoolingController&, PcPowerController&, uint32_t);
    bool selectBoot(const esp_partition_t* partition);
    bool rollback(FanController&, CoolingController&, PcPowerController&, uint32_t);
};
Service& service();
}
#else
#define FANARGB_LAN_OTA 0
#endif
