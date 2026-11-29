#pragma once
#include <cstdint>

class OneWire {
public:
    OneWire() = default;
    explicit OneWire(uint8_t pin) { begin(pin); }
    void begin(uint8_t pin) { pin_ = pin; }
private:
    uint8_t pin_ = 0;
};
