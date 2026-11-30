#include "PcPowerController.h"
#include "PinMapSettings.h"

const char* PcPowerController::stateText() const {
    if (!enabled_) return "disabled";
    if (state_ == State::Unknown) return "unknown";
    return state_ == State::On ? "on" : "off";
}

void PcPowerController::release() {
    if (powerPin_) digitalWrite(powerPin_, HIGH); // open drain: high impedance
}

bool PcPowerController::begin() {
#if PC_POWER_ENABLED
    return begin(board::kPcPowerPin, board::kPcSensePin);
#else
    return begin(0, 0);
#endif
}

bool PcPowerController::begin(uint8_t powerPin, uint8_t sensePin) {
    if (enabled_) return false; // never reassign a live output
    if (!powerPin && !sensePin) return true;
    if (!powerPin || !sensePin || powerPin == sensePin ||
        !pinmap::allowedPcPin(powerPin, false) || !pinmap::allowedPcPin(sensePin, true)) return false;
    powerPin_ = powerPin;
    sensePin_ = sensePin;
    // Write HIGH before enabling the open-drain output: never pulse on boot.
    release();
    pinMode(powerPin_, OUTPUT_OPEN_DRAIN);
    release();
    pinMode(sensePin_, INPUT);
    enabled_ = true;
    candidateKnown_ = false;
    state_ = State::Unknown;
    update(millis());
    return true;
}

void PcPowerController::update(uint32_t nowMs) {
    if (!enabled_) return;
    const bool high = digitalRead(sensePin_) == HIGH;
    if (!candidateKnown_ || high != candidateHigh_) {
        candidateHigh_ = high;
        candidateSince_ = nowMs;
        candidateKnown_ = true;
    }
    // Match the ESPHome source's delayed_on=100ms, delayed_off=2s.
    if (nowMs - candidateSince_ >= (high ? 100U : 2000U))
        state_ = high ? State::On : State::Off;
    if (pressing_ && nowMs - pressStarted_ >= pressDuration_) {
        release();
        pressing_ = false;
        lastRelease_ = nowMs;
        hadRelease_ = true;
    }
}

bool PcPowerController::request(Action action, uint32_t nowMs) {
    update(nowMs);
    if (!enabled_ || pressing_ || state_ == State::Unknown ||
        (hadRelease_ && nowMs - lastRelease_ < 1000U)) return false;
    if (action == Action::On && state_ != State::Off) return false;
    if (action != Action::On && state_ != State::On) return false;
    pressDuration_ = action == Action::ForceOff ? 6000U : 300U;
    pressStarted_ = nowMs;
    pressing_ = true;
    digitalWrite(powerPin_, LOW);
    return true;
}
