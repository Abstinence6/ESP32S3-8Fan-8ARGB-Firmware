#include "FanController.h"
#include "PinMapSettings.h"
#include <stdint.h>

volatile uint32_t FanController::tachPulses_[board::kChannelCount] = {};
portMUX_TYPE FanController::tachMux_ = portMUX_INITIALIZER_UNLOCKED;

void IRAM_ATTR FanController::tachInterrupt(void* arg) {
    const uint8_t channel = static_cast<uint8_t>(reinterpret_cast<uintptr_t>(arg));
    if (channel >= board::kChannelCount) return;
    portENTER_CRITICAL_ISR(&tachMux_);
    ++tachPulses_[channel];
    portEXIT_CRITICAL_ISR(&tachMux_);
}

bool FanController::begin() {
    pwmInitialized_ = false;
    pwmHealthy_ = false;
    pwmFrequencyHz_ = board::kFanPwmFrequencyHz;
    for (uint8_t i = 0; i < board::kChannelCount; ++i) {
        configured_[i] = static_cast<Type>(board::kDefaultFanType);
        tachObserved_[i] = false;
        if (!board::channelEnabled(i)) {
            configured_[i] = Type::Unknown;
            percent_[i] = 0;
            continue; // Never attach GPIO35 or set up a fan PWM on N16R8.
        }
        if (ledcSetup(i, board::kFanPwmFrequencyHz, board::kFanPwmResolutionBits) <= 0.0)
            return false;
        ledcAttachPin(pinmap::pwmPin(i), i);
        if (!setPercent(i, board::kInitialFanPercent)) return false;
    }
    for (uint8_t i = 0; i < board::kChannelCount; ++i) {
        if (!board::channelEnabled(i)) continue; // Never touch GPIO36.
        pinMode(pinmap::tachPin(i), INPUT_PULLUP);
        attachInterruptArg(digitalPinToInterrupt(pinmap::tachPin(i)), tachInterrupt,
                           reinterpret_cast<void*>(static_cast<uintptr_t>(i)), FALLING);
    }
    previousSampleMs_ = millis();
    pwmInitialized_ = true;
    pwmHealthy_ = true;
    return true;
}

bool FanController::configurePwmFrequency(uint32_t hz) {
    bool ok = true;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        if (!board::channelEnabled(ch)) continue;
        // Reconfigure all enabled channels, including both halves of each
        // shared timer. Keep their existing GPIO attachments and 8-bit duty.
        if (ledcSetup(ch, hz, board::kFanPwmResolutionBits) <= 0.0) ok = false;
    }
    return ok;
}

void FanController::latchPwmFault() {
    pwmHealthy_ = false;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        if (board::channelEnabled(ch)) setPercent(ch, 100);
}

bool FanController::setPwmFrequency(uint32_t hz) {
    if (!pwmInitialized_ || hz < board::kFanPwmMinFrequencyHz ||
        hz > board::kFanPwmMaxFrequencyHz) return false;
    if (pwmHealthy_ && hz == pwmFrequencyHz_) return true;
    const bool previouslyHealthy = pwmHealthy_;
    uint8_t previous[board::kChannelCount];
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        previous[ch] = percent_[ch];
        if (board::channelEnabled(ch)) setPercent(ch, 100);
    }
    const bool applied = configurePwmFrequency(hz);
    const bool restored = !applied && configurePwmFrequency(pwmFrequencyHz_);
    if (!applied && (!restored || !previouslyHealthy)) {
        latchPwmFault();
        return false;
    }
    if (applied) pwmFrequencyHz_ = hz;
    pwmHealthy_ = true;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        if (!board::channelEnabled(ch)) continue;
        setPercent(ch, previous[ch]);
        // Do not feed a mixed-frequency TACH sampling window to PID/stall logic.
        previousPulses_[ch] = tachPulseCount(ch);
        rpm_[ch] = 0;
        tachReliable_[ch] = false;
    }
    previousSampleMs_ = millis();
    return applied;
}

bool FanController::dcHardwareAvailable() const {
    return board::kDcSupplyPwmValidated;
}

bool FanController::canControl(uint8_t channel, uint8_t percent) const {
    if (!board::channelEnabled(channel) || percent > 100) return false;
    const Type type = configured_[channel];
    if (type != Type::TwoPin && type != Type::ThreePin)
        return false;
    // No physical high-side key has yet been qualified. Never emit partial DC power
    // until the hardware is bench-verified and the compile-time interlock is set.
    return percent == 100 || (dcHardwareAvailable() && pwmHealthy_);
}

