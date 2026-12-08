#pragma once
#include <cstdint>

namespace lightpower {
enum class Polarity : uint8_t { None, High, Low };
enum class State : uint8_t { Unknown, Off, On };
enum class Command : uint8_t { On, Off, ForceOff };
enum class Result : uint8_t { Started, NoChange, Unavailable, Busy, Repeated, TimerFailed };
struct Status {
    State state = State::Unknown;
    bool configured = false, available = false, busy = false, forceAvailable = false;
};

// A second identical request cannot become another button press while the
// motherboard still reports the same state. A failed soft shutdown may be
// escalated once with ForceOff; neither path retries on a timer or reconnect.
class CommandLatch {
public:
    void observe(State state) {
        if (state == State::Unknown || state == observed_) return;
        observed_ = state;
        shortAttempted_ = forceAttempted_ = false;
    }
    bool repeated(Command command) const {
        return command == Command::ForceOff ? forceAttempted_ : shortAttempted_;
    }
    void started(Command command) {
        if (command == Command::ForceOff) forceAttempted_ = true;
        else shortAttempted_ = true;
    }
private:
    State observed_ = State::Unknown;
    bool shortAttempted_ = false, forceAttempted_ = false;
};
}
