#pragma once
#include <cstdint>

// Logic for a fixed-duration PC power pulse. The caller must schedule a
// one-shot release before asserting the active-low sink; failure must release it.
// The drive callback takes logical pressed/released, not an electrical level.
// A software timer is not protection against every MCU/firmware fault.
namespace lightpower {
constexpr uint32_t kPressMilliseconds = 500U;
// ACPI power-button override requires more than four seconds. Release remains
// timer-backed and bounded even if the host never changes its PWR_LED signal.
constexpr uint32_t kForceMilliseconds = 5000U;
enum class PulseResult { Started, Busy, Unavailable, TimerFailed };
class Pulse {
public:
    using Arm = bool (*)(uint32_t milliseconds, void* context);
    using Drive = void (*)(bool pressed, void* context);
    Pulse(Arm arm, Drive drive, void* context) : arm_(arm), drive_(drive), context_(context) {}
    PulseResult start(bool available, bool force) {
        if (!available) return PulseResult::Unavailable;
        if (active_) return PulseResult::Busy;
        active_ = true;
        if (!arm_(force ? kForceMilliseconds : kPressMilliseconds, context_)) {
            active_ = false;
            drive_(false, context_);
            return PulseResult::TimerFailed;
        }
        drive_(true, context_);
        return PulseResult::Started;
    }
    void release() { drive_(false, context_); active_ = false; }
    bool active() const { return active_; }
private:
    Arm arm_;
    Drive drive_;
    void* context_;
    bool active_ = false;
};
}