bool FanController::setType(uint8_t channel, Type requested) {
    if (!board::channelEnabled(channel) ||
        (requested != Type::TwoPin && requested != Type::ThreePin)) return false;
    // A selection only specifies whether the fan has a TACH wire. No auto-detection.
    const Type old = configured_[channel];
    if (old != requested) {
        setPercent(channel, 100); // safe before accepting a different type
        configured_[channel] = requested;
        tachObserved_[channel] = false;
        tachReliable_[channel] = false;
        rpm_[channel] = 0;
        previousPulses_[channel] = tachPulseCount(channel);
    }
    return setPercent(channel, 100);
}

FanController::Type FanController::configuredType(uint8_t channel) const {
    return channel < board::kChannelCount ? configured_[channel] : Type::Unknown;
}
FanController::Type FanController::detectedType(uint8_t) const {
    // TACH cannot prove whether a motor is connected, or count physical contacts.
    return Type::Unknown;
}

bool FanController::hasRpmFeedback(uint8_t channel) const {
    return board::channelEnabled(channel) &&
        configured_[channel] == Type::ThreePin;
}

bool FanController::tachReliable(uint8_t channel) const {
    return channel < board::kChannelCount && hasRpmFeedback(channel) && tachReliable_[channel];
}

bool FanController::tachObserved(uint8_t channel) const {
    return channel < board::kChannelCount && hasRpmFeedback(channel) && tachObserved_[channel];
}

uint32_t FanController::tachPulseCount(uint8_t channel) const {
    if (channel >= board::kChannelCount) return 0;
    portENTER_CRITICAL(&tachMux_);
    const uint32_t pulses = tachPulses_[channel];
    portEXIT_CRITICAL(&tachMux_);
    return pulses;
}

bool FanController::setPercent(uint8_t channel, uint8_t percent) {
    if (!board::channelEnabled(channel) || percent > 100) return false;
    const bool permitted = canControl(channel, percent);
    // Fail safe: never apply a partial duty in DC mode without rated hardware.
    const uint8_t applied = permitted ? percent : 100;
    percent_[channel] = applied;
    const uint32_t duty = (static_cast<uint32_t>(applied) * 255U + 50U) / 100U;
    const uint32_t gpioDuty = board::kPwmDriverInverts ? 255U - duty : duty;
    ledcWrite(channel, gpioDuty);
    return permitted;
}

uint8_t FanController::getPercent(uint8_t channel) const {
    return channel < board::kChannelCount ? percent_[channel] : 0;
}
uint32_t FanController::getRpm(uint8_t channel) const {
    return channel < board::kChannelCount && hasRpmFeedback(channel) ? rpm_[channel] : 0;
}
bool FanController::setPulsesPerRevolution(uint8_t channel, uint8_t ppr) {
    if (channel >= board::kChannelCount || ppr == 0 || ppr > 12) return false;
    ppr_[channel] = ppr;
    return true;
}
uint8_t FanController::getPulsesPerRevolution(uint8_t channel) const {
    return channel < board::kChannelCount ? ppr_[channel] : 0;
}

void FanController::update(uint32_t nowMs) {
    const uint32_t elapsedMs = nowMs - previousSampleMs_;
    if (elapsedMs < board::kRpmUpdateMs) return;
    uint32_t currentPulses[board::kChannelCount];
    portENTER_CRITICAL(&tachMux_);
    for (uint8_t i = 0; i < board::kChannelCount; ++i)
        currentPulses[i] = tachPulses_[i];
    portEXIT_CRITICAL(&tachMux_);
    for (uint8_t i = 0; i < board::kChannelCount; ++i) {
        const uint32_t delta = currentPulses[i] - previousPulses_[i];
        previousPulses_[i] = currentPulses[i];
        const uint32_t candidate = static_cast<uint32_t>(
            (static_cast<uint64_t>(delta) * 60000ULL) /
            (static_cast<uint64_t>(elapsedMs) * ppr_[i]));
        // An interrupted supply may generate spurious TACH transitions.
        // This sanity guard catches obvious noise, but oscilloscope validation
        // is still required before closed-loop power modulation is enabled.
        tachReliable_[i] = hasRpmFeedback(i) && delta > 0 &&
                           candidate >= 60 && candidate <= board::kMaxValidRpm;
        if (tachReliable_[i]) tachObserved_[i] = true;
        rpm_[i] = tachReliable_[i] ? candidate : 0;
    }
    previousSampleMs_ = nowMs;
}
