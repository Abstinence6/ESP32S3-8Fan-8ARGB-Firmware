#pragma once
#include <cstdint>

// No platform calls or callbacks here: one main-loop owner decides when the
// radio may start a new attempt. All durations are less than 2^31 ms.
namespace wifi_recovery {
enum class State { Disabled, Connecting, WaitIp, Connected, Backoff };
enum class Action { None, Connect, Disconnect };
class Recovery {
public:
    State state() const { return state_; }
    const char* name() const {
        switch (state_) {
        case State::Disabled: return "DISABLED";
        case State::Connecting: return "CONNECTING";
        case State::WaitIp: return "WAIT_IP";
        case State::Connected: return "CONNECTED";
        case State::Backoff: return "BACKOFF";
        }
        return "DISABLED";
    }
    Action enable(uint32_t now) {
        if (state_ != State::Disabled) return Action::None;
        failures_ = 0;
        return start(now);
    }
    Action replace(uint32_t now) {
        // Let deliberately requested disconnect events drain before beginning
        // a new SSID. Old GOT_IP events are ignored in BACKOFF.
        failures_ = 0;
        backoffMs_ = 250;
        state_ = State::Backoff;
        changedMs_ = now;
        return Action::Disconnect;
    }
    Action reconnect(uint32_t now) {
        // KEEP never fights the in-flight attempt or the backoff owner.
        return state_ == State::Disabled ? enable(now) : Action::None;
    }
    void disable() { state_ = State::Disabled; failures_ = 0; }
    void associated(uint32_t now) {
        if (state_ == State::Connecting) { state_ = State::WaitIp; changedMs_ = now; }
    }
    void gotIp(uint32_t now) {
        if (state_ == State::Connecting || state_ == State::WaitIp) {
            state_ = State::Connected;
            changedMs_ = now;
        }
    }
    void lostIp(uint32_t now) {
        if (state_ == State::Connected) {
            ++drops_;
            state_ = State::WaitIp;
            changedMs_ = now;
        }
    }
    void disconnected(uint32_t now, uint16_t reason) {
        if (state_ == State::Disabled || state_ == State::Backoff) return;
        reason_ = reason;
        if (state_ == State::Connected) ++drops_;
        fail(now);
    }
    Action poll(uint32_t now, bool hasIp) {
        if (state_ == State::Disabled) return Action::None;
        if (state_ == State::Backoff) {
            if (elapsed(now, changedMs_) >= backoffMs_) return start(now);
            return Action::None;
        }
        if (hasIp) {
            gotIp(now); // recovers a lost GOT_IP event
            if (elapsed(now, changedMs_) >= 30000U) failures_ = 0;
        } else if (state_ == State::Connected) {
            ++drops_; // status fallback if the disconnect event was dropped
            fail(now);
            return Action::Disconnect;
        } else if (elapsed(now, changedMs_) >= 15000U) {
            fail(now);
            return Action::Disconnect;
        }
        return Action::None;
    }
    uint32_t attempts() const { return attempts_; }
    uint32_t drops() const { return drops_; }
    uint16_t reason() const { return reason_; }
    uint32_t backoffMs() const { return backoffMs_; }
private:
    static uint32_t elapsed(uint32_t now, uint32_t since) { return now - since; }
    Action start(uint32_t now) {
        state_ = State::Connecting;
        changedMs_ = now;
        ++attempts_;
        return Action::Connect;
    }
    void fail(uint32_t now) {
        backoffMs_ = failures_ < 5U ? (1000U << failures_) : 30000U;
        if (backoffMs_ > 30000U) backoffMs_ = 30000U;
        if (failures_ < 5U) ++failures_;
        state_ = State::Backoff;
        changedMs_ = now;
    }
    State state_ = State::Disabled;
    uint32_t changedMs_ = 0, backoffMs_ = 0, attempts_ = 0, drops_ = 0;
    uint16_t reason_ = 0;
    uint8_t failures_ = 0;
};
}
