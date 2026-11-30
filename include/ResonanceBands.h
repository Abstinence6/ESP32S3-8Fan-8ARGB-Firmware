#pragma once
#include <stdint.h>
namespace resonance {
struct Bands {
    uint16_t low1=0, high1=0, low2=0, high2=0;
};
inline bool validBand(uint16_t lo,uint16_t hi) {
    return (!lo&&!hi)||(lo>=60&&hi>=lo&&hi<=20000);
}
inline bool valid(const Bands& b) {
    return validBand(b.low1,b.high1)&&validBand(b.low2,b.high2)&&
        (!b.low1||!b.low2||b.high1<b.low2||b.high2<b.low1);
}
inline bool contains(const Bands& b,uint16_t rpm) {
    return (b.low1&&rpm>=b.low1&&rpm<=b.high1)||(b.low2&&rpm>=b.low2&&rpm<=b.high2);
}
inline uint16_t avoidRpm(const Bands& b,uint16_t rpm) {
    // At most two disjoint bands. Never reduce the requested cooling target.
    for(uint8_t i=0;i<2;++i) {
        if(b.low1&&rpm>=b.low1&&rpm<=b.high1)rpm=b.high1+1;
        if(b.low2&&rpm>=b.low2&&rpm<=b.high2)rpm=b.high2+1;
    }
    return rpm;
}
template<class RpmAt>
uint8_t avoidDuty(const Bands& b,uint8_t duty,RpmAt rpmAt) {
    if(!duty||duty>=100||!contains(b,rpmAt(duty)))return duty;
    // Nonmonotonic calibration is possible: do not select a lower RPM.
    const uint16_t minimum=avoidRpm(b,rpmAt(duty));
    for(uint16_t p=duty+1;p<100;++p) {
        const uint16_t rpm=rpmAt(static_cast<uint8_t>(p));
        if(rpm>=minimum&&!contains(b,rpm))return static_cast<uint8_t>(p);
    }
    return 100;
}
template<class RpmAt>
uint8_t rampDuty(const Bands& b,uint8_t current,uint8_t candidate,uint8_t target,RpmAt rpmAt) {
    if(!candidate||candidate==100||!contains(b,rpmAt(candidate)))return candidate;
    if(target<current) {
        // Cross the acoustic band in one control step; never below demand.
        for(uint16_t p=candidate;p>target;--p) {
            if(!contains(b,rpmAt(static_cast<uint8_t>(p))))return static_cast<uint8_t>(p);
        }
        return target; // already filtered by avoidDuty
    }
    return avoidDuty(b,candidate,rpmAt);
}
}
