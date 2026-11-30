#pragma once
#include <Arduino.h>

// Opt-in PC case-power interface. Never drives a motherboard header high.
// External isolated/open-collector hardware is recommended for PWR_SW and PLED.
class PcPowerController {
public:
    enum class State : uint8_t { Unknown, Off, On };
    enum class Action : uint8_t { On, Off, ForceOff };
    bool begin();
    bool begin(uint8_t powerPin, uint8_t sensePin);
    void update(uint32_t nowMs);
    bool request(Action action, uint32_t nowMs);
    State state() const { return state_; }
    bool busy() const { return pressing_; }
    bool enabled() const { return enabled_; }
    // Longer low qualification for shutdown than for the HA PC status.
    // A high sample immediately revokes OFF, even before ON debounce.
    bool standbyOff(uint32_t nowMs) const {
        return enabled_&&candidateKnown_&&!candidateHigh_&&state_==State::Off&&
            nowMs-candidateSince_>=5000U;
    }
    const char* stateText() const;
private:
    void release();
    uint8_t powerPin_ = 0;
    uint8_t sensePin_ = 0;
    bool enabled_ = false;
    bool pressing_ = false;
    bool candidateHigh_ = false;
    bool candidateKnown_ = false;
    State state_ = State::Unknown;
    uint32_t candidateSince_ = 0;
    uint32_t pressStarted_ = 0;
    uint32_t pressDuration_ = 0;
    uint32_t lastRelease_ = 0;
    bool hadRelease_ = false;
};
