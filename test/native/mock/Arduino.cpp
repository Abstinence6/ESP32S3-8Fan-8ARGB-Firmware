#include "Arduino.h"
#include <algorithm>
#include <soc/ledc_reg.h>

namespace mock {
uint32_t currentMs = 0;
uint32_t xtalFrequencyMhz = 40;
std::array<uint32_t, 8> duty = {};
std::array<uint8_t, 8> pin = {};
std::array<double, 8> pwmFrequencyHz = {};
std::array<uint8_t, 8> pwmResolutionBits = {};
size_t pwmSetupCalls = 0;
std::vector<uint32_t> pwmSetupFrequencyRequests;
std::array<size_t, 8> pwmSetupCallsByChannel = {};
std::vector<size_t> pwmSetupFailures;
std::array<int, 64> digitalLevels = {};
std::array<uint8_t, 64> pinModes = {};
std::vector<GpioEvent> gpioEvents;
std::array<uint32_t, 64> analogMillivolts = {};
std::array<void(*)(void*), 64> handlers = {};
std::array<void*, 64> handlerArgs = {};
void pulse(uint8_t inputPin, unsigned count) {
    while (count-- && handlers[inputPin]) handlers[inputPin](handlerArgs[inputPin]);
}
}

MockSerial Serial;
uint32_t millis() { return mock::currentMs; }
uint32_t getXtalFrequencyMhz() { return mock::xtalFrequencyMhz; }
void delay(uint32_t) {}
uint32_t ledcSetup(uint8_t channel, uint32_t freq, uint8_t bits) {
    ++mock::pwmSetupCalls;
    mock::pwmSetupFrequencyRequests.push_back(freq);
    ++mock::pwmSetupCallsByChannel[channel];
    if (std::find(mock::pwmSetupFailures.begin(), mock::pwmSetupFailures.end(),
                  mock::pwmSetupCalls) != mock::pwmSetupFailures.end()) return 0;
    if (!freq || !bits || bits > 14) return 0;
    // ESP32-S3 / IDF 4.4.7 uses a divider with eight fractional bits.
    const uint64_t clock = (static_cast<uint64_t>(getXtalFrequencyMhz()) * 1000000ULL) << 8;
    const uint64_t precision = 1ULL << bits;
    const uint64_t denominator = static_cast<uint64_t>(freq) * precision;
    const uint64_t divider = (clock + denominator / 2ULL) / denominator;
    if (divider < 256 || divider > LEDC_CLK_DIV_LSTIMER0_V) return 0;
    const uint32_t actual = static_cast<uint32_t>(clock / precision / divider);
    // Arduino-ESP32 2.0.17 binds each adjacent pair to one shared LEDC timer.
    const uint8_t first = static_cast<uint8_t>(channel & ~1U);
    mock::pwmFrequencyHz[first] = mock::pwmFrequencyHz[first + 1] = actual;
    mock::pwmResolutionBits[channel] = bits;
    return actual;
}
void ledcAttachPin(uint8_t pin, uint8_t channel) { mock::pin[channel] = pin; }
void ledcWrite(uint8_t channel, uint32_t value) { mock::duty[channel] = value; }
void pinMode(uint8_t pin, uint8_t mode) {
    mock::pinModes[pin] = mode;
    mock::gpioEvents.push_back({mock::GpioEvent::Mode, pin, mode});
}
int digitalRead(uint8_t pin) { return mock::digitalLevels[pin]; }
uint32_t analogReadMilliVolts(uint8_t pin) { return mock::analogMillivolts[pin]; }
void digitalWrite(uint8_t pin, uint8_t level) {
    mock::digitalLevels[pin] = level;
    mock::gpioEvents.push_back({mock::GpioEvent::Write, pin, level});
}
int digitalPinToInterrupt(uint8_t pin) { return pin; }
void attachInterruptArg(int pin, void (*isr)(void*), void* arg, int) {
    mock::handlers[pin] = isr;
    mock::handlerArgs[pin] = arg;
}
