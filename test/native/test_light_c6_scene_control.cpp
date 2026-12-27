#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include "Arduino.h"
#include "ArgbController.h"
#include "C6SceneWire.h"
#ifdef LIGHT_TEST_PING
#include "C6PcPing.h"
#undef socket
#undef close
#undef sendto
#undef recvfrom
#endif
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
static std::string apply(uint32_t revision,const uint16_t* dimensions,const argbeffects::SpatialGeometry* rows) {
    std::ostringstream text;text<<"SPATIAL3D APPLY "<<revision;
    for(uint8_t i=0;i<3;++i)text<<' '<<dimensions[i];
    for(uint8_t ch=0;ch<8;++ch) {
        const auto& g=rows[ch];text<<' '<<(g.kind==1?"FAN":g.kind==2?"STRIP":"NONE");
        for(auto value:g.center)text<<' '<<value;
        for(auto value:g.u)text<<' '<<value;
        for(auto value:g.v)text<<' '<<value;
        text<<' '<<g.size;
    }
    return text.str();
}
static void atomicGeometry() {
    Preferences::reset();mock::currentMs=0;Serial.out.clear();seedLightC6Pins("0 1 2 3 19 20 21 22");
    ArgbController leds;assert(leds.begin());
    const auto original=command(leds,"SPATIAL3D SNAPSHOT");
    const auto initialRevision=leds.spatialRevision();
    assert(original.rfind("SPATIAL3D VERSION=2 REV="+std::to_string(initialRevision),0)==0);
    assert(command(leds,"SPATIAL3D?").rfind("SPATIAL3D VERSION=1 X=",0)==0);
    uint16_t box[3]={1000,1000,1000};argbeffects::SpatialGeometry rows[8]={};
    for(auto& row:rows) {
        row=fan();row.kind=2;row.size=1000;
        for(auto& value:row.center)value=1000;
        row.u[0]=-1000;row.v[1]=-1000;
    }
    auto request=apply(initialRevision,box,rows);
    assert(request.size()<768); // full-width legal fields fit the console's bounded line
    const auto writes=Preferences::writeCount();
    const auto unchanged=[&]() {
        assert(Preferences::writeCount()==writes);
        assert(command(leds,"SPATIAL3D SNAPSHOT")==original);
    };
    assert(command(leds,"SPATIAL3D SNAPSHOT extra")=="ERR arguments\n");unchanged();
    assert(command(leds,request+" 0")=="ERR arguments\n");unchanged();
    assert(command(leds,request.substr(0,request.rfind(' ')))=="ERR arguments\n");unchanged();
    assert(command(leds,"SPATIAL3D APPLY 4294967296 1000 1000 1000")=="ERR arguments\n");unchanged();
    // A bad final shape must not persist valid earlier channels or the new box.
    rows[7].u[0]=-999;
    rows[7].v[0]=1000;
    assert(command(leds,apply(initialRevision,box,rows))=="ERR arguments\n");unchanged();
    rows[7]=rows[6];rows[7].kind=0; // NONE must be the canonical all-zero row.
    assert(command(leds,apply(initialRevision,box,rows))=="ERR arguments\n");unchanged();
    rows[7]=rows[6];
    Preferences::failNextWrite();
    assert(command(leds,request)=="ERR SPATIAL3D NVS\n");unchanged();
    ArgbController before;assert(before.begin());assert(command(before,"SPATIAL3D SNAPSHOT")==original);
    auto reply=command(leds,request);
    assert(reply=="OK SPATIAL3D_SAVED REV="+std::to_string(leds.spatialRevision())+"\n");
    assert(leds.spatialRevision()!=initialRevision&&Preferences::writeCount()==writes+1);
    for(uint8_t ch=0;ch<8;++ch)assert(!memcmp(&leds.spatialGeometry(ch),&rows[ch],sizeof(rows[ch])));
    assert(!memcmp(leds.spatialDimensions(),box,sizeof(box)));
    Preferences prefs;assert(prefs.begin("argb-c6-light",false));
    assert(prefs.getBytesLength("spatial3d")==192); // old firmware's NVS format is preserved
    std::vector<uint8_t> saved(192);assert(prefs.getBytes("spatial3d",saved.data(),saved.size())==192);
    assert(saved[4]==1&&saved[5]==0);
    const auto committed=command(leds,"SPATIAL3D SNAPSHOT");
    ArgbController boot;assert(boot.begin());assert(command(boot,"SPATIAL3D SNAPSHOT")==committed);
    assert(command(boot,request)=="ERR SPATIAL3D conflict\n");
    assert(Preferences::writeCount()==writes+1&&command(boot,"SPATIAL3D SNAPSHOT")==committed);
    request=apply(boot.spatialRevision(),box,rows);
    assert(command(boot,request)==reply&&Preferences::writeCount()==writes+1); // idempotent/no wear
    assert(command(boot,"SPATIAL3D BOX 900 1000 1000")=="OK SPATIAL3D_SAVED\n");
    assert(command(boot,request)=="ERR SPATIAL3D conflict\n"); // legacy writer also changes the token
    box[0]=900;
    auto changed=rows[0];changed.size=999;
    const auto oldRevision=boot.spatialRevision();
    assert(boot.configureSpatialGeometry(0,changed)&&boot.spatialRevision()!=oldRevision);
    rows[0]=changed;
    // Disabling a GPIO permits a full snapshot to preserve, but never edit, its record.
    Serial.out.clear();seedLightC6Pins("0 1 2 3 19 20 21 -1");
    box[1]=800;
    const auto beforeDisabled=Preferences::writeCount();
    assert(command(boot,apply(boot.spatialRevision(),box,rows)).rfind("OK SPATIAL3D_SAVED REV=",0)==0);
    assert(Preferences::writeCount()==beforeDisabled+1);
    rows[7].size=999;
    assert(command(boot,apply(boot.spatialRevision(),box,rows))=="ERR SPATIAL3D invalid\n");
    assert(Preferences::writeCount()==beforeDisabled+1);
    rows[7].size=1000;
    argbeffects::Group group;group.count=1;group.channels[0]=1;group.layout=25;
    assert(boot.setGroup(1,group));
    rows[0]={};
    assert(command(boot,apply(boot.spatialRevision(),box,rows))=="ERR SPATIAL3D invalid\n");
    assert(boot.spatialGeometry(0).kind==2);
    assert(boot.stopGroup(1));
    assert(command(boot,apply(boot.spatialRevision(),box,rows)).rfind("OK SPATIAL3D_SAVED REV=",0)==0);
    assert(boot.spatialGeometry(0).kind==0); // explicit clearing is valid once the group is stopped
    // Corrupt persistence restores one complete default snapshot, never a partial table.
    assert(prefs.getBytes("spatial3d",saved.data(),saved.size())==192);saved[40]^=1;
    assert(prefs.putBytes("spatial3d",saved.data(),saved.size())==192);
    ArgbController corrupt;assert(corrupt.begin());assert(command(corrupt,"SPATIAL3D SNAPSHOT")==original);
}
static void sources() {
    using namespace lightpresence;
    reset();ArgbController leds;assert(leds.begin());
    assert(command(leds,"PCPOLICY SET 1 7000 1 1 1").find("OK PCPOLICY_SAVED")==0);
    ArgbController v1;assert(v1.begin()&&v1.pcPolicy().timeoutMs==7000&&v1.pcPolicy().source==Source::Light);
    assert(command(v1,"PCPOLICY SET2 1 5000 1 1 1 2 3232235818").find("OK PCPOLICY_SAVED")==0);
    ArgbController v2;assert(v2.begin()&&v2.pcPolicy().address==0xc0a8012a&&v2.pcPolicy().source==Source::Ping);
    assert(command(v2,"PCPOLICY GET2").find("SOURCE=2 IPV4=3232235818")!=std::string::npos);
    assert(command(v2,"PCPOLICY?").find("SOURCE=")==std::string::npos);
    v2.pcHeartbeat(100);v2.pcHeartbeat(120,Signal::Lan);v2.pcHostState(HostState::Awake,130);
    assert(v2.pcPresenceState(140)==State::Absent);
    v2.pcHeartbeat(150,Signal::Ping);assert(v2.pcPresenceState(151)==State::Alive);
    v2.pcHeartbeat(5000);assert(v2.pcPresenceState(5150)==State::Absent);
    assert(command(v2,"PCPOLICY SET 1 6000 1 1 1").find("OK")==0&&v2.pcPolicy().source==Source::Ping);
    const auto writes=Preferences::writeCount();
    for(const char* args:{"2 0","2 134744072","3 4294967296","1 123","4 0","3","1 0 extra"})
        assert(command(v2,std::string("PCPOLICY SET2 1 5000 1 1 1 ")+args).find("ERR")==0);
    assert(Preferences::writeCount()==writes);
    assert(command(v2,"PCPOLICY SET2 1 5000 1 1 1 1 0").find("OK")==0);
    v2.pcHeartbeat(6000,Signal::Lan);v2.pcHeartbeat(6001,Signal::Ping);
    assert(v2.pcPresenceState(6002)==State::Absent);
    v2.pcHeartbeat(6003);assert(v2.pcPresenceState(6004)==State::Alive);
    assert(command(v2,"PCPOLICY SET2 1 5000 1 1 1 3 3232235818").find("OK")==0);
    v2.pcHeartbeat(7000);v2.pcHeartbeat(11999,Signal::Ping);
    assert(v2.pcPresenceState(12000)==State::Alive);
    v2.pcHeartbeat(15000,Signal::Lan);assert(v2.pcPresenceState(16999)==State::Absent);
}
#ifdef LIGHT_TEST_PING
static void stationPing() {
    reset();ArgbController leds;assert(leds.begin());
    lightnet::PcPing probe;
    const auto local=inet_addr("192.168.1.10"), mask=inet_addr("255.255.255.0");
    auto policy=leds.pcPolicy();policy.waitAtBoot=true;policy.source=lightpresence::Source::Ping;
    for(auto address:{0xc0a80100U,0xc0a801ffU,0xc0a8010aU,0xc0a8022aU}){
        policy.address=address;assert(leds.setPcPolicy(policy));probe.poll(leds,0,local,mask);
    }
    assert(!fakeping::starts);
    policy.address=0xc0a8012a;assert(leds.setPcPolicy(policy));probe.poll(leds,1,local,mask);
    assert(fakeping::starts==1&&fakeping::peer==inet_addr("192.168.1.42"));
    fakeping::reply(local);probe.poll(leds,21,local,mask);assert(!leds.lightingOutputEnabled());
    fakeping::reply(fakeping::peer);fakeping::response[22]^=1;
    probe.poll(leds,41,local,mask);assert(!leds.lightingOutputEnabled());
    fakeping::reply(fakeping::peer);probe.poll(leds,61,local,mask);assert(leds.lightingOutputEnabled());
    fakeping::reply(fakeping::peer);
    policy.address++;assert(leds.setPcPolicy(policy));probe.poll(leds,70,local,mask);
    assert(fakeping::stops==1&&fakeping::starts==2);
    probe.poll(leds,90,local,mask);assert(!leds.lightingOutputEnabled());
    fakeping::reply(fakeping::peer);probe.poll(leds,1070,local,mask);
    probe.poll(leds,1090,local,mask);assert(!leds.lightingOutputEnabled());
    fakeping::reply(fakeping::peer);probe.poll(leds,1110,local,mask);assert(leds.lightingOutputEnabled());
    probe.poll(leds,1120,0,0);assert(fakeping::stops==2);
    assert(leds.pcPresenceState(31110)==lightpresence::State::Absent);
}
#endif
static void frameReadback() {
    reset();ArgbController leds;assert(leds.begin());
    assert(leds.configureStrip(0,170,true));
    assert(leds.configureFanLeds(0,160,10));
    assert(leds.setFirstPixelCalibration(0,true,0));
    for(unsigned i=1;i<=10;++i)leds.update(i);
    const auto writes=Preferences::writeCount();
    const auto line=command(leds,"LEDFRAME? 0 0");
    std::istringstream stream(line);
    std::string prefix,data;unsigned id,offset,size;
    assert(stream>>prefix>>id>>offset>>size>>data);
    assert(prefix=="LEDFRAME"&&id&&offset==0&&size>480&&data.size()==960&&line.size()<1024);
    const auto& shown=Adafruit_NeoPixel::shown(18);
    assert(shown[0]&&shown[1]==0&&shown[169]==0);
    assert(data.substr(0,6)=="01aaa0"&&std::stoul(data.substr(6,6),nullptr,16)==shown[0]);
    assert(data.substr(12)==std::string(948,'0'));
    const auto page="LEDFRAME? "+std::to_string(id)+" 480";
    assert(leds.setFirstPixelCalibration(0,false,11));
    assert(command(leds,page).find("LEDFRAME ")==0);
    assert(command(leds,"LEDFRAME? 0 0").find("LEDFRAME ")==0);
    assert(command(leds,page).find("ERR ")==0);
    for(const auto* bad:{"LEDFRAME?","LEDFRAME? 0 1","LEDFRAME? 1 0","LEDFRAME? 0 0 extra"})
        assert(command(leds,bad).find("ERR ")==0);
    assert(Preferences::writeCount()==writes);
}
int main(){
    frameReadback();
#ifdef LIGHT_TEST_PING
    stationPing();
#endif
    sources();restoration();policy();geometry();atomicGeometry();std::cout<<"PASS: native restoration, policy/host/NVS and atomic XYZ\n";}
