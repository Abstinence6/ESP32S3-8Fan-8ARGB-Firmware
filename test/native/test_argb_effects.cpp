#include <cassert>
#include <iostream>
#include "Arduino.h"
#include "Preferences.h"
#include "ArgbController.h"

int main() {
    // Regression: continuous per-pixel sequencing across arbitrary channel
    // order, unequal lengths, a virtual gap and both reversal mechanisms.
    {
        argbeffects::Group chain;
        chain.count=3;
        chain.channels[0]=6; chain.channels[1]=3; chain.channels[2]=7;
        chain.layout=static_cast<uint8_t>(argbeffects::Layout::Strip);
        chain.gap=3;
        chain.rotation[5]=90;
        chain.reverseMask=1U<<2;
        uint16_t counts[8]={12,12,24,12,12,12,36,12};
        constexpr uint16_t total=78;
        for(uint8_t direction=0;direction<=1;++direction) {
            chain.scene.direction=direction;
            for(uint8_t pattern=1;pattern<=argbeffects::kPatternCount;++pattern) {
                chain.scene.pattern=pattern;
                for(uint32_t t : {0U, 40U, 320U, 1680U, 7200U}) {
                    uint8_t full[total*3]={};
                    for(uint16_t i=0;i<total;++i)
                        argbeffects::sample(chain.scene,i,total,t,full+i*3);
                    for(uint8_t ch : {6,3,7}) {
                        uint8_t actual[36*3]={};
                        argbeffects::renderGroup(chain,counts,ch,t,actual);
                        for(uint16_t i=0;i<counts[ch-1];++i) {
                            const uint16_t p=ch==6?(i+3)%12:
                                ch==3?15+23-i:42+i;
                            for(uint8_t k=0;k<3;++k)
                                assert(actual[i*3+k]==full[p*3+k]);
                        }
                    }
                }
            }
        }
        // The historical layout ID 3 remains ring-level, not per-pixel.
        chain.layout=static_cast<uint8_t>(argbeffects::Layout::Sequential);
        chain.scene.pattern=1;
        uint8_t ring[24*3]={};
        argbeffects::renderGroup(chain,counts,3,0,ring);
        for(uint16_t i=1;i<24;++i)
            for(uint8_t k=0;k<3;++k) assert(ring[i*3+k]==ring[k]);
    }
    ArgbController leds;
    assert(leds.begin());
    assert(leds.getMode(0) == ArgbController::Mode::Off);
    const size_t before = Preferences::writeCount();
    auto scene = argbeffects::defaults();
    scene.pattern = static_cast<uint8_t>(argbeffects::Pattern::Wave);
    scene.speed = 7;
    assert(leds.setEffect(0, scene));
    assert(leds.getMode(0) == ArgbController::Mode::Effect);
    for (uint32_t t = 40; t <= 500; t += 40) leds.update(t);
    assert(Preferences::writeCount() == before);
    assert(leds.estimatedLimitedCurrent() <= leds.powerBudget());
    leds.setSafetyWarning(0, 2);
    leds.update(1000);
    assert(leds.safetyWarning(0) == 2);
    assert(leds.estimatedLimitedCurrent() <= leds.powerBudget());
    assert(leds.setEffectBoot(0, false));
    assert(leds.saveEffects());
    assert(Preferences::writeCount() == before + 1);
    assert(leds.saveEffects());
    assert(Preferences::writeCount() == before + 1);
    ArgbController restarted;
    assert(restarted.begin());
    assert(restarted.getMode(0) == ArgbController::Mode::Off);
    assert(restarted.effect(0).pattern == scene.pattern);
    assert(restarted.startEffect(0));
    assert(restarted.getMode(0) == ArgbController::Mode::Effect);
    assert(restarted.setEffectBoot(0, true));
    assert(restarted.saveEffects());
    ArgbController optIn;
    assert(optIn.begin());
    assert(optIn.getMode(0) == ArgbController::Mode::Effect);
    assert(optIn.getMode(1) == ArgbController::Mode::Off);
    const uint8_t pixel[3] = {255,0,0};
    assert(optIn.setPixels(0, pixel, 1));
    assert(optIn.getMode(0) == ArgbController::Mode::External);
    optIn.update(5000);
    assert(optIn.getMode(0) == ArgbController::Mode::Off);
    Preferences prefs;
    assert(prefs.begin("argb-v4", false));
    const char corrupt[3] = {'b','a','d'};
    assert(prefs.putBytes("effects", corrupt, sizeof(corrupt)) == sizeof(corrupt));
    ArgbController fallback;
    assert(fallback.begin());
    assert(fallback.getMode(0) == ArgbController::Mode::Off);
    // Ordered group samples match one continuous virtual chain, including
    // uneven pixel counts and per-ring rotation.
    argbeffects::Group group;
    group.count=2;group.channels[0]=1;group.channels[1]=2;
    group.scene.pattern=1;
    group.scene.primary[0]=0;group.scene.secondary[0]=255;
    uint16_t counts[8]={4,6,0,0,0,0,0,0};
    uint8_t a[12]={},b[18]={},full[30]={};
    argbeffects::renderGroup(group,counts,1,0,a);
    argbeffects::renderGroup(group,counts,2,0,b);
    argbeffects::render(group.scene,10,0,full);
    for(unsigned i=0;i<12;++i) assert(a[i]==full[i]);
    for(unsigned i=0;i<18;++i) assert(b[i]==full[i+12]);
    group.rotation[0]=90;
    argbeffects::renderGroup(group,counts,1,0,a);
    assert(a[0]==full[3]);
    assert(fallback.setGroup(1,group,1200));
    assert(fallback.groupActiveMask(1)==3);
    assert(!fallback.setGroup(2,group));
    for(uint8_t pattern=1;pattern<=argbeffects::kPatternCount;++pattern) {
        group.scene.pattern=pattern;
        assert(fallback.setGroup(1,group,1200));
        fallback.update(6000U+pattern*40U);
        assert(fallback.estimatedLimitedCurrent()<=fallback.powerBudget());
    }
    assert(fallback.saveGroup(1,true));
    ArgbController restored;
    assert(restored.begin());
    assert(restored.groupActiveMask(1)==3);
    assert(restored.group(1).rotation[0]==90);
    const size_t writes=Preferences::writeCount();
    auto game=argbeffects::defaults();game.pattern=5;game.brightness=100;
    assert(restored.setGameScene(1,game,7000));
    assert(restored.getBrightness(0)==100);
    assert(restored.keepGameScene(1,7500));
    restored.update(16000);
    assert(restored.getBrightness(0)==restored.group(1).scene.brightness);
    assert(Preferences::writeCount()==writes);
    assert(restored.setSolid(0,1,2,3));
    assert(restored.groupActiveMask(1)==2);
    assert(restored.stopGroup(1));
    assert(restored.groupActiveMask(1)==0);
    std::cout << "PASS: native ARGB effects, groups, rotation, NVS and safety overlay\n";
}
