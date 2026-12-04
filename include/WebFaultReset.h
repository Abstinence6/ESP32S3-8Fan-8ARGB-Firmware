#pragma once
#include "CoolingController.h"
#include "PinMapSettings.h"

namespace webcontrol {
enum class FaultResetResult {Unavailable, NotFaulted, Blocked, Unconfirmed, Cleared};

// Called only in the hardware control loop. Use the same preflight for the
// dashboard and again when the request executes, never trusting browser state.
inline FaultResetResult faultResetEligibility(const FanController& fans,const CoolingController& cooling,uint8_t ch) {
    if(ch>=board::kChannelCount||!pinmap::fanEnabled(ch)||!fans.canControl(ch,100))return FaultResetResult::Unavailable;
    if(!cooling.faulted(ch))return FaultResetResult::NotFaulted;
    // clearFault commands a 100% spin-up. Do not wake a paused output or
    // interfere with calibration; thermal protection stays authoritative.
    if(!cooling.fanOutputRequestedEnabled()||cooling.calibrationActive())return FaultResetResult::Blocked;
    return FaultResetResult::Cleared;
}

inline FaultResetResult resetFanFault(const FanController& fans,CoolingController& cooling,uint8_t channel) {
    if(!channel||channel>board::kChannelCount)return FaultResetResult::Unavailable;
    const uint8_t ch=channel-1;
    const auto eligible=faultResetEligibility(fans,cooling,ch);
    if(eligible!=FaultResetResult::Cleared)return eligible;
    if(!cooling.clearFault(ch)||cooling.faulted(ch)||cooling.appliedPwm(ch)!=100)return FaultResetResult::Unconfirmed;
    return FaultResetResult::Cleared;
}
}