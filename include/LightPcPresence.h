#pragma once
#include <stdint.h>

namespace lightpresence {
constexpr uint32_t kTimeoutMs=30000;
enum class State : uint8_t { Unarmed, Alive, Absent };
enum class HostState : uint8_t { Unknown, Awake, Suspend, SessionEnd };
enum class Source : uint8_t { Light, Usb, Ping, UsbOrPing };
enum class Signal : uint8_t { Usb, Lan, Ping };
inline bool usesPing(Source source) {return source==Source::Ping||source==Source::UsbOrPing;}
struct Policy {
    bool enabled=true;
    uint32_t timeoutMs=kTimeoutMs;
    bool waitAtBoot=false,hostEvents=true,restoreStream=true;
    Source source=Source::Light;
    uint32_t address=0; // IPv4, most significant octet first
};
inline bool valid(const Policy& p) {
    if(p.source>Source::UsbOrPing)return false;
    if(usesPing(p.source)) {
        const auto ip=p.address;
        if((ip>>24)!=10&&(ip>>20)!=0xac1&&(ip>>16)!=0xc0a8)return false;
    } else if(p.address)return false;
    return p.timeoutMs>=5000U && p.timeoutMs<=600000U && p.timeoutMs%1000U==0;
}
inline const char* hostName(HostState s) {
    return s==HostState::Awake?"AWAKE":s==HostState::Suspend?"SUSPEND":
           s==HostState::SessionEnd?"SESSION_END":"UNKNOWN";
}
// Expiration latches until fresh accepted traffic. Host state is volatile and
// independent of motherboard PWR_LED. No timeout can infer why Windows stopped.
class Watchdog {
public:
    void begin(uint32_t now) {
        stamp_=hostAt_=now;host_=HostState::Unknown;hostSeen_=false;
        state_=policy_.enabled&&policy_.waitAtBoot?State::Absent:State::Unarmed;
    }
    const Policy& policy() const { return policy_; }
    void configure(const Policy& p,uint32_t now) {
        const bool previousEnabled=policy_.enabled&&policy_.source==p.source&&policy_.address==p.address;
        poll(now);policy_=p;
        if(!p.enabled)state_=State::Unarmed;
        else if(!previousEnabled) {stamp_=now;state_=p.waitAtBoot?State::Absent:State::Unarmed;}
        else if(state_==State::Unarmed&&p.waitAtBoot)state_=State::Absent;
        poll(now);
    }
    bool accepts(Signal signal) const {
        if(signal==Signal::Ping)return usesPing(policy_.source);
        if(policy_.source==Source::Light)return true;
        return signal==Signal::Usb && policy_.source!=Source::Ping;
    }
    void heartbeat(uint32_t now,Signal signal=Signal::Usb) {
        if(!accepts(signal))return;
        stamp_=now;
        state_=policy_.enabled?State::Alive:State::Unarmed;
    }
    void host(HostState s,uint32_t now) {
        host_=s;hostAt_=now;hostSeen_=true;
        if(s==HostState::Awake&&policy_.source==Source::Light)heartbeat(now);
        else if(blocked())state_=State::Absent;
    }
    HostState host() const {return host_;}
    uint32_t hostAgeMs(uint32_t now) const {return hostSeen_?now-hostAt_:0;}
    void poll(uint32_t now) {state_=state(now);}
    bool paused() const {return policy_.enabled&&(blocked()||state_==State::Absent);}
    State state(uint32_t now) const {
        if(!policy_.enabled)return State::Unarmed;
        if(blocked())return State::Absent;
        if(state_!=State::Alive)return state_;
        return now-stamp_>=policy_.timeoutMs?State::Absent:State::Alive;
    }
    uint32_t remainingMs(uint32_t now) const {
        return state(now)==State::Alive?policy_.timeoutMs-(now-stamp_):0;
    }
private:
    bool blocked() const {return policy_.hostEvents&&(host_==HostState::Suspend||host_==HostState::SessionEnd);}
    Policy policy_{};
    uint32_t stamp_=0,hostAt_=0;
    State state_=State::Unarmed;
    HostState host_=HostState::Unknown;
    bool hostSeen_=false;
};
inline const char* stateName(State state) {
    return state==State::Unarmed?"UNARMED":state==State::Alive?"ALIVE":"ABSENT";
}
}
