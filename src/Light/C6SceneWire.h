#pragma once
#include "ArgbController.h"
#include "MetadataWire.h"
#include <cstring>

namespace c6scene {
inline bool number(const char* text,uint32_t max,uint32_t& out) {
    return metadatawire::number(text,max,out);
}
inline bool signedBasis(const char* text,int16_t& out) {
    if(!text||!*text)return false;
    const bool negative=*text=='-';if(negative)++text;
    uint32_t value=0;if(!number(text,1000,value))return false;
    out=negative?-int16_t(value):int16_t(value);return true;
}
inline void policy(Stream& out,const ArgbController& leds,bool extended=false) {
    const auto& p=leds.pcPolicy();
    out.print(F("PCPOLICY ENABLED="));out.print(p.enabled?1:0);
    out.print(F(" TIMEOUT_MS="));out.print(p.timeoutMs);
    out.print(F(" STARTUP="));out.print(p.waitAtBoot?"WAIT":"STANDALONE");
    out.print(F(" HOST_EVENTS="));out.print(p.hostEvents?1:0);
    if(extended) {
        out.print(F(" SOURCE="));out.print(unsigned(p.source));
        out.print(F(" IPV4="));out.print(static_cast<unsigned long>(p.address));
    }
    out.print(F(" RESTORE_STREAM="));out.println(p.restoreStream?1:0);
}
inline void spatial(Stream& out,const ArgbController& leds,bool snapshot=false) {
    const auto* box=leds.spatialDimensions();uint8_t mask=0;
    for(uint8_t ch=0;ch<board::kChannelCount;++ch)
        if(argbeffects::validSpatialGeometry(leds.spatialGeometry(ch)))mask|=1U<<ch;
    if(snapshot) {
        out.print(F("SPATIAL3D VERSION=2 REV="));out.print(static_cast<unsigned long>(leds.spatialRevision()));
        out.print(F(" X="));
    } else out.print(F("SPATIAL3D VERSION=1 X="));
    out.print(box[0]);out.print(F(" Y="));out.print(box[1]);
    out.print(F(" Z="));out.print(box[2]);out.print(F(" MASK="));out.println(mask);
    for(uint8_t ch=0;ch<board::kChannelCount;++ch) {
        const auto& g=leds.spatialGeometry(ch);
        out.print(F("SPATIAL3D_CH CH="));out.print(ch+1);
        out.print(F(" KIND="));out.print(g.kind==1?"FAN":g.kind==2?"STRIP":"NONE");
        out.print(F(" CENTER="));for(uint8_t i=0;i<3;++i){if(i)out.print(F(","));out.print(g.center[i]);}
        out.print(F(" U="));for(uint8_t i=0;i<3;++i){if(i)out.print(F(","));out.print(g.u[i]);}
        out.print(F(" V="));for(uint8_t i=0;i<3;++i){if(i)out.print(F(","));out.print(g.v[i]);}
        out.print(F(" SIZE="));out.println(g.size);
    }
    out.println(F("SPATIAL3D_END"));
}
// USB and authenticated LAN share the main loop. Freeze all channels once.
// A newer snapshot invalidates outstanding pages, even across transports.
inline void outputPage(Stream& out, const ArgbController& leds, uint32_t token, uint32_t offset) {
    static uint8_t frame[1 + board::kChannelCount * (2 + 3 * board::kMaxArgbPixelsPerFrame)];
    static uint16_t id = 0, size = 0;
    constexpr uint16_t page = 480; // hex + header fits the 1024-byte CDC queue
    if (!offset && !token) {
        if (!++id) ++id;
        size = leds.copyOutput(frame);
    } else if (!offset || token != id || offset % page) {
        out.println(F("ERR frame")); return;
    }
    if (offset >= size) { out.println(F("ERR frame")); return; }
    static char line[1000];
    unsigned n = snprintf(line, sizeof(line), "LEDFRAME %u %u %u ", unsigned(id), unsigned(offset), unsigned(size));
    constexpr char hex[] = "0123456789abcdef";
    for (uint32_t i = offset; i < size && i < offset + page; ++i) {
        line[n++] = hex[frame[i] >> 4];
        line[n++] = hex[frame[i] & 15];
    }
    line[n++] = '\r'; line[n++] = '\n';
    out.write(reinterpret_cast<const uint8_t*>(line), n);
}
template<typename Next>
bool spatialShape(Next next,argbeffects::SpatialGeometry& g,bool allowNone) {
    const char* kind=next();if(!kind)return false;
    if(!strcmp(kind,"FAN"))g.kind=1;
    else if(!strcmp(kind,"STRIP"))g.kind=2;
    else if(!allowNone||strcmp(kind,"NONE"))return false;
    for(uint8_t i=0;i<3;++i){uint32_t value=0;if(!number(next(),1000,value))return false;g.center[i]=value;}
    for(uint8_t i=0;i<3;++i)if(!signedBasis(next(),g.u[i]))return false;
    for(uint8_t i=0;i<3;++i)if(!signedBasis(next(),g.v[i]))return false;
    uint32_t size=0;if(!number(next(),1000,size))return false;g.size=size;
    const argbeffects::SpatialGeometry empty{};
    return g.kind?argbeffects::validSpatialGeometry(g):!memcmp(&g,&empty,sizeof(g));
}
template<typename Next,typename End>
bool run(const char* command,Stream& out,ArgbController& leds,Next next,End end) {
    const auto error=[&](){out.println(F("ERR arguments"));return true;};
    if(!strcmp(command,"LEDFRAME?")) {
        uint32_t token,offset;
        if(!number(next(),65535,token)||!number(next(),65535,offset)||!end())return error();
        outputPage(out,leds,token,offset);
        return true;
    }
    if(!strcmp(command,"PCPOLICY?")){if(!end())return error();policy(out,leds);return true;}
    if(!strcmp(command,"PCPOLICY")) {
        const char* op=next();uint32_t enabled=0,timeout=0,wait=0,events=0,restore=0;
        if(op&&!strcmp(op,"GET2")){if(!end())return error();policy(out,leds,true);return true;}
        const bool extended=op&&!strcmp(op,"SET2");
        if(!op||(!extended&&strcmp(op,"SET"))||!number(next(),1,enabled)||!number(next(),600000,timeout)||
           !number(next(),1,wait)||!number(next(),1,events)||!number(next(),1,restore))return error();
        lightpresence::Policy p{bool(enabled),timeout,bool(wait),bool(events),bool(restore)};
        // Legacy clients may change the timer without resetting a newer source.
        p.source=leds.pcPolicy().source;p.address=leds.pcPolicy().address;
        if(extended) {
            uint32_t source;
            if(!number(next(),3,source)||!number(next(),UINT32_MAX,p.address))return error();
            p.source=lightpresence::Source(source);
        }
        if(!end()||!lightpresence::valid(p))return error();
        out.println(leds.setPcPolicy(p)?"OK PCPOLICY_SAVED":"ERR PCPOLICY NVS");return true;
    }
    if(!strcmp(command,"PCHOST?")) {
        if(!end())return error();
        out.print(F("PCHOST STATE="));out.print(lightpresence::hostName(leds.pcHostState()));
        out.print(F(" AGE_MS="));out.println(leds.pcHostAgeMs(millis()));return true;
    }
    if(!strcmp(command,"PCHOST")) {
        const char* value=next();if(!value||!end())return error();
        lightpresence::HostState state;
        if(!strcmp(value,"UNKNOWN"))state=lightpresence::HostState::Unknown;
        else if(!strcmp(value,"AWAKE"))state=lightpresence::HostState::Awake;
        else if(!strcmp(value,"SUSPEND"))state=lightpresence::HostState::Suspend;
        else if(!strcmp(value,"SESSION_END"))state=lightpresence::HostState::SessionEnd;
        else return error();
        leds.pcHostState(state,millis());out.println(F("OK PCHOST"));return true;
    }
    if(!strcmp(command,"SPATIAL3D?")){if(!end())return error();spatial(out,leds);return true;}
    if(!strcmp(command,"SPATIAL3D")) {
        const char* op=next();if(!op)return error();
        if(!strcmp(op,"SNAPSHOT")){if(!end())return error();spatial(out,leds,true);return true;}
        if(!strcmp(op,"APPLY")) {
            uint32_t revision=0;uint16_t dimensions[3]={};
            argbeffects::SpatialGeometry channels[board::kChannelCount]={};
            if(!number(next(),UINT32_MAX,revision))return error();
            for(uint8_t i=0;i<3;++i){uint32_t value=0;if(!number(next(),1000,value))return error();dimensions[i]=value;}
            if(!argbeffects::validSpatialDimensions(dimensions))return error();
            for(auto& g:channels)if(!spatialShape(next,g,true))return error();
            if(!end())return error();
            using Result=ArgbController::SpatialApplyResult;
            switch(leds.configureSpatialLayout(revision,dimensions,channels)) {
            case Result::Saved:
                out.print(F("OK SPATIAL3D_SAVED REV="));out.println(static_cast<unsigned long>(leds.spatialRevision()));break;
            case Result::Conflict:out.println(F("ERR SPATIAL3D conflict"));break;
            case Result::Invalid:out.println(F("ERR SPATIAL3D invalid"));break;
            case Result::StorageError:out.println(F("ERR SPATIAL3D NVS"));break;
            }
            return true;
        }
        if(!strcmp(op,"BOX")) {
            uint32_t x=0,y=0,z=0;
            if(!number(next(),1000,x)||!number(next(),1000,y)||!number(next(),1000,z)||!end()||
               x<160||y<160||z<160)return error();
            out.println(leds.configureSpatialBox(x,y,z)?"OK SPATIAL3D_SAVED":"ERR SPATIAL3D NVS");return true;
        }
        if(strcmp(op,"SET"))return error();
        uint32_t ch=0;if(!number(next(),board::kChannelCount,ch)||!ch)return error();
        argbeffects::SpatialGeometry g{};
        if(!spatialShape(next,g,false)||!end())return error();
        out.println(leds.configureSpatialGeometry(ch-1,g)?"OK SPATIAL3D_SAVED":"ERR SPATIAL3D NVS");return true;
    }
    return false;
}
}
