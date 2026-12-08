#pragma once
#include <stdint.h>

namespace lightpresence {
constexpr uint32_t kTimeoutMs=30000;
enum class State : uint8_t { Unarmed, Alive, Absent };

// Volatile PC traffic lease. Expiration latches until an accepted heartbeat
// or RGB frame, so millis() wrapping cannot wake an abandoned controller.
class Watchdog {
public:
    // Standalone lighting stays available until the first accepted PC contact.
    void begin(uint32_t now) { stamp_=now;state_=State::Unarmed; }
    void heartbeat(uint32_t now) { stamp_=now;state_=State::Alive; }
    void poll(uint32_t now) { state_=state(now); }
    bool paused() const { return state_==State::Absent; }
    State state(uint32_t now) const {
        if(state_!=State::Alive) return state_;
        return now-stamp_>=kTimeoutMs?State::Absent:State::Alive;
    }
    uint32_t remainingMs(uint32_t now) const {
        return state(now)==State::Alive?kTimeoutMs-(now-stamp_):0;
    }
private:
    uint32_t stamp_=0;
    State state_=State::Unarmed;
};

inline const char* stateName(State state) {
    return state==State::Unarmed?"UNARMED":state==State::Alive?"ALIVE":"ABSENT";
}
}
