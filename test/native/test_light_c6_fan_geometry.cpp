#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <iostream>
#include <vector>
#include "Arduino.h"
#include "ArgbController.h"
#include "Preferences.h"
#include "seed_light_c6_pins.h"

static void expectFan(const ArgbController& controller,uint16_t count,uint16_t ring,uint16_t hub) {
    const auto fan=controller.fanGeometry(0);
    assert(controller.pixelCount(0)==count && fan.ring==ring && fan.hub==hub);
}

static void checkCoordinates() {
    using namespace argbeffects;
    float x=0,y=0;
    const FanGeometry fan{8,4};
    assert(fanSpatialPoint(0,12,fan,0,false,x,y) && std::abs(x)<0.0001f && y==-24);
    assert(fanSpatialPoint(2,12,fan,0,false,x,y) && std::abs(x-24)<0.0001f && std::abs(y)<0.0001f);
    assert(fanSpatialPoint(8,12,fan,0,false,x,y) && std::abs(x)<0.0001f && y==-kHubRadius);
    assert(fanSpatialPoint(9,12,fan,0,false,x,y) && std::abs(x-kHubRadius)<0.0001f && std::abs(y)<0.0001f);
    assert(fanSpatialPoint(0,12,fan,90,false,x,y) && std::abs(x-24)<0.0001f);
    assert(fanSpatialPoint(8,12,fan,90,false,x,y) && std::abs(x-kHubRadius)<0.0001f);
    // Reversing the local hub never sends it out to the outer ring.
    assert(fanSpatialPoint(8,12,fan,90,true,x,y) && std::abs(x)<0.0001f && std::abs(y-kHubRadius)<0.0001f);
    assert(fanSpatialPoint(0,4,{0,4},90,false,x,y) && std::abs(x-kHubRadius)<0.0001f);
    assert(fanSpatialPoint(0,1,{0,1},359,true,x,y) && y==-kHubRadius);
    assert(!fanSpatialPoint(12,12,fan,0,false,x,y));
    assert(!fanSpatialPoint(0,11,fan,0,false,x,y));
    assert(!fanSpatialPoint(0,12,fan,360,false,x,y));
    assert(!fanSpatialPoint(0,0,{},0,false,x,y));
    assert(!validFanGeometry({170,1},171));
    // Include every partition boundary and the maximum hardware count.
    for(uint16_t total : {1,2,12,30,170}) for(uint16_t ring=0;ring<=total;++ring) {
        const FanGeometry geometry{ring,static_cast<uint16_t>(total-ring)};
        for(uint16_t led=0;led<total;++led) for(bool reverse : {false,true}) {
            assert(fanSpatialPoint(led,total,geometry,137,reverse,x,y));
            const float radius=led<ring?kRingRadius:kHubRadius;
            assert(std::abs(std::sqrt(x*x+y*y)-radius)<0.0001f);
        }
    }
}

static argbeffects::Group spatialGroup() {
    argbeffects::Group g;
    g.count=1;g.channels[0]=1;g.layout=11;
    g.scene.primary[0]=g.scene.primary[1]=g.scene.primary[2]=0;
    g.scene.secondary[0]=g.scene.secondary[1]=g.scene.secondary[2]=255;
    g.scene.brightness=255;
    for(auto& xy:g.xy) {xy[0]=278;xy[1]=246;}
    return g;
}

