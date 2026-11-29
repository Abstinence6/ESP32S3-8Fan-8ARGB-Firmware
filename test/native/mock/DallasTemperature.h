#pragma once
#include "OneWire.h"

// Host tests cover reservation, NVS and no-probe behaviour. Physical
// OneWire discovery and scratchpad timing remain target-hardware tests.
class DallasTemperature {
public:
    explicit DallasTemperature(OneWire*) {}
    void begin() {}
    void setResolution(uint8_t) {}
    void setWaitForConversion(bool) {}
    uint8_t getDeviceCount() const { return 0; }
    bool getAddress(uint8_t*, uint8_t) { return false; }
    bool validAddress(const uint8_t*) { return false; }
    bool validFamily(const uint8_t*) { return false; }
    void requestTemperatures() {}
    float getTempC(const uint8_t*) { return -127.0f; }
};
