#pragma once

#include <Arduino.h>
#include "BoardConfig.h"

// Fan connector wiring selection is PHYSICAL (jumper/solder bridge).
// Stored type affects feedback/PID permissions only, never switches supply.
class FanController {
public:
    enum class Type : uint8_t { TwoPin = 2, ThreePin = 3, Unknown = 255 };

    bool begin();
    // Hardware feasibility at the current XTAL clock and fixed duty resolution.
    // Includes the pinned ESP-IDF driver's nearest-divider rounding.
    static uint32_t minPwmFrequency();
    static uint32_t maxPwmFrequency();
    static bool pwmFrequencySupported(uint32_t hz);
    // Arduino-ESP32 2.x shares one timer per channel pair: frequency is global.
    bool setPwmFrequency(uint32_t hz);
    // Nominal configured Hz; zero means a hardware rollback failed.
    uint32_t pwmFrequency() const { return pwmHealthy_ ? pwmFrequencyHz_ : 0; }
    // Used when a persistent setting cannot be restored in hardware.
    void latchPwmFault();
    bool setPercent(uint8_t channel, uint8_t percent);
    bool canControl(uint8_t channel, uint8_t percent) const;
    uint8_t getPercent(uint8_t channel) const;
    uint32_t getRpm(uint8_t channel) const;
    bool setPulsesPerRevolution(uint8_t channel, uint8_t ppr);
    uint8_t getPulsesPerRevolution(uint8_t channel) const;
    bool setType(uint8_t channel, Type requested);
    Type configuredType(uint8_t channel) const;
    // Without a sense pin, the physical connector type cannot be detected.
    Type detectedType(uint8_t channel) const;
    bool hasRpmFeedback(uint8_t channel) const;
    // True only after real TACH edges were observed since boot/type change.
    // Capability alone (3-pin/4-pin) does not prove a fan is connected.
    bool tachObserved(uint8_t channel) const;
    // Valid RPM is derived from the most recent complete measurement window.
    // No TACH / implausible pulse rate -> false; no closed-loop decisions.
    bool tachReliable(uint8_t channel) const;
    bool tachFresh(uint8_t channel, uint32_t nowMs) const;
    uint32_t tachWindowStartMs() const { return previousSampleMs_ - sampleDurationMs_; }
    uint32_t tachPulseCount(uint8_t channel) const;
    // True only after user explicitly validates the DC power switch in firmware.
    bool dcHardwareAvailable() const;
    void update(uint32_t nowMs);

private:
    bool configurePwmFrequency(uint32_t hz);
    static void IRAM_ATTR tachInterrupt(void* arg);
    static volatile uint32_t tachPulses_[board::kChannelCount];
    static portMUX_TYPE tachMux_;
    Type configured_[board::kChannelCount] = {};
    uint8_t ppr_[board::kChannelCount] = {2,2,2,2,2,2,2,2};
    uint32_t previousPulses_[board::kChannelCount] = {};
    uint32_t rpm_[board::kChannelCount] = {};
    bool tachObserved_[board::kChannelCount] = {};
    bool tachReliable_[board::kChannelCount] = {};
    uint8_t percent_[board::kChannelCount] = {};
    uint32_t previousSampleMs_ = 0;
    uint32_t sampleDurationMs_ = 0;
    uint32_t pwmFrequencyHz_ = board::kFanPwmFrequencyHz;
    bool pwmInitialized_ = false;
    bool pwmHealthy_ = false;
};
