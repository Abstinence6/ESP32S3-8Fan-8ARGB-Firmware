#pragma once
#include "ArgbController.h"

namespace lightargb {
inline void group(Stream& out, const ArgbController& leds, uint8_t slot) {
    const auto& g=leds.group(slot);
    out.print(F("FXGROUP ID="));out.print(slot);
    out.print(F(" ACTIVE="));out.print(leds.groupActiveMask(slot));
    out.print(F(" BOOT="));out.print(leds.groupBoot(slot)?1:0);
    out.print(F(" LAYOUT="));out.print(g.layout);
    out.print(F(" GAP="));out.print(g.gap);
    out.print(F(" REVERSE="));out.print(g.reverseMask);
    out.print(F(" MODE="));out.print(g.scene.pattern);
    out.print(F(" SPEED="));out.print(g.scene.speed);
    out.print(F(" BRIGHT="));out.print(g.scene.brightness);
    out.print(F(" DIR="));out.print(g.scene.direction);
    out.print(F(" R1="));out.print(g.scene.primary[0]);out.print(",");out.print(g.scene.primary[1]);out.print(",");out.print(g.scene.primary[2]);
    out.print(F(" R2="));out.print(g.scene.secondary[0]);out.print(",");out.print(g.scene.secondary[1]);out.print(",");out.print(g.scene.secondary[2]);
    out.print(F(" CHANNELS="));
    for(uint8_t i=0;i<g.count;++i) {if(i) out.print(",");out.print(g.channels[i]);}
    out.print(F(" ANGLES="));
    for(uint8_t i=0;i<8;++i) {if(i) out.print(",");out.print(g.rotation[i]);}
    if(argbeffects::spatial(g.layout)) {
        out.print(F(" XY="));
        for(uint8_t i=0;i<8;++i) {
            if(i)out.print(",");
            out.print(g.xy[i][0]);out.print(",");out.print(g.xy[i][1]);
        }
    }
    out.println("");
}

inline void effect(Stream& out, const ArgbController& leds, uint8_t channel) {
            const auto& cfg = leds.effect(channel - 1);
            out.print(F("FX CH=")); out.print(channel);
            out.print(F(" MODE=")); out.print(cfg.pattern);
            out.print(F(" R1=")); out.print(cfg.primary[0]);
            out.print(F(",")); out.print(cfg.primary[1]);
            out.print(F(",")); out.print(cfg.primary[2]);
            out.print(F(" R2=")); out.print(cfg.secondary[0]);
            out.print(F(",")); out.print(cfg.secondary[1]);
            out.print(F(",")); out.print(cfg.secondary[2]);
            out.print(F(" SPEED=")); out.print(cfg.speed);
            out.print(F(" BRIGHT=")); out.print(cfg.brightness);
            out.print(F(" DIR=")); out.print(cfg.direction);
            out.print(F(" BOOT=")); out.print(leds.effectBoot(channel - 1) ? 1 : 0);
            out.print(F(" ACTIVE=")); out.print(leds.getMode(channel - 1) == ArgbController::Mode::Effect && !leds.groupOwner(channel-1) ? 1 : 0);
            out.print(F(" GROUP="));out.print(leds.groupOwner(channel-1));
    #ifdef FANARGB_LIGHT_C6
            out.print(F(" SAVED="));out.print(leds.effectSaved(channel-1)?1:0);
    #endif
            out.println("");
}

inline void strip(Stream& out, const ArgbController& leds, uint8_t channel) {
    const uint8_t ch = channel - 1;
    out.print(F("STRIPCFG CH=")); out.print(channel);
    out.print(F(" LEDS=")); out.print(leds.pixelCount(ch));
    out.print(F(" REVERSE=")); out.print(leds.isReversed(ch) ? 1 : 0);
    out.print(F(" BRIGHT=")); out.println(leds.getStoredBrightness(ch));
}

inline void budget(Stream& out, const ArgbController& leds) {
    out.print(F("ARGBSTATUS LIMIT_MA=")); out.print(leds.powerBudget());
    out.print(F(" REQUESTED_MA=")); out.print(leds.estimatedFullCurrent());
    out.print(F(" LIMITED_MA=")); out.println(leds.estimatedLimitedCurrent());
}

#ifdef FANARGB_LIGHT_C6
inline void pcPresence(Stream& out,const ArgbController& leds,uint32_t now) {
    out.print(F("PCPRESENCE STATE="));out.print(lightpresence::stateName(leds.pcPresenceState(now)));
    out.print(F(" TIMEOUT_MS="));out.print(leds.pcPolicy().timeoutMs);
    out.print(F(" REMAIN_MS="));out.println(leds.pcPresenceRemainingMs(now));
}

inline void fanLeds(Stream& out,const ArgbController& leds,uint8_t channel) {
    const auto fan=leds.fanGeometry(channel-1);
    out.print(F("FANLED CH="));out.print(channel);
    out.print(F(" RING="));out.print(fan.ring);
    out.print(F(" HUB="));out.print(fan.hub);
    out.print(F(" LEDS="));out.println(leds.pixelCount(channel-1));
}
#endif

}
