#pragma once
#include "ArgbController.h"
#include "WebFaultReset.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

namespace readback {
constexpr unsigned kSchema = 1;
constexpr size_t kChannelCapacity = 768;

// Capture on the hardware-control task, never from the MQTT I/O worker.
// Negative numbers denote unavailable readings internally; zero is a value.
struct Fan {
    bool available = false, fault = false, resetAllowed = false;
    bool canSetAuto = false, canSetDuty = false, partialPwm = false, canSetRpm = false;
    int pwm = -1, rpm = -1, dutyRequest = -1, rpmRequest = -1, temp = -1, temp2 = -1;
    CoolingController::Mode mode = CoolingController::Mode::Auto;
    CoolingController::PumpState pumpState = CoolingController::PumpState::Off;
    uint16_t pumpMinRpm = 0;
    uint8_t pumpRunPwm = 0;
    const char* reason = "unavailable";
    const char* tempSource = nullptr;
    const char* temp2Source = nullptr;
};

inline Fan capture(const FanController& fans,const CoolingController& cooling,uint8_t ch,uint32_t now) {
    Fan f;
    if (!pinmap::fanEnabled(ch)) return f;
    f.available = true;
    f.mode = cooling.mode(ch);
    f.pwm = cooling.appliedPwm(ch);
    if (f.mode == CoolingController::Mode::Pump) {
        f.pumpState = cooling.pumpState(ch);
        f.pumpMinRpm = cooling.pumpMinRpm(ch);
        f.pumpRunPwm = cooling.pumpRunPwm(ch);
        if (f.pumpState != CoolingController::PumpState::Paused && fans.tachFresh(ch, now))
            f.rpm = static_cast<int>(fans.getRpm(ch));
    } else if (fans.tachReliable(ch)) f.rpm = static_cast<int>(fans.getRpm(ch));
    f.dutyRequest = cooling.manualDutyRequest(ch);
    f.rpmRequest = cooling.fixedRpmRequest(ch);
    if (cooling.temperatureFresh(ch,now)) {
        f.temp = cooling.temperature(ch);
        f.tempSource = cooling.temperatureSourceName(ch);
    }
    if (cooling.temperatureFresh(ch,now,true)) {
        f.temp2 = cooling.temperature(ch,true);
        f.temp2Source = cooling.temperatureSourceName(ch,true);
    }
    f.fault = cooling.faulted(ch);
    f.resetAllowed = webcontrol::faultResetEligibility(fans,cooling,ch) == webcontrol::FaultResetResult::Cleared;
    f.canSetAuto = cooling.canSetAuto(ch);
    f.canSetDuty = cooling.canSetManual(ch,100);
    f.partialPwm = cooling.canSetManual(ch,50);
    f.canSetRpm = cooling.canSetFixedRpm(ch);
    // Current observable guard or state, not a causal claim about the last PWM
    // write (e.g. regulation/ramping and incoming samples can straddle ticks).
    if (f.mode == CoolingController::Mode::Calibration) f.reason = "calibration";
    else if (!fans.pwmFrequency()) f.reason = "pwm_fault";
    else if (cooling.masterFansStopped() && !cooling.fanOutputRequestedEnabled())
        f.reason = cooling.pcStandby() ? "pc_standby" : "master_stop";
    else {
        f.reason = cooling.failSafeReason(ch,now);
        if (!strcmp(f.reason,"none")) {
            f.reason = cooling.spinupActive(ch,now) ? "spinup" :
                !cooling.fanOutputRequestedEnabled() ? "stop_blocked" : nullptr;
        }
    }
    return f;
}

inline const char* fanMode(CoolingController::Mode mode) {
    switch (mode) {
        case CoolingController::Mode::Auto: return "auto";
        case CoolingController::Mode::Manual: return "manual";
        case CoolingController::Mode::FixedRpm: return "rpm";
        case CoolingController::Mode::Calibration: return "calibration";
        case CoolingController::Mode::Pump: return "pump";
    }
    return "unknown";
}
inline const char* pumpState(CoolingController::PumpState state) {
    using State = CoolingController::PumpState;
    switch (state) {
        case State::Off: return "off";
        case State::Starting: return "starting";
        case State::Running: return "running";
        case State::Fault: return "fault";
        case State::Paused: return "paused";
        case State::ConfigFault: return "config_fault";
    }
    return "unknown";
}
inline const char* lightMode(ArgbController::Mode mode) {
    switch (mode) {
        case ArgbController::Mode::Off: return "OFF";
        case ArgbController::Mode::Solid: return "SOLID";
        case ArgbController::Mode::Rainbow: return "RAINBOW";
        case ArgbController::Mode::External: return "EXTERNAL";
        case ArgbController::Mode::Effect: return "EFFECT";
        case ArgbController::Mode::Reactive: return "REACTIVE";
        case ArgbController::Mode::Audio: return "AUDIO";
    }
    return "UNKNOWN";
}

// Bounded, checked JSON for the fixed firmware tokens and numeric fields here.
class Json {
public:
    Json(char* out,size_t capacity):out_(out),capacity_(capacity) {}
    void append(const char* fmt,...) {
        if (!ok_) return;
        va_list args;
        va_start(args,fmt);
        const int n = vsnprintf(out_+used_,capacity_-used_,fmt,args);
        va_end(args);
        if (n < 0 || static_cast<size_t>(n) >= capacity_-used_) { ok_ = false; return; }
        used_ += static_cast<size_t>(n);
    }
    void number(const char* key,int value) {
        if (value < 0) append(",\"%s\":null",key);
        else append(",\"%s\":%d",key,value);
    }
    void token(const char* key,const char* value) {
        if (value) append(",\"%s\":\"%s\"",key,value);
        else append(",\"%s\":null",key);
    }
    bool ok() const { return ok_; }
private:
    char* out_;
    size_t capacity_, used_=0;
    bool ok_=true;
};
inline const char* boolean(bool value) { return value ? "true" : "false"; }

inline void fanJson(Json& out,const Fan& f) {
    out.append("{\"available\":%s,\"fault\":%s,\"resetAllowed\":%s,\"canSetAuto\":%s,\"canSetDuty\":%s,\"partialPwm\":%s,\"canSetRpm\":%s",
        boolean(f.available),boolean(f.fault),boolean(f.resetAllowed),boolean(f.canSetAuto),
        boolean(f.canSetDuty),boolean(f.partialPwm),boolean(f.canSetRpm));
    out.token("mode",f.available ? fanMode(f.mode) : nullptr);
    out.number("pwm",f.pwm);
    out.number("rpm",f.rpm);
    out.number("dutyRequest",f.dutyRequest);
    out.number("rpmRequest",f.rpmRequest);
    out.number("temp",f.temp);
    out.number("temp2",f.temp2);
    out.token("reason",f.reason);
    out.token("tempSource",f.tempSource);
    out.token("temp2Source",f.temp2Source);
    if (f.mode == CoolingController::Mode::Pump) {
        out.token("pumpState",readback::pumpState(f.pumpState));
        out.number("pumpMinRpm",f.pumpMinRpm ? f.pumpMinRpm : -1);
        out.number("pumpRunPwm",f.pumpRunPwm ? f.pumpRunPwm : -1);
    }
    out.append("}");
}
inline void lightJson(Json& out,const ArgbController& leds,uint8_t ch) {
    const bool available = pinmap::argbEnabled(ch);
    const auto mode = leds.getMode(ch);
    out.append("{\"available\":%s,\"outputEnabled\":%s",boolean(available),
        boolean(available && leds.lightingOutputEnabled() && mode != ArgbController::Mode::Off));
    out.token("mode",available ? lightMode(mode) : nullptr);
    out.number("brightness",available ? leds.getBrightness(ch) : -1);
    out.number("pattern",available ? leds.effect(ch).pattern : -1);
    out.number("group",available ? leds.groupOwner(ch) : -1);
    uint8_t r=0,g=0,b=0;
    if (leds.solidColor(ch,r,g,b)) out.append(",\"solidColor\":[%u,%u,%u]",unsigned(r),unsigned(g),unsigned(b));
    else out.append(",\"solidColor\":null");
    out.append("}");
}
inline void groupJson(Json& out,const ArgbController& leds,uint8_t slot) {
    const auto& g = leds.group(slot);
    const uint8_t mask = leds.groupActiveMask(slot);
    out.append("{\"configured\":%s,\"outputEnabled\":%s,\"fullActive\":%s,\"mask\":%u,\"pattern\":%u,\"brightness\":%u,\"speed\":%u}",
        boolean(argbeffects::validGroup(g)),boolean(mask && leds.lightingOutputEnabled()),
        boolean(leds.fullGroupActive(slot)),unsigned(mask),unsigned(g.scene.pattern),
        unsigned(g.scene.brightness),unsigned(g.scene.speed));
}
inline bool channelJson(char* output,size_t capacity,const Fan& f,const ArgbController& leds,uint8_t ch,uint32_t now) {
    Json out(output,capacity);
    out.append("{\"schema\":%u,\"channel\":%u,\"uptimeMs\":%lu,\"fan\":",kSchema,unsigned(ch)+1,static_cast<unsigned long>(now));
    fanJson(out,f);
    out.append(",\"light\":");
    lightJson(out,leds,ch);
    out.append(",\"group\":");
    groupJson(out,leds,ch+1);
    out.append("}");
    return out.ok();
}
inline bool dashboardJson(char* output,size_t capacity,const FanController& fans,
                          const CoolingController& cooling,const ArgbController& leds,
                          const char* release,uint32_t now) {
    Json out(output,capacity);
    out.append("{\"schema\":%u,\"release\":\"%s\",\"uptime\":%lu,\"uptimeMs\":%lu,\"pwmFrequency\":%lu,\"dcReady\":%s,\"lightingOutputEnabled\":%s,\"fans\":[",
        kSchema,release,static_cast<unsigned long>(now/1000U),static_cast<unsigned long>(now),
        static_cast<unsigned long>(fans.pwmFrequency()),boolean(fans.dcHardwareAvailable()),boolean(leds.lightingOutputEnabled()));
    for (uint8_t ch=0;ch<board::kChannelCount;++ch) {
        if (ch) out.append(",");
        fanJson(out,capture(fans,cooling,ch,now));
    }
    out.append("],\"lights\":[");
    for (uint8_t ch=0;ch<board::kChannelCount;++ch) {
        if (ch) out.append(",");
        lightJson(out,leds,ch);
    }
    out.append("],\"groups\":[");
    for (uint8_t slot=1;slot<=board::kChannelCount;++slot) {
        if (slot>1) out.append(",");
        groupJson(out,leds,slot);
    }
    out.append("],\"faultHistory\":[");
    for (uint8_t i=0;i<cooling.faultCount();++i) {
        const auto f=cooling.faultAt(i);
        out.append("%s{\"channel\":%u,\"code\":%u,\"uptime\":%lu}",i?",":"",unsigned(f.channel),unsigned(f.code),static_cast<unsigned long>(f.uptimeSeconds));
    }
    out.append("]}");
    return out.ok();
}
}
