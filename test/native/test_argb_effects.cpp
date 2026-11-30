#include <cassert>
#include <cstddef>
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
    // Spatial fields are independent of chain order and assign each LED
    // a coordinate; channel rotation only remaps the physical addresses.
    {
        argbeffects::Group g;
        g.count=2;g.channels[0]=1;g.channels[1]=2;
        g.layout=static_cast<uint8_t>(argbeffects::Layout::SpatialX);
        g.scene.pattern=1;g.scene.primary[0]=0;g.scene.secondary[0]=255;
        for(uint8_t i=0;i<8;++i){g.xy[i][0]=100;g.xy[i][1]=200;}
        g.xy[1][0]=400;
        uint16_t counts[8]={12,12,12,12,12,12,12,12};
        uint8_t a[36]={},b[36]={},c[36]={};
        assert(argbeffects::validGroup(g));
        argbeffects::renderGroup(g,counts,1,0,a);
        argbeffects::renderGroup(g,counts,2,0,b);
        assert(a[0]<b[0] && a[9]>a[27]);
        g.channels[0]=2;g.channels[1]=1;
        argbeffects::renderGroup(g,counts,1,0,c);
        for(uint8_t i=0;i<36;++i)assert(a[i]==c[i]);
        g.rotation[0]=90;
        argbeffects::renderGroup(g,counts,1,0,c);
        for(uint8_t i=0;i<12;++i)assert(c[i*3]==a[((i+3)%12)*3]);
        g.xy[0][0]=200;
        argbeffects::renderGroup(g,counts,1,0,c);
        assert(c[0]>a[0]);
        g.xy[0][0]=0;assert(!argbeffects::validGroup(g));g.xy[0][0]=200;
        for(uint8_t layout=8;layout<=argbeffects::kMaxLayout;++layout) {
            g.layout=layout;
            assert(argbeffects::validGroup(g));
            for(uint8_t pattern=1;pattern<=argbeffects::kPatternCount;++pattern) {
                g.scene.pattern=pattern;
                argbeffects::renderGroup(g,counts,1,1400,c);
                if(layout<argbeffects::kFirstSpatialLayout)
                    for(uint8_t i=1;i<12;++i)for(uint8_t k=0;k<3;++k)assert(c[i*3+k]==c[k]);
            }
        }
    }
    // The added modes must be time-varying, deterministic and bounded
    // for the complete maximum virtual chain. Keep NVS IDs 1..18 stable.
    {
        static_assert(argbeffects::kPatternCount==30,"pattern catalog");
        static_assert(argbeffects::kMaxLayout==24,"geometry catalog");
        argbeffects::Scene s;
        for(uint8_t pattern=19;pattern<=argbeffects::kPatternCount;++pattern) {
            s.pattern=pattern;
            bool animated=false;
            for(uint16_t p=0;p<256;++p) {
                uint8_t a[3]={},b[3]={},c[3]={};
                argbeffects::sample(s,p,256,0,a);
                argbeffects::sample(s,p,256,0,b);
                assert(a[0]==b[0] && a[1]==b[1] && a[2]==b[2]);
                argbeffects::sample(s,p,256,1760,c);
                animated|=a[0]!=c[0]||a[1]!=c[1]||a[2]!=c[2];
            }
            assert(animated);
        }
        argbeffects::Group g;
        g.channels[0]=1;g.channels[1]=2;g.count=2;g.scene.pattern=1;
        for(uint8_t i=0;i<8;++i){g.xy[i][0]=100+i*40;g.xy[i][1]=200;}
        const uint16_t counts[8]={30,30,30,30,30,30,30,30};
        for(uint8_t layout=23;layout<=24;++layout) {
            g.layout=layout;
            uint8_t a[90]={},b[90]={},c[90]={};
            assert(argbeffects::validGroup(g));
            argbeffects::renderGroup(g,counts,1,0,a);
            argbeffects::renderGroup(g,counts,1,3440,b);
            bool changed=false;
            for(uint8_t i=0;i<90;++i)changed|=a[i]!=b[i];
            assert(changed);
            g.channels[0]=2;g.channels[1]=1;
            argbeffects::renderGroup(g,counts,1,3440,c);
            for(uint8_t i=0;i<90;++i)assert(b[i]==c[i]);
        }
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
    group.layout=static_cast<uint8_t>(argbeffects::Layout::SpatialRadial);
    for(uint8_t i=0;i<8;++i){group.xy[i][0]=100+i*40;group.xy[i][1]=200;}
    assert(fallback.setGroup(1,group,1200));
    assert(fallback.saveGroup(1,true));
    ArgbController restored;
    assert(restored.begin());
    assert(restored.groupActiveMask(1)==3);
    assert(restored.group(1).rotation[0]==90);
    assert(restored.group(1).layout==group.layout);
    assert(restored.group(1).xy[1][0]==140);
    assert(restored.group(1).xy[1][1]==200);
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
    // Recreate the original v1 NVS ABI and ensure explicit migration keeps
    // the old effect, channel order, rotation, and boot preference.
    struct OldStore {
        uint32_t magic=0x47525031UL;
        argbeffects::LegacyGroup groups[8]={};
        uint8_t boot=0;
        uint32_t crc=0;
    } old={};
    old.groups[2].count=1;old.groups[2].channels[0]=4;
    old.groups[2].rotation[3]=135;old.groups[2].scene.pattern=7;
    old.boot=1U<<2;
    old.crc=2166136261UL;
    const auto* raw=reinterpret_cast<const uint8_t*>(&old);
    for(size_t i=0;i<offsetof(OldStore,crc);++i){old.crc^=raw[i];old.crc*=16777619UL;}
    assert(prefs.putBytes("groups",&old,sizeof(old))==sizeof(old));
    const size_t oldWrites=Preferences::writeCount();
    ArgbController migrated;
    assert(migrated.begin());
    assert(Preferences::writeCount()==oldWrites);
    assert(migrated.groupActiveMask(3)==8 && migrated.groupBoot(3));
    assert(migrated.group(3).rotation[3]==135 && migrated.group(3).scene.pattern==7);
    assert(migrated.saveGroup(3,true));
    assert(Preferences::writeCount()==oldWrites+1);
    ArgbController migratedAgain;
    assert(migratedAgain.begin());
    assert(migratedAgain.groupActiveMask(3)==8 && migratedAgain.group(3).rotation[3]==135);
    std::cout << "PASS: native ARGB effects, groups, rotation, NVS and safety overlay\n";
}
