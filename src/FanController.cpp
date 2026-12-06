#include "FanController.h"
#include "PinMapSettings.h"
#include <soc/ledc_reg.h>
#include <stdint.h>

namespace {
// ESP32-S3 LEDC has eight fractional divider bits (ESP-IDF 4.4.7
// LEDC_LL_FRACTIONAL_BITS). Its low-level C header is not C++ compatible.
constexpr uint8_t kPwmDividerFractionBits = 8;
constexpr uint32_t kPwmDividerMinimum = 1U << kPwmDividerFractionBits;
uint64_t scaledPwmClock() {
    // Arduino-ESP32 2.0.17 uses LEDC_USE_XTAL_CLK on this ESP32-S3 target.
    return (static_cast<uint64_t>(getXtalFrequencyMhz()) * 1000000ULL)
           << kPwmDividerFractionBits;
}
}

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
    if (!pwmFrequencySupported(pwmFrequencyHz_)) return false;
    for (uint8_t i = 0; i < board::kChannelCount; ++i) {
        configured_[i] = static_cast<Type>(board::kDefaultFanType);
        tachObserved_[i] = false;
        if (!pinmap::fanEnabled(i)) {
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
        if (!pinmap::fanEnabled(i)) continue; // Never touch GPIO36.
        pinMode(pinmap::tachPin(i), INPUT_PULLUP);
        attachInterruptArg(digitalPinToInterrupt(pinmap::tachPin(i)), tachInterrupt,
                           reinterpret_cast<void*>(static_cast<uintptr_t>(i)), FALLING);
    }
    previousSampleMs_ = millis();
    sampleDurationMs_ = 0;
    pwmInitialized_ = true;
    pwmHealthy_ = true;
    return true;
}

uint32_t FanController::minPwmFrequency() {
    if (board::kLc25) return pwmFrequencySupported(25000) ? 25000 : 0;
    const uint64_t clock = scaledPwmClock();
    if (!clock) return 0;
    const uint64_t precision = 1ULL << board::kFanPwmResolutionBits;
    // round(clock / (hz * precision)) <= the largest hardware divider.
    return static_cast<uint32_t>((2ULL * clock) /
        ((2ULL * LEDC_CLK_DIV_LSTIMER0_V + 1ULL) * precision) + 1ULL);
}

uint32_t FanController::maxPwmFrequency() {
    if (board::kLc25) return pwmFrequencySupported(25000) ? 25000 : 0;
    const uint64_t precision = 1ULL << board::kFanPwmResolutionBits;
    // A request may round to the minimum divider even just above the exact
    // maximum output frequency. Advertise the accepted REQUEST range.
    return static_cast<uint32_t>((2ULL * scaledPwmClock()) /
        ((2ULL * kPwmDividerMinimum - 1ULL) * precision));
}

bool FanController::pwmFrequencySupported(uint32_t hz) {
    // This is also checked when restoring NVS and accepting serial/network
    // commands. LEDC capability alone does not qualify the LC power filter.
    if (board::kLc25 && hz != 25000) return false;
    const uint64_t clock = scaledPwmClock();
    if (!hz || !clock) return false;
    const uint64_t denominator = static_cast<uint64_t>(hz) << board::kFanPwmResolutionBits;
    // Match ESP-IDF 4.4.7 ledc_calculate_divisor/LEDC_IS_DIV_INVALID, using
    // 64-bit arithmetic so even UINT32_MAX cannot overflow hz * precision.
    const uint64_t divider = (clock + denominator / 2ULL) / denominator;
    return divider >= kPwmDividerMinimum && divider <= LEDC_CLK_DIV_LSTIMER0_V;
}

bool FanController::configurePwmFrequency(uint32_t hz) {
    bool ok = true;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        if (!pinmap::fanEnabled(ch)) continue;
        // Reconfigure all enabled channels, including both halves of each
        // shared timer. Keep their existing GPIO attachments and 8-bit duty.
        if (ledcSetup(ch, hz, board::kFanPwmResolutionBits) <= 0.0) ok = false;
    }
    return ok;
}

void FanController::latchPwmFault() {
    pwmHealthy_ = false;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        if (pinmap::fanEnabled(ch)) setPercent(ch, 100);
}

bool FanController::setPwmFrequency(uint32_t hz) {
    if (!pwmInitialized_ || !pwmFrequencySupported(hz)) return false;
    if (pwmHealthy_ && hz == pwmFrequencyHz_) return true;
    const bool previouslyHealthy = pwmHealthy_;
    uint8_t previous[board::kChannelCount];
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        previous[ch] = percent_[ch];
        if (pinmap::fanEnabled(ch)) setPercent(ch, 100);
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
        if (!pinmap::fanEnabled(ch)) continue;
        setPercent(ch, previous[ch]);
        // Do not feed a mixed-frequency TACH sampling window to PID/stall logic.
        previousPulses_[ch] = tachPulseCount(ch);
        rpm_[ch] = 0;
        tachReliable_[ch] = false;
    }
    previousSampleMs_ = millis();
    sampleDurationMs_ = 0;
    return applied;
}

bool FanController::dcHardwareAvailable() const {
    return board::kDcSupplyPwmValidated;
}

bool FanController::canControl(uint8_t channel, uint8_t percent) const {
    if (!pinmap::fanEnabled(channel) || percent > 100) return false;
    const Type type = configured_[channel];
    if (type != Type::TwoPin && type != Type::ThreePin)
        return false;
    // No physical high-side key has yet been qualified. Never emit partial DC power
    // until the hardware is bench-verified and the compile-time interlock is set.
    return percent == 100 || (dcHardwareAvailable() && pwmHealthy_);
}

bool FanController::setType(uint8_t channel, Type requested) {
    if (!pinmap::fanEnabled(channel) ||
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
    return pinmap::fanEnabled(channel) &&
        configured_[channel] == Type::ThreePin;
}

bool FanController::tachReliable(uint8_t channel) const {
    return channel < board::kChannelCount && hasRpmFeedback(channel) && tachReliable_[channel];
}

bool FanController::tachFresh(uint8_t channel, uint32_t nowMs) const {
    return tachReliable(channel) && sampleDurationMs_ &&
        sampleDurationMs_ <= 2U * board::kRpmUpdateMs &&
        nowMs - previousSampleMs_ < 2U * board::kRpmUpdateMs;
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
    if (!pinmap::fanEnabled(channel) || percent > 100) return false;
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
        const uint64_t candidate = (static_cast<uint64_t>(delta) * 60000ULL) /
            (static_cast<uint64_t>(elapsedMs) * ppr_[i]);
        // An interrupted supply may generate spurious TACH transitions.
        // This sanity guard catches obvious noise, but oscilloscope validation
        // is still required before closed-loop power modulation is enabled.
        tachReliable_[i] = hasRpmFeedback(i) && delta > 0 &&
                           candidate >= board::kMinValidRpm && candidate <= board::kMaxValidRpm;
        if (tachReliable_[i]) tachObserved_[i] = true;
        rpm_[i] = tachReliable_[i] ? candidate : 0;
    }
    previousSampleMs_ = nowMs;
    sampleDurationMs_ = elapsedMs;
}
