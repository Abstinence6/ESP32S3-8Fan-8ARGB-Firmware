#pragma once
#include <cstring>
#include "OneWire.h"

namespace mock {
inline uint8_t ds18Devices = 0;
inline float ds18Temperature = -127.0f;
}

// Host tests simulate readback; OneWire electrical behavior and scratchpad
// timing remain target-hardware tests.
class DallasTemperature {
public:
    explicit DallasTemperature(OneWire*) {}
    void begin() {}
    void setResolution(uint8_t) {}
    void setWaitForConversion(bool) {}
    uint8_t getDeviceCount() const { return mock::ds18Devices; }
    bool getAddress(uint8_t* dst, uint8_t index) {
        const uint8_t rom[] = {0x28, 1, 2, 3, 4, 5, 6, 7};
        if (index >= mock::ds18Devices) return false;
        std::memcpy(dst, rom, sizeof(rom));
        return true;
    }
    bool validAddress(const uint8_t*) { return false; }
    bool validFamily(const uint8_t*) { return false; }
    void requestTemperatures() {}
    float getTempC(const uint8_t*) { return mock::ds18Temperature; }
};