static void checkRendering() {
    using namespace argbeffects;
    auto g=spatialGroup();
    uint16_t counts[8]={12};
    FanGeometry fans[8]={{8,4}};
    uint8_t actual[36]={},legacy[36]={},outer[36]={};
    renderGroup(g,counts,1,0,actual,fans);
    assert(actual[2*3]==139 && actual[9*3]==130);
    renderGroup(g,counts,1,0,legacy);
    assert(actual[9*3]!=legacy[9*3]);
    for(uint8_t layout=0;layout<=kLastSpatial2D;++layout) {
        g.layout=layout;
        for(uint16_t angle : {0,41,90,359}) for(uint8_t reverse : {0,1}) {
            g.rotation[0]=angle;g.reverseMask=reverse;
            for(uint8_t pattern=1;pattern<=kPatternCount;++pattern) {
                g.scene.pattern=pattern;
                fans[0]={12,0};
                renderGroup(g,counts,1,12345,legacy);
                renderGroup(g,counts,1,12345,outer,fans);
                assert(!std::memcmp(legacy,outer,sizeof(legacy)));
                fans[0]={8,4};
                renderGroup(g,counts,1,12345,actual,fans);
                if(!spatial(layout)) assert(!std::memcmp(legacy,actual,sizeof(legacy)));
            }
        }
    }
    // The optimized renderer follows the public coordinate reference for
    // every spatial field, including the time-varying orientation fields.
    g.scene.pattern=1;
    g.xy[0][0]=178;g.xy[0][1]=268;
    for(uint8_t layout=11;layout<=kLastSpatial2D;++layout) {
        g.layout=layout;
        for(uint16_t angle : {0,41,90,359}) for(uint8_t reverse : {0,1}) {
            g.rotation[0]=angle;g.reverseMask=reverse;
            fans[0]={8,4};
            renderGroup(g,counts,1,12345,actual,fans);
            float cs=1,sn=0;
            if(layout>=23) {
                const uint32_t tick=(12345U/40U)*g.scene.speed;
                const float turn=6.28318530718f*(tick%1024U)/1024.0f;
                cs=std::cos(turn);sn=std::sin(turn);
            }
            for(uint16_t led=0;led<12;++led) {
                float x=0,y=0;
                assert(fanSpatialPoint(led,12,fans[0],angle,reverse,x,y));
                uint8_t expected[3]={};
                sample(g.scene,spatialIndex(layout,178+x,268+y,cs,sn),256,12345,expected);
                assert(!std::memcmp(actual+led*3,expected,3));
            }
        }
    }
    // A malformed/stale geometry never changes the historical rendering.
    fans[0]={8,3};
    renderGroup(g,counts,1,12345,legacy);
    renderGroup(g,counts,1,12345,actual,fans);
    assert(!std::memcmp(legacy,actual,sizeof(legacy)));
}

static std::vector<uint8_t> record(Preferences& prefs,const char* key) {
    std::vector<uint8_t> bytes(prefs.getBytesLength(key));
    assert(prefs.getBytes(key,bytes.data(),bytes.size())==bytes.size());
    return bytes;
}

