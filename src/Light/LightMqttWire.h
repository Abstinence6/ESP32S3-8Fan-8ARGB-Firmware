#pragma once
#include "ArgbController.h"
#include "ArgbEffectCatalog.h"
#include "MetadataWire.h"
#include "C6PowerState.h"

namespace lightnet {
enum class Action : uint8_t {
    On,Off,RGB,Brightness,PcOn,PcOff,PcForceOff,Effect,Speed,Direction,Primary,Secondary,Boot,
    Count,Reverse,RingLeds,Layout,Master,Budget,Presence,Timeout,WaitAtBoot,HostEvents,RestoreStream
};
struct LightCommand {
    uint32_t session=0,when=0;
    uint8_t channel=0;
    Action action=Action::Off;
    uint8_t a=0,b=0,c=0;
    uint16_t value=0;
    bool group=false;
};
inline bool decodeCommand(const char* base,const char* topic,int topicLen,const char* payload,
                          int len,int total,int offset,bool retain,bool duplicate,int qos,LightCommand& out) {
    if(retain||duplicate||qos!=0||offset||!base||!topic||!payload||len<=0||len>32||len!=total||
       topicLen<=0||topicLen>=96||memchr(topic,0,topicLen)||memchr(payload,0,len))return false;
    char path[96]={},data[33]={};memcpy(path,topic,topicLen);memcpy(data,payload,len);
    const size_t n=strlen(base);
    if(size_t(topicLen)<=n||strncmp(path,base,n))return false;
    const char* route=path+n;
    const auto boolean=[&](Action action) {
        if(strcmp(data,"ON")&&strcmp(data,"OFF"))return false;
        out.action=action;out.a=!strcmp(data,"ON");return true;
    };
    const auto number=[&](Action action,uint32_t low,uint32_t high) {
        uint32_t value=0;if(!metadatawire::number(data,high,value)||value<low)return false;
        out.action=action;out.value=value;out.a=uint8_t(value);return true;
    };
    const auto color=[&](Action action) {
        char* g=strchr(data,',');if(!g)return false;*g++=0;
        char* b=strchr(g,',');if(!b)return false;*b++=0;
        uint32_t rVal,gVal,bVal;
        if(!metadatawire::number(data,255,rVal)||!metadatawire::number(g,255,gVal)||!metadatawire::number(b,255,bVal))return false;
        out.action=action;out.a=rVal;out.b=gVal;out.c=bVal;return true;
    };
    if(!strcmp(route,"/pc/set")) {
        if(!strcmp(data,"ON"))out.action=Action::PcOn;
        else if(!strcmp(data,"OFF"))out.action=Action::PcOff;
        else return false;
        return true;
    }
    if(!strcmp(route,"/pc/force_off/set")) {out.action=Action::PcForceOff;return !strcmp(data,"PRESS");}
    if(!strncmp(route,"/settings/",10)) {
        route+=10;
        if(!strcmp(route,"master/set"))return boolean(Action::Master);
        if(!strcmp(route,"budget/set"))return number(Action::Budget,100,20000);
        if(!strcmp(route,"presence/set"))return boolean(Action::Presence);
        if(!strcmp(route,"timeout/set"))return number(Action::Timeout,5,600);
        if(!strcmp(route,"wait_at_boot/set"))return boolean(Action::WaitAtBoot);
        if(!strcmp(route,"host_events/set"))return boolean(Action::HostEvents);
        if(!strcmp(route,"restore_stream/set"))return boolean(Action::RestoreStream);
        return false;
    }
    if(!strncmp(route,"/light/",7)){out.group=false;route+=7;}
    else if(!strncmp(route,"/group/",7)){out.group=true;route+=7;}
    else return false;
    if(*route<'1'||*route>'0'+board::kChannelCount)return false;
    out.channel=uint8_t(*route++-'1');
    if(!strcmp(route,"/set")) {
        if(!strcmp(data,"ON"))out.action=Action::On;
        else if(!strcmp(data,"OFF"))out.action=Action::Off;
        else return false;
        return true;
    }
    if(!strcmp(route,"/rgb/set"))return color(Action::RGB);
    if(!strcmp(route,"/primary/set"))return color(Action::Primary);
    if(!strcmp(route,"/secondary/set"))return color(Action::Secondary);
    if(!strcmp(route,"/brightness/set"))return number(Action::Brightness,0,255);
    if(!strcmp(route,"/speed/set"))return number(Action::Speed,1,10);
    if(!strcmp(route,"/direction/set"))return boolean(Action::Direction);
    if(!strcmp(route,"/boot/set"))return boolean(Action::Boot);
    if(out.group&& !strcmp(route,"/layout/set"))return number(Action::Layout,0,argbeffects::kMaxLayout);
    if(!out.group&&!strcmp(route,"/count/set"))return number(Action::Count,1,170);
    if(!out.group&&!strcmp(route,"/reverse/set"))return boolean(Action::Reverse);
    if(!out.group&&!strcmp(route,"/ring_leds/set"))return number(Action::RingLeds,0,170);
    if(!strcmp(route,"/effect/set")) {
        out.action=Action::Effect;
        out.a=argbeffects::patternId(data);
        uint32_t id=0;
        if(out.a)return true;
        if(metadatawire::number(data,argbeffects::kPatternCount,id)&&id){out.a=id;return true;}
        if(!strcmp(data,"OFF")){out.action=Action::Off;return true;}
        if(out.group)return false;
        if(!strcmp(data,"SOLID"))out.a=31;
        else if(!strcmp(data,"RAINBOW"))out.a=32;
        else if(!strcmp(data,"REACTIVE"))out.a=33;
        else if(!strcmp(data,"AUDIO"))out.a=34;
        else return false;
        return true;
    }
    return false;
}
inline bool freshCommand(const LightCommand& command,uint32_t session,uint32_t now) {
    return session&&command.session==session&&now-command.when<=1000U;
}
inline bool powerCommand(const LightCommand& command) {
    return command.action==Action::PcOn||command.action==Action::PcOff||command.action==Action::PcForceOff;
}
inline lightpower::Command pcAction(const LightCommand& command) {
    return command.action==Action::PcOn?lightpower::Command::On:
        command.action==Action::PcOff?lightpower::Command::Off:lightpower::Command::ForceOff;
}
struct LightState {
    bool available=false,on=false;
    uint8_t r=0,g=0,b=0,brightness=0,owner=0;
    ArgbController::Mode mode=ArgbController::Mode::Off;
    bool reverse=false,boot=false,reactiveFresh=false,audioFresh=false;
    uint16_t count=0;
    argbeffects::FanGeometry fan{};
    argbeffects::Scene scene{};
    argbreaction::Config reactive{};
    argbaudio::Config audio{};
    argbeffects::SpatialGeometry geometry{};
};
struct GroupState {
    bool available=false,on=false,boot=false;
    uint8_t activeMask=0;
    argbeffects::Group group{};
};
inline LightState readLight(const ArgbController& leds,uint8_t ch) {
    LightState state{};
    if(!leds.pixelCount(ch)||!leds.solidColor(ch,state.r,state.g,state.b))return state;
    state.available=true;state.mode=leds.getMode(ch);
    state.on=leds.lightingOutputEnabled()&&state.mode!=ArgbController::Mode::Off;
    state.brightness=leds.getBrightness(ch);state.owner=leds.groupOwner(ch);
    state.count=leds.pixelCount(ch);state.reverse=leds.isReversed(ch);state.boot=leds.effectBoot(ch);
    state.fan=leds.fanGeometry(ch);state.scene=state.owner?leds.group(state.owner).scene:leds.effect(ch);
    state.reactive=leds.reactive(ch);state.audio=leds.audio(ch);state.geometry=leds.spatialGeometry(ch);
    uint32_t sample=0;
    state.reactiveFresh=leds.reactiveInput(state.reactive.source,millis(),sample)||
        (state.reactive.fallback&&leds.reactiveInput(state.reactive.fallback,millis(),sample));
    state.audioFresh=leds.audioFresh(millis());
    return state;
}
inline GroupState readGroup(const ArgbController& leds,uint8_t slot) {
    GroupState s{};s.group=leds.group(slot);s.available=argbeffects::validGroup(s.group);
    if(s.available)for(uint8_t i=0;i<s.group.count;++i)s.available&=leds.pixelCount(s.group.channels[i]-1)>0;
    s.activeMask=leds.groupActiveMask(slot);s.boot=leds.groupBoot(slot);
    s.on=s.available&&leds.fullGroupActive(slot)&&leds.lightingOutputEnabled();return s;
}
inline bool applyCommand(ArgbController& leds,const LightCommand& c) {
    if(c.action==Action::Master){leds.setLightingEnabled(c.a!=0);return true;}
    if(c.action==Action::Budget)return leds.setPowerBudget(c.value);
    if(c.action>=Action::Presence) {
        auto p=leds.pcPolicy();
        switch(c.action) {
        case Action::Presence:p.enabled=c.a;break;
        case Action::Timeout:p.timeoutMs=uint32_t(c.value)*1000U;break;
        case Action::WaitAtBoot:p.waitAtBoot=c.a;break;
        case Action::HostEvents:p.hostEvents=c.a;break;
        case Action::RestoreStream:p.restoreStream=c.a;break;
        default:return false;
        }
        return leds.setPcPolicy(p);
    }
    const uint8_t ch=c.channel;
    if(ch>=board::kChannelCount)return false;
    if(c.group) {
        const uint8_t slot=ch+1;auto g=leds.group(slot);
        if(!argbeffects::validGroup(g))return false;
        if(c.action==Action::Off)return leds.stopGroup(slot);
        if(c.action==Action::Boot)return leds.saveGroup(slot,c.a!=0);
        const bool activating=c.action==Action::On||c.action==Action::Effect;
        if(!activating&&!leds.fullGroupActive(slot))return false;
        for(uint8_t i=0;i<g.count;++i)
            if(leds.getMode(g.channels[i]-1)==ArgbController::Mode::External)return false;
        switch(c.action) {
        case Action::On:break;
        case Action::Effect:g.scene.pattern=c.a;break;
        case Action::RGB:case Action::Primary:g.scene.primary[0]=c.a;g.scene.primary[1]=c.b;g.scene.primary[2]=c.c;break;
        case Action::Secondary:g.scene.secondary[0]=c.a;g.scene.secondary[1]=c.b;g.scene.secondary[2]=c.c;break;
        case Action::Brightness:g.scene.brightness=c.a;break;
        case Action::Speed:g.scene.speed=c.a;break;
        case Action::Direction:g.scene.direction=c.a;break;
        case Action::Layout:g.layout=c.a;break;
        default:return false;
        }
        return leds.setGroup(slot,g);
    }
    const auto state=readLight(leds,ch);
    if(!state.available)return false;
    switch(c.action) {
    case Action::Off:return leds.setOff(ch);
    case Action::On:
        if(leds.getMode(ch)!=ArgbController::Mode::Off)return true;
        return leds.setSolid(ch,state.r||state.g||state.b?state.r:255,state.r||state.g||state.b?state.g:255,state.r||state.g||state.b?state.b:255);
    case Action::RGB:return leds.setSolid(ch,c.a,c.b,c.c);
    case Action::Brightness:return leds.setRuntimeBrightness(ch,c.a);
    default:break;
    }
    if(state.owner||state.mode==ArgbController::Mode::External)return false;
    if(c.action==Action::Count)return leds.configureStrip(ch,c.value,state.reverse);
    if(c.action==Action::Reverse)return leds.configureStrip(ch,state.count,c.a!=0);
    if(c.action==Action::RingLeds)return c.value<=state.count&&leds.configureFanLeds(ch,c.value,state.count-c.value);
    if(c.action==Action::Boot)return leds.saveEffects(ch,c.a!=0);
    if(c.action==Action::Effect) {
        if(c.a==31)return leds.setSolid(ch,state.r,state.g,state.b);
        if(c.a==32)return leds.setRainbow(ch);
        if(c.a==33) {
            const auto& r=leds.reactive(ch);
            return r.source>=25&&r.source<=32&&!r.fallback&&leds.startReactive(ch);
        }
        if(c.a==34)return leds.startAudio(ch);
    } else if(state.mode!=ArgbController::Mode::Effect)return false;
    auto scene=leds.effect(ch);
    switch(c.action) {
    case Action::Effect:scene.pattern=c.a;break;
    case Action::Speed:scene.speed=c.a;break;
    case Action::Direction:scene.direction=c.a;break;
    case Action::Primary:scene.primary[0]=c.a;scene.primary[1]=c.b;scene.primary[2]=c.c;break;
    case Action::Secondary:scene.secondary[0]=c.a;scene.secondary[1]=c.b;scene.secondary[2]=c.c;break;
    default:return false;
    }
    return leds.setEffect(ch,scene);
}
inline const char* effectName(const LightState& s) {
    switch(s.mode) {
    case ArgbController::Mode::Solid:return "SOLID";
    case ArgbController::Mode::Rainbow:return "RAINBOW";
    case ArgbController::Mode::Reactive:return "REACTIVE";
    case ArgbController::Mode::Audio:return "AUDIO";
    case ArgbController::Mode::External:return "EXTERNAL";
    case ArgbController::Mode::Effect:return argbeffects::patternName(s.scene.pattern);
    default:return "OFF";
    }
}
inline bool effectOptions(char* out,size_t cap,bool group) {
    int n=snprintf(out,cap,group?"\"OFF\"":"\"OFF\",\"SOLID\",\"RAINBOW\",\"REACTIVE\",\"AUDIO\"");
    if(n<0||size_t(n)>=cap)return false;
    size_t at=n;
    for(uint8_t i=1;i<=argbeffects::kPatternCount;++i) {
        n=snprintf(out+at,cap-at,",\"%s\"",argbeffects::patternName(i));
        if(n<0||size_t(n)>=cap-at)return false;
        at+=n;
    }
    return true;
}
inline bool discoveryRecord(const char* base,unsigned zone,bool enabled,char* topic,size_t topicCapacity,
                            char* config,size_t configCapacity,bool group=false) {
    const char* family=group?"group":"light";const char* entity=group?"group":"ch";
    const int t=snprintf(topic,topicCapacity,"homeassistant/light/%s/%s%u/config",base,entity,zone);
    if(t<0||size_t(t)>=topicCapacity||!configCapacity)return false;
    if(!enabled){config[0]=0;return true;}
    char options[640];if(!effectOptions(options,sizeof(options),group))return false;
    const int n=snprintf(config,configCapacity,
        "{\"~\":\"%s\",\"name\":\"ARGB %s %u\",\"unique_id\":\"%s_%s%u\","
        "\"command_topic\":\"~/%s/%u/set\",\"state_topic\":\"~/%s/%u/state\","
        "\"rgb_command_topic\":\"~/%s/%u/rgb/set\",\"rgb_state_topic\":\"~/%s/%u/rgb/state\","
        "\"brightness_command_topic\":\"~/%s/%u/brightness/set\",\"brightness_state_topic\":\"~/%s/%u/brightness/state\","
        "\"effect_command_topic\":\"~/%s/%u/effect/set\",\"effect_state_topic\":\"~/%s/%u/effect/state\","
        "\"effect_list\":[%s],\"json_attributes_topic\":\"~/%s/%u/attributes\","
        "\"availability_topic\":\"~/availability\",\"qos\":0,\"retain\":false,\"on_command_type\":\"first\","
        "\"device\":{\"identifiers\":[\"%s\"],\"name\":\"FanARGB C6 Light\",\"model\":\"ESP32-C6 Light\"}}",
        base,group?"group":"zone",zone,base,entity,zone,family,zone,family,zone,family,zone,family,zone,
        family,zone,family,zone,family,zone,family,zone,options,family,zone,base);
    return n>0&&size_t(n)<configCapacity;
}
struct Setting {const char* key;const char* name;uint16_t min,max;bool number;};
inline constexpr Setting zoneSettings[]={
    {"speed","Speed",1,10,true},{"direction","Direction",0,1,false},{"boot","Boot effect",0,1,false},
    {"count","LED count",1,170,true},{"reverse","Reverse",0,1,false},{"ring_leds","Outer ring LEDs",0,170,true}};
inline constexpr Setting groupSettings[]={
    {"speed","Speed",1,10,true},{"direction","Direction",0,1,false},{"boot","Boot group",0,1,false},{"layout","Layout",0,32,true}};
inline constexpr Setting globalSettings[]={
    {"master","Lighting enabled",0,1,false},{"budget","Power budget mA",100,20000,true},
    {"presence","PC presence",0,1,false},{"timeout","PC timeout seconds",5,600,true},
    {"wait_at_boot","Wait for PC at startup",0,1,false},{"host_events","Windows host events",0,1,false},
    {"restore_stream","Restore native scene",0,1,false}};
inline bool settingDiscovery(const char* base,const char* family,unsigned zone,const Setting& setting,bool enabled,
                             char* topic,size_t topicCap,char* config,size_t cap) {
    const char* type=setting.number?"number":"switch";char stem[70],id[70],limits[150];
    int n=zone?snprintf(stem,sizeof(stem),"%s/%u/%s",family,zone,setting.key):snprintf(stem,sizeof(stem),"settings/%s",setting.key);
    if(n<0||size_t(n)>=sizeof(stem))return false;
    snprintf(id,sizeof(id),"%s%u_%s",family,zone,setting.key);
    n=snprintf(topic,topicCap,"homeassistant/%s/%s/%s/config",type,base,id);
    if(n<0||size_t(n)>=topicCap||!cap)return false;
    if(!enabled){config[0]=0;return true;}
    if(setting.number)snprintf(limits,sizeof(limits),"\"min\":%u,\"max\":%u,\"step\":1,\"command_template\":\"{{ value | int }}\",",setting.min,setting.max);
    else snprintf(limits,sizeof(limits),"\"payload_on\":\"ON\",\"payload_off\":\"OFF\",");
    n=snprintf(config,cap,
        "{\"~\":\"%s\",\"name\":\"%s %u %s\",\"unique_id\":\"%s_%s\","
        "\"command_topic\":\"~/%s/set\",\"state_topic\":\"~/%s/state\",%s"
        "\"availability_topic\":\"~/availability\",\"optimistic\":false,\"qos\":0,\"retain\":false,\"entity_category\":\"config\","
        "\"device\":{\"identifiers\":[\"%s\"],\"name\":\"FanARGB C6 Light\"}}",
        base,family,zone,setting.name,base,id,stem,stem,limits,base);
    return n>0&&size_t(n)<cap;
}
inline bool powerDiscoveryRecord(const char* base, bool force, bool enabled, char* topic, size_t topicCapacity,
                                 char* config, size_t configCapacity) {
    const char* component = force ? "button" : "switch";
    const char* entity = force ? "pc_force_off" : "pc_power";
    const int topicSize = snprintf(topic, topicCapacity, "homeassistant/%s/%s/%s/config", component, base, entity);
    if (topicSize < 0 || size_t(topicSize) >= topicCapacity || !configCapacity) return false;
    if (!enabled) { config[0] = 0; return true; }
    const int n = snprintf(config, configCapacity,
        "{\"~\":\"%s\",\"name\":\"%s\",\"unique_id\":\"%s_%s\","
        "\"command_topic\":\"~/pc/%s\",%s"
        "\"availability\":[{\"topic\":\"~/availability\"},{\"topic\":\"~/pc/%savailability\"}],"
        "\"availability_mode\":\"all\",\"qos\":0,\"retain\":false,\"icon\":\"%s\","
        "\"device\":{\"identifiers\":[\"%s\"],\"name\":\"FanARGB C6 Light\",\"model\":\"ESP32-C6 Light\"}}",
        base, force ? "PC Force Off" : "PC Power", base, entity, force ? "force_off/set" : "set",
        force ? "\"payload_press\":\"PRESS\"," :
                "\"state_topic\":\"~/pc/state\",\"payload_on\":\"ON\",\"payload_off\":\"OFF\",\"optimistic\":false,",
        force ? "force_off/" : "", force ? "mdi:power-plug-off" : "mdi:desktop-tower", base);
    return n > 0 && size_t(n) < configCapacity;
}
}
