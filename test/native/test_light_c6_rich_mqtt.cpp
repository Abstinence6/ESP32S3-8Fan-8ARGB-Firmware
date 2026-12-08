#include <algorithm>
#include <cassert>
#include <iostream>
#include <string>
#include "Arduino.h"
#include "esp_timer.h"
#include "../../src/Light/LightMqtt.h"
#include "../../src/Light/C6PinConfig.h"
#include "seed_light_c6_pins.h"

FakeTimer testTimer{};
static bool otaBusy=false;
namespace lightota {bool busy(){return otaBusy;}}
int main() {
    Preferences::reset();seedLightC6Pins("18 19 -1 -1 -1 -1 -1 -1");
    mock::currentMs=2000;ArgbController leds;assert(leds.begin());
    const std::string base="fanargb-c6-aabbccddeeff";
    struct Settings {bool mqtt=true;uint16_t port=1883;const char* host="broker.local";const char* user="";const char* password="";} settings;
    lightnet::LightMqtt mqtt;mqtt.updateLink(true,settings,base.c_str());mqtt_mock::step();mqtt_mock::connection(true);assert(mqtt.connected());
    auto poll=[&](){mqtt.poll(leds,true,millis());};
    auto act=[&](const char* path,const char* value,bool retained=false){mqtt_mock::data(base+path,value,retained);poll();};
    auto published=[&](){mock::currentMs+=200;poll();mqtt_mock::step();mock::currentMs+=200;poll();mqtt_mock::step();};
    act("/light/1/effect/set","Interference");assert(leds.getMode(0)==ArgbController::Mode::Effect&&leds.effect(0).pattern==30);
    act("/light/1/speed/set","9");act("/light/1/direction/set","ON");
    act("/light/1/primary/set","255,1,2");act("/light/1/secondary/set","3,4,5");act("/light/1/brightness/set","81");
    assert(leds.effect(0).speed==9&&leds.effect(0).direction==1&&leds.effect(0).primary[0]==255&&leds.effect(0).secondary[2]==5&&leds.getBrightness(0)==81);
    act("/light/1/speed/set","1",true);act("/light/1/speed/set","11");act("/light/1/speed/set","2.0");
    assert(leds.effect(0).speed==9);
    act("/light/1/boot/set","ON");assert(leds.effectBoot(0)&&leds.effectSaved(0));
    Preferences::failNextWrite();act("/light/1/boot/set","OFF");assert(leds.effectBoot(0));
    act("/light/1/count/set","37");act("/light/1/reverse/set","ON");act("/light/1/ring_leds/set","25");
    assert(leds.pixelCount(0)==37&&leds.isReversed(0)&&leds.fanGeometry(0).hub==12);
    act("/light/1/ring_leds/set","38");assert(leds.fanGeometry(0).ring==25);
    act("/light/1/effect/set","Ocean");assert(leds.effect(0).pattern==27);
    auto p=leds.pcPolicy();p.waitAtBoot=true;assert(leds.setPcPolicy(p));
    leds.pcHostState(lightpresence::HostState::Suspend,millis());
    act("/light/1/set","ON");assert(leds.getMode(0)==ArgbController::Mode::Effect); // A gated scene is not replaced by Solid.
    act("/settings/presence/set","OFF");act("/settings/timeout/set","10");act("/settings/host_events/set","OFF");
    act("/settings/restore_stream/set","OFF");act("/settings/budget/set","2400");
    assert(!leds.pcPolicy().enabled&&leds.pcPolicy().timeoutMs==10000&&!leds.pcPolicy().hostEvents&&!leds.pcPolicy().restoreStream);
    assert(leds.powerBudget()==2400);
    act("/settings/master/set","OFF");assert(!leds.lightingEnabled());
    act("/settings/master/set","ON");assert(leds.lightingEnabled());
    argbeffects::Group group;group.count=2;group.channels[0]=1;group.channels[1]=2;assert(leds.setGroup(1,group));
    act("/group/1/effect/set","Fire");act("/group/1/speed/set","8");act("/group/1/primary/set","1,2,3");
    assert(leds.group(1).scene.pattern==9&&leds.group(1).scene.speed==8&&leds.group(1).scene.primary[2]==3);
    act("/group/1/layout/set","25");assert(leds.group(1).layout==0); // Missing physical XYZ is refused.
    argbeffects::SpatialGeometry geometry;geometry.kind=1;geometry.center[0]=200;geometry.center[1]=100;geometry.center[2]=200;
    geometry.u[0]=1000;geometry.v[2]=1000;geometry.size=120;
    assert(leds.configureSpatialGeometry(0,geometry)&&leds.configureSpatialGeometry(1,geometry));
    act("/group/1/layout/set","25");act("/group/1/boot/set","ON");assert(leds.group(1).layout==25&&leds.groupBoot(1));
    act("/light/1/effect/set","Wave");assert(leds.groupOwner(0)==1);
    const uint8_t rgb[]={5,6,7};assert(leds.setPixels(1,rgb,1));
    act("/group/1/speed/set","3");assert(leds.group(1).scene.speed==8);
    act("/group/1/effect/set","Wave");assert(leds.group(1).scene.pattern==9&&leds.getMode(1)==ArgbController::Mode::External);
    assert(leds.setOff(1));act("/group/1/set","ON");assert(leds.fullGroupActive(1));
    otaBusy=true;act("/group/1/speed/set","2");act("/settings/budget/set","2500");otaBusy=false;
    assert(leds.group(1).scene.speed==8&&leds.powerBudget()==2400);
    mqtt_mock::data(base+"/group/1/speed/set","2");mock::currentMs+=1001;poll();assert(leds.group(1).scene.speed==8);
    mqtt_mock::data(base+"/group/1/speed/set","2");mqtt_mock::connection(false);mqtt_mock::connection(true);poll();
    assert(leds.group(1).scene.speed==8);
    published();
    assert(mqtt_mock::last(base+"/group/1/effect/state")=="Fire");
    assert(mqtt_mock::last(base+"/light/1/count/state")=="37");
    assert(mqtt_mock::last(base+"/settings/timeout/state")=="10");
    assert(mqtt_mock::last("homeassistant/light/"+base+"/ch3/config").empty());
    for(const auto& topic:{"homeassistant/light/"+base+"/ch1/config","homeassistant/light/"+base+"/group1/config",
                           "homeassistant/number/"+base+"/light1_count/config","homeassistant/switch/"+base+"/settings0_restore_stream/config",
                           base+"/light/1/attributes",base+"/group/1/attributes",base+"/settings/attributes"})
        {const auto data=mqtt_mock::last(topic);assert(!data.empty());std::cout<<data<<"\n";}
    mock::currentMs+=200;mqtt.poll(leds,false,millis());mqtt_mock::step();
    assert(mqtt_mock::last("homeassistant/light/"+base+"/ch1/config").empty());
    assert(mqtt_mock::last("homeassistant/number/"+base+"/light1_count/config").empty());
}