static void checkPersistence() {
    Preferences::reset();
    seedLightC6Pins("18 19 -1 -1 -1 -1 -1 -1");
    const auto initialWrites=Preferences::writeCount();
    ArgbController leds;
    assert(leds.begin());
    expectFan(leds,30,30,0);
    assert(Preferences::writeCount()==initialWrites);
    assert(!leds.configureFanLeds(0,20,9));
    assert(!leds.configureFanLeds(0,0,0));
    assert(!leds.configureFanLeds(0,170,1));
    assert(!leds.configureFanLeds(2,20,10));
    assert(!leds.configureFanLeds(8,20,10));
    assert(Preferences::writeCount()==initialWrites);
    assert(leds.configureFanLeds(0,20,10));
    expectFan(leds,30,20,10);
    const auto splitWrites=Preferences::writeCount();
    assert(splitWrites==initialWrites+1);
    assert(leds.configureFanLeds(0,20,10));
    assert(Preferences::writeCount()==splitWrites);
    ArgbController boot;
    assert(boot.begin());
    expectFan(boot,30,20,10);
    assert(Preferences::writeCount()==splitWrites);
    Preferences::failNextWrite();
    assert(!leds.configureFanLeds(0,18,12));
    expectFan(leds,30,20,10);
    ArgbController failedBoot;
    assert(failedBoot.begin());
    expectFan(failedBoot,30,20,10);
    // A reverse-only edit preserves both partitions.
    assert(leds.configureStrip(0,30,true));
    expectFan(leds,30,20,10);
    ArgbController reverseBoot;
    assert(reverseBoot.begin() && reverseBoot.isReversed(0));
    expectFan(reverseBoot,30,20,10);
    // Failed invalidation refuses the strip change before either state moves.
    Preferences::failNextWrite();
    assert(!leds.configureStrip(0,31,true));
    expectFan(leds,30,20,10);
    // A later Config failure keeps the old count, with a durable all-outer reset.
    Preferences::failWriteAfter(1);
    assert(!leds.configureStrip(0,31,true));
    expectFan(leds,30,30,0);
    ArgbController partialBoot;
    assert(partialBoot.begin());
    expectFan(partialBoot,30,30,0);
    assert(leds.configureFanLeds(0,20,10));
    assert(leds.configureStrip(0,31,true));
    expectFan(leds,31,31,0);
    assert(leds.configureStrip(0,30,true));
    ArgbController roundTrip;
    assert(roundTrip.begin());
    expectFan(roundTrip,30,30,0);
    // Simulate an old firmware writing Config without knowing fan-leds.
    Preferences prefs;
    assert(prefs.begin("argb-c6-light",false));
    assert(leds.configureFanLeds(0,20,10));
    const auto stale=record(prefs,"fan-leds");
    assert(leds.configureStrip(0,31,true));
    assert(prefs.putBytes("fan-leds",stale.data(),stale.size())==stale.size());
    ArgbController afterOldFirmware;
    const auto beforeLoad=Preferences::writeCount();
    assert(afterOldFirmware.begin());
    expectFan(afterOldFirmware,31,31,0);
    assert(Preferences::writeCount()==beforeLoad);
    assert(afterOldFirmware.configureStrip(0,30,true));
    ArgbController afterCountReturn;
    assert(afterCountReturn.begin());
    expectFan(afterCountReturn,30,30,0);
    // Invalid headers with otherwise correct checksums are also rejected.
    for(unsigned mode=0;mode<5;++mode) {
        auto invalid=stale;
        if(mode==0) invalid[12]^=1;
        else if(mode==1) invalid.resize(7);
        else {
            if(mode==2) invalid[4]=2; // future schema version
            else if(mode==3) invalid[5]=1; // nonzero reserved byte
            else invalid[0]^=1; // unknown magic
            uint32_t checksum=2166136261UL;
            for(size_t i=0;i<invalid.size()-4;++i) {checksum^=invalid[i];checksum*=16777619UL;}
            std::memcpy(invalid.data()+invalid.size()-4,&checksum,4);
        }
        assert(prefs.putBytes("fan-leds",invalid.data(),invalid.size())==invalid.size());
        const auto writes=Preferences::writeCount();
        ArgbController fallback;
        assert(fallback.begin());
        expectFan(fallback,30,30,0);
        assert(Preferences::writeCount()==writes);
    }
    assert(afterCountReturn.configureStrip(0,170,false));
    assert(afterCountReturn.configureFanLeds(0,0,170));
    ArgbController hubOnly;
    assert(hubOnly.begin());
    expectFan(hubOnly,170,0,170);
    assert(hubOnly.configureStrip(0,1,false));
    assert(hubOnly.configureFanLeds(0,0,1));
    assert(hubOnly.configureFanLeds(0,1,0));
    ArgbController minimum;
    assert(minimum.begin());
    expectFan(minimum,1,1,0);
}

static void checkControllerRendering() {
    Preferences::reset();
    seedLightC6Pins("18 -1 -1 -1 -1 -1 -1 -1");
    ArgbController leds;
    assert(leds.begin() && leds.configureStrip(0,12,false));
    assert(leds.configureFanLeds(0,8,4));
    auto group=spatialGroup();
    assert(leds.setGroup(1,group));
    leds.update(100);
    const auto physical=Adafruit_NeoPixel::shown(18);
    assert(physical[2]==0x8b8b8b && physical[9]==0x828282);
    assert(leds.flushLastLighting());
    ArgbController boot;
    assert(boot.begin());
    expectFan(boot,12,8,4);
    assert(boot.groupActiveMask(1)==1 && boot.group(1).layout==11);
    boot.update(150);
    assert(Adafruit_NeoPixel::shown(18)==physical);
    assert(boot.configureStrip(0,12,true));
    expectFan(boot,12,8,4);
    assert(boot.setGroup(1,group));
    boot.update(200);
    const auto reversed=Adafruit_NeoPixel::shown(18);
    for(unsigned i=0;i<12;++i) assert(reversed[i]==physical[11-i]);
    // Explicit all-outer reset changes spatial samples without losing the group.
    assert(boot.configureFanLeds(0,12,0));
    assert(boot.groupActiveMask(1)==1);
    boot.update(250);
    assert(Adafruit_NeoPixel::shown(18)[2]!=reversed[2]);
}

int main() {
    checkCoordinates();
    checkRendering();
    checkPersistence();
    checkControllerRendering();
    std::cout << "PASS: C6 fan partitions, spatial output, reversal and persistent reset/failure paths\n";
}
