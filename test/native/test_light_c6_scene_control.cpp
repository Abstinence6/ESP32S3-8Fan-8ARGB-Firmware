#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>
#include "Arduino.h"
#include "ArgbController.h"
#include "C6SceneWire.h"
#include "Preferences.h"
#include "seed_light_c6_pins.h"

static std::string command(ArgbController& leds,std::string text) {
    char* rest=nullptr;const char* op=strtok_r(text.data()," ",&rest);
    auto next=[&](){return strtok_r(nullptr," ",&rest);};auto end=[&](){return next()==nullptr;};
    Serial.out.clear();assert(c6scene::run(op,Serial,leds,next,end));return Serial.out;
}
static void reset() {Preferences::reset();mock::currentMs=0;Serial.out.clear();seedLightC6Pins("18 19 20 -1 -1 -1 -1 -1");}
static argbeffects::SpatialGeometry fan() {
    argbeffects::SpatialGeometry g;g.kind=1;g.center[0]=200;g.center[1]=200;g.center[2]=200;
    g.u[0]=1000;g.v[1]=1000;g.size=120;return g;
}
static void restoration() {
    reset();ArgbController leds;assert(leds.begin());
    const uint8_t pixel[]={255,0,0};
    argbeffects::Group group;group.count=2;group.channels[0]=1;group.channels[1]=2;group.scene.brightness=73;
    assert(leds.setGroup(1,group)&&leds.flushLastLighting());
    const auto writes=Preferences::writeCount();
    assert(leds.setPixels(0,pixel,1)&&leds.setPixels(1,pixel,1));
    assert(!leds.groupActiveMask(1));
    assert(leds.restoreExternal(0));
    assert(leds.groupActiveMask(1)==1&&leds.getMode(1)==ArgbController::Mode::External);
    assert(leds.getBrightness(0)==73&&Preferences::writeCount()==writes);
    assert(leds.restoreExternal(1)&&leds.groupActiveMask(1)==3);
    assert(leds.setPixels(0,pixel,1));
    group.count=1;group.channels[0]=2;
    assert(leds.setGroup(1,group));
    assert(leds.restoreExternal(0)&&leds.getMode(0)==ArgbController::Mode::Off);
    assert(leds.groupActiveMask(1)==2);
    assert(leds.stopGroup(1));
    for(auto mode:{ArgbController::Mode::Solid,ArgbController::Mode::Rainbow,ArgbController::Mode::Effect,
                   ArgbController::Mode::Reactive,ArgbController::Mode::Audio,ArgbController::Mode::Off}) {
        if(mode==ArgbController::Mode::Solid)assert(leds.setSolid(0,10,20,30));
        if(mode==ArgbController::Mode::Rainbow)assert(leds.setRainbow(0));
        if(mode==ArgbController::Mode::Effect)assert(leds.setEffect(0,argbeffects::defaults()));
        if(mode==ArgbController::Mode::Reactive) {auto r=argbreaction::defaults();r.source=25;assert(leds.setReactive(0,r));}
        if(mode==ArgbController::Mode::Audio)assert(leds.setAudio(0,argbaudio::defaults()));
        if(mode==ArgbController::Mode::Off)assert(leds.setOff(0));
        assert(leds.flushLastLighting());const auto saved=Preferences::writeCount();const auto brightness=leds.getBrightness(0);
        assert(leds.setPixels(0,pixel,1));assert(leds.restoreExternal(0));assert(leds.getMode(0)==mode);
        if(mode!=ArgbController::Mode::Off)assert(leds.getBrightness(0)==brightness);
        assert(Preferences::writeCount()==saved);
    }
    assert(leds.setSolid(0,4,5,6));auto p=leds.pcPolicy();p.restoreStream=false;assert(leds.setPcPolicy(p));
    assert(leds.setPixels(0,pixel,1)&&leds.restoreExternal(0)&&leds.getMode(0)==ArgbController::Mode::Off);
    assert(!leds.restoreExternal(0));
}
static void policy() {
    reset();ArgbController leds;assert(leds.begin());
    auto p=leds.pcPolicy();assert(p.enabled&&p.timeoutMs==30000&&!p.waitAtBoot&&p.hostEvents&&p.restoreStream);
    p.timeoutMs=5000;p.waitAtBoot=true;
    assert(leds.setPcPolicy(p));const auto writes=Preferences::writeCount();
    assert(leds.setPcPolicy(p)&&Preferences::writeCount()==writes);
    ArgbController boot;assert(boot.begin()&&boot.pcPolicy().waitAtBoot);
    assert(boot.pcPresenceState(0)==lightpresence::State::Absent);
    boot.pcHeartbeat(100);assert(boot.pcPresenceState(5099)==lightpresence::State::Alive);
    boot.pcHostState(lightpresence::HostState::Suspend,200);
    boot.pcHeartbeat(300);assert(boot.pcPresenceState(300)==lightpresence::State::Absent);
    boot.pcHostState(lightpresence::HostState::Awake,400);assert(boot.pcPresenceState(400)==lightpresence::State::Alive);
    assert(boot.pcHostAgeMs(900)==500);
    auto invalid=p;invalid.timeoutMs=5001;assert(!boot.setPcPolicy(invalid));
    auto changed=p;changed.timeoutMs=6000;Preferences::failNextWrite();assert(!boot.setPcPolicy(changed));
    assert(boot.pcPolicy().timeoutMs==5000&&Preferences::writeCount()==writes);
    assert(command(boot,"PCPOLICY SET 1 5001 0 1 1").rfind("ERR ",0)==0);
    assert(command(boot,"PCPOLICY SET 1 6000 0 1 1 extra").rfind("ERR ",0)==0);
    assert(command(boot,"PCHOST SUSPEND extra").rfind("ERR ",0)==0);
    assert(boot.pcHostState()==lightpresence::HostState::Awake);
    assert(command(boot,"PCHOST SESSION_END")=="OK PCHOST\n");
    assert(command(boot,"PCHOST?").find("STATE=SESSION_END")!=std::string::npos);
    changed.enabled=false;assert(boot.setPcPolicy(changed));
    assert(boot.pcPresenceState(200000)==lightpresence::State::Unarmed&&boot.lightingOutputEnabled());
    Preferences prefs;prefs.begin("argb-c6-light",false);std::vector<uint8_t> bytes(prefs.getBytesLength("pc-policy"));
    prefs.getBytes("pc-policy",bytes.data(),bytes.size());bytes[0]^=1;prefs.putBytes("pc-policy",bytes.data(),bytes.size());
    ArgbController corrupt;assert(corrupt.begin()&&corrupt.pcPolicy().timeoutMs==30000&&!corrupt.pcPolicy().waitAtBoot);
}
static void geometry() {
    reset();ArgbController leds;assert(leds.begin());
    const auto g=fan();assert(argbeffects::validSpatialGeometry(g));
    auto invalid=g;invalid.v[0]=1000;assert(!argbeffects::validSpatialGeometry(invalid));
    assert(leds.configureSpatialBox(500,250,400)&&leds.configureSpatialGeometry(0,g));
    const auto writes=Preferences::writeCount();assert(leds.configureSpatialGeometry(0,g)&&Preferences::writeCount()==writes);
    invalid=g;invalid.size=140;Preferences::failNextWrite();assert(!leds.configureSpatialGeometry(0,invalid));
    assert(leds.spatialGeometry(0).size==120);
    ArgbController boot;assert(boot.begin()&&boot.spatialDimensions()[1]==250&&boot.spatialGeometry(0).kind==1);
    assert(command(boot,"SPATIAL3D?").find("SPATIAL3D_CH CH=1 KIND=FAN CENTER=200,200,200 U=1000,0,0 V=0,1000,0 SIZE=120\n")!=std::string::npos);
    for(const auto* bad:{"SPATIAL3D BOX 0 200 200","SPATIAL3D SET 1 FAN 200 200 200 1000 0 0 1000 0 0 120",
                         "SPATIAL3D SET 1 FAN 200 200 200 1000 0 0 0 1000 0 120 junk"})
        assert(command(boot,bad).rfind("ERR ",0)==0);
    assert(Preferences::writeCount()==writes);
    float point[3];const argbeffects::FanGeometry split{8,4};
    assert(argbeffects::spatialPoint3D(g,split,12,0,0,false,point));
    assert(std::abs(point[0]-200)<.0001f&&std::abs(point[1]-148.4f)<.0001f&&point[2]==200);
    assert(argbeffects::spatialPoint3D(g,split,12,8,0,false,point)&&std::abs(point[1]-189.2f)<.0001f);
    auto strip=g;strip.kind=2;strip.size=300;
    assert(argbeffects::spatialPoint3D(strip,{},5,0,0,false,point)&&point[0]==50);
    assert(argbeffects::spatialPoint3D(strip,{},5,4,0,false,point)&&point[0]==350);
    assert(argbeffects::spatialPoint3D(strip,{},1,0,0,false,point)&&point[0]==200);
    argbeffects::Group group;group.count=1;group.channels[0]=1;group.layout=25;
    assert(boot.setGroup(1,group));group.count=2;group.channels[1]=2;assert(!boot.setGroup(1,group));
    uint16_t counts[8]={12};argbeffects::FanGeometry fans[8]={split};argbeffects::SpatialGeometry shapes[8]={g};
    const uint16_t box[3]={500,250,400};
    uint8_t actual[36]={};group.count=1;group.scene.pattern=1;group.scene.primary[0]=group.scene.primary[1]=group.scene.primary[2]=0;
    group.scene.secondary[0]=group.scene.secondary[1]=group.scene.secondary[2]=255;
    for(uint8_t layout=25;layout<=32;++layout)for(uint16_t rotation:{0,41,90,359})for(bool reverse:{false,true}) {
        group.layout=layout;group.rotation[0]=rotation;group.reverseMask=reverse?1:0;
        argbeffects::renderGroup(group,counts,1,12345,actual,fans,shapes,box);
        const float angle=6.28318530718f*(((12345U/40U)*group.scene.speed)%1024U)/1024.0f;
        for(uint16_t led=0;led<12;++led) {
            assert(argbeffects::spatialPoint3D(g,split,12,led,rotation,reverse,point));
            const auto expected=argbeffects::spatialIndex3D(layout,point,box,std::cos(angle),std::sin(angle));
            assert(std::abs(int(actual[led*3])-int(expected))<=1);
        }
    }
}
int main(){restoration();policy();geometry();std::cout<<"PASS: native restoration, policy/host/NVS and XYZ\n";}
