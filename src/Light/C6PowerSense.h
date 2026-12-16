#pragma once
#include <Arduino.h>
#include "C6PowerState.h"

namespace lightpower {
// Legacy inputs report only an electrical level. Interpreting PC state needs
// an explicit, persisted polarity bound to the applied PWR_LED pin.
class LedSense {
public:
    void begin(int pin, Polarity polarity = Polarity::None) {
        pin_ = pin;
        polarity_ = polarity;
        observed_ = level_ = -1;
        if (pin_ >= 0) pinMode(pin_, INPUT_PULLUP);
    }
    void poll(uint32_t now) {
        if (pin_ < 0) return;
        const int sample = digitalRead(pin_);
        if (sample != LOW && sample != HIGH) { observed_ = level_ = -1; return; }
        if (sample != observed_) {
            observed_ = sample;
            level_ = -1;
            since_ = now;
        } else {
            const int active = polarity_ == Polarity::Low ? LOW : HIGH;
            if (now - since_ >= (sample == active ? 100U : 2000U)) level_ = sample;
        }
    }
    const char* level() const { return level_ < 0 ? "NA" : level_ == HIGH ? "1" : "0"; }
    State state() const {
        if (level_ < 0 || polarity_ == Polarity::None) return State::Unknown;
        const int active = polarity_ == Polarity::High ? HIGH : LOW;
        return level_ == active ? State::On : State::Off;
    }
private:
    int pin_ = -1, observed_ = -1, level_ = -1;
    uint32_t since_ = 0;
    Polarity polarity_ = Polarity::None;
};
}
