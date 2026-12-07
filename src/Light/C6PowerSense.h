#pragma once
#include <Arduino.h>

namespace lightpower {
// Report only debounced electrical level. No circuit/polarity evidence exists,
// so an input reading cannot authorize or even imply a motherboard power state.
class LedSense {
public:
    void begin(int pin) {
        pin_ = pin;
        observed_ = level_ = -1;
        if (pin_ >= 0) pinMode(pin_, INPUT);
    }
    void poll(uint32_t now) {
        if (pin_ < 0) return;
        const int sample = digitalRead(pin_);
        if (sample != LOW && sample != HIGH) { observed_ = level_ = -1; return; }
        if (sample != observed_) {
            observed_ = sample;
            level_ = -1;
            since_ = now;
        } else if (now - since_ >= (sample == HIGH ? 100U : 2000U)) level_ = sample;
    }
    const char* level() const { return level_ < 0 ? "NA" : level_ == HIGH ? "1" : "0"; }
private:
    int pin_ = -1, observed_ = -1, level_ = -1;
    uint32_t since_ = 0;
};
}
