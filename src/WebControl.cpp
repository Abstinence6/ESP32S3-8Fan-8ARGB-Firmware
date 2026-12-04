#include "WebControl.h"
#include "MetadataWire.h"
#if FANARGB_LAN_OTA
#include "FirmwareBuild.h"
#include "PinMapSettings.h"
#include "WebFaultReset.h"
#include <sys/socket.h>
#include <errno.h>
#include <stdio.h>
#include <stdarg.h>
namespace webcontrol {
namespace {
#include "WebDashboardPage.h"
const char* fanMode(CoolingController::Mode m) {
    return m==CoolingController::Mode::Auto?"auto":m==CoolingController::Mode::Manual?"manual":
           m==CoolingController::Mode::FixedRpm?"rpm":"calibration";
}
const char* lightMode(ArgbController::Mode m) {
    switch(m) {
        case ArgbController::Mode::Off:return "OFF";
        case ArgbController::Mode::Solid:return "SOLID";
        case ArgbController::Mode::Rainbow:return "RAINBOW";
        case ArgbController::Mode::External:return "EXTERNAL";
        case ArgbController::Mode::Effect:return "EFFECT";
        case ArgbController::Mode::Reactive:return "REACTIVE";
        case ArgbController::Mode::Audio:return "AUDIO";
    }
    return "unknown";
}
bool append(char* out,size_t capacity,size_t& used,const char* fmt,...) {
    if(used>=capacity)return false;
    va_list ap;va_start(ap,fmt);const int n=vsnprintf(out+used,capacity-used,fmt,ap);va_end(ap);
    if(n<0||static_cast<size_t>(n)>=capacity-used)return false;
    used+=static_cast<size_t>(n);return true;
}
}
Service& service(){static Service s;return s;}
bool Service::begin(){
    // Same trusted-LAN policy as TCP control. Old web keys are not read.
    ready_=storage_.begin("fanweb-v2",false);
    enabled_=false;
    if(!ready_)return false;
    uint8_t flag=1;
    const size_t n=storage_.getBytesLength("enabled");
    if(n&&(n!=sizeof(flag)||storage_.getBytes("enabled",&flag,sizeof(flag))!=sizeof(flag)||flag>1)){
        ready_=false;return false;
    }
    enabled_=flag!=0;return true;
}
bool Service::setEnabled(bool enabled){
    if(!ready_)return false;
    if(enabled_==enabled)return true;
    const uint8_t flag=enabled?1:0;
    if(storage_.putBytes("enabled",&flag,sizeof(flag))!=sizeof(flag))return false;
    enabled_=enabled;suspend();return true;
}
void Service::status(Stream& out) const{
    out.print(F("WEB READY="));out.print(ready_?1:0);
    out.print(F(" ENABLED="));out.print(enabled_?1:0);
    out.print(F(" IP="));
    if(WiFi.status()==WL_CONNECTED)out.print(WiFi.localIP().toString().c_str());else out.print("-");
    out.println(F(" PORT=8080"));
}
void Service::drop(){
    client_.stop();phase_=0;received_=headerAt_=headerSize_=bodyAt_=bodySize_=0;body_=nullptr;
}
void Service::suspend(){if(phase_)drop();if(listening_){server_.end();listening_=false;}}
void Service::reply(const char* status,const char* content,const char* type){
    body_=content;bodySize_=strlen(content);bodyAt_=headerAt_=0;
    const int n=snprintf(headers_,sizeof(headers_),"HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %u\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\nReferrer-Policy: no-referrer\r\nContent-Security-Policy: default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; connect-src 'self'; base-uri 'none'; frame-ancestors 'none'\r\n\r\n",status,type,static_cast<unsigned>(bodySize_));
    if(n<=0||static_cast<size_t>(n)>=sizeof(headers_)){drop();return;}
    headerSize_=n;phase_=2;
}
void Service::state(FanController& fans,CoolingController& cooling,ArgbController& leds,uint32_t now){
    size_t used=0;
    bool ok=append(response_,sizeof(response_),used,"{\"release\":\"%s\",\"uptime\":%lu,\"fans\":[",FANARGB_RELEASE_VERSION,static_cast<unsigned long>(now/1000U));
    for(uint8_t ch=0;ch<board::kChannelCount&&ok;++ch){
        char rpm[16]="null",temp[16]="null";
        if(fans.tachReliable(ch))snprintf(rpm,sizeof(rpm),"%lu",static_cast<unsigned long>(fans.getRpm(ch)));
        if(cooling.temperatureFresh(ch,now))snprintf(temp,sizeof(temp),"%u",static_cast<unsigned>(cooling.temperature(ch)));
        ok=append(response_,sizeof(response_),used,"%s{\"available\":%s,\"pwm\":%u,\"rpm\":%s,\"temp\":%s,\"mode\":\"%s\",\"fault\":%s,\"resetAllowed\":%s}",ch?",":"",pinmap::fanEnabled(ch)?"true":"false",static_cast<unsigned>(cooling.appliedPwm(ch)),rpm,temp,fanMode(cooling.mode(ch)),cooling.faulted(ch)?"true":"false",faultResetEligibility(fans,cooling,ch)==FaultResetResult::Cleared?"true":"false");
    }
    ok=ok&&append(response_,sizeof(response_),used,"],\"lights\":[");
    for(uint8_t ch=0;ch<board::kChannelCount&&ok;++ch)
        ok=append(response_,sizeof(response_),used,"%s{\"available\":%s,\"mode\":\"%s\",\"brightness\":%u,\"pattern\":%u,\"group\":%u}",ch?",":"",pinmap::argbEnabled(ch)?"true":"false",lightMode(leds.getMode(ch)),static_cast<unsigned>(leds.getBrightness(ch)),static_cast<unsigned>(leds.effect(ch).pattern),static_cast<unsigned>(leds.groupOwner(ch)));
    ok=ok&&append(response_,sizeof(response_),used,"],\"groups\":[");
    for(uint8_t slot=1;slot<=board::kChannelCount&&ok;++slot){
        const auto& g=leds.group(slot);
        ok=append(response_,sizeof(response_),used,"%s{\"configured\":%s,\"mask\":%u,\"pattern\":%u,\"brightness\":%u,\"speed\":%u}",slot>1?",":"",argbeffects::validGroup(g)?"true":"false",static_cast<unsigned>(leds.groupActiveMask(slot)),static_cast<unsigned>(g.scene.pattern),static_cast<unsigned>(g.scene.brightness),static_cast<unsigned>(g.scene.speed));
    }
    ok=ok&&append(response_,sizeof(response_),used,"],\"faultHistory\":[");
    for(uint8_t i=0;i<cooling.faultCount()&&ok;++i){
        const auto f=cooling.faultAt(i);
        ok=append(response_,sizeof(response_),used,"%s{\"channel\":%u,\"code\":%u,\"uptime\":%lu}",i?",":"",static_cast<unsigned>(f.channel),static_cast<unsigned>(f.code),static_cast<unsigned long>(f.uptimeSeconds));
    }
    ok=ok&&append(response_,sizeof(response_),used,"]}");
    reply(ok?"200 OK":"500 Internal Server Error",ok?response_:"{\"error\":\"state\"}","application/json");
}
void Service::poll(FanController& fans,CoolingController& cooling,ArgbController& leds,MqttBridge& mqtt,PortableMetadata& metadata,uint32_t now){
    if(!ready_||!enabled_||WiFi.status()!=WL_CONNECTED){suspend();return;}
    if(!listening_){server_.begin();listening_=true;}
    if(!phase_){client_=server_.available();if(!client_)return;phase_=1;started_=now;received_=0;}
    if(now-started_>(phase_==1?3000U:10000U)){drop();return;}
    if(phase_==2){
        const bool head=headerAt_<headerSize_;
        const char* p=head?headers_+headerAt_:body_+bodyAt_;
        const size_t left=head?headerSize_-headerAt_:bodySize_-bodyAt_;
        if(!left){drop();return;}
        const int sent=::send(client_.fd(),p,left>1024?1024:left,MSG_DONTWAIT);
        if(sent<=0){if(sent<0&&(errno==EAGAIN||errno==EWOULDBLOCK))return;drop();return;}
        if(head)headerAt_+=sent;else bodyAt_+=sent;
        if(headerAt_==headerSize_&&bodyAt_==bodySize_)drop();
        return;
    }
    const size_t room=sizeof(request_)-1-received_;
    if(!room){reply("413 Payload Too Large","{\"error\":\"size\"}","application/json");return;}
    const int got=::recv(client_.fd(),request_+received_,room>512?512:room,MSG_DONTWAIT);
    if(got<=0){if(got<0&&(errno==EAGAIN||errno==EWOULDBLOCK))return;drop();return;}
    received_+=got;request_[received_]=0;
    Action action;
    char host[32];
    const int hostSize=snprintf(host,sizeof(host),"%s:8080",WiFi.localIP().toString().c_str());
    if(hostSize<=0||static_cast<size_t>(hostSize)>=sizeof(host)){drop();return;}
    switch(parseRequest(request_,received_,host,action)){
        case Request::Pending:return;
        case Request::Page:reply("200 OK",kPage,"text/html; charset=utf-8");return;
        case Request::State:state(fans,cooling,leds,now);return;
        case Request::FaultReset:{
            const char* error=nullptr;
            switch(resetFanFault(fans,cooling,action.channel)){
                case FaultResetResult::Unavailable:error="unavailable";break;
                case FaultResetResult::NotFaulted:error="not_faulted";break;
                case FaultResetResult::Blocked:error="blocked";break;
                case FaultResetResult::Unconfirmed:error="unconfirmed";break;
                case FaultResetResult::Cleared:break;
            }
            if(error){
                snprintf(response_,sizeof(response_),"{\"error\":\"%s\"}",error);
                reply("409 Conflict",response_,"application/json");return;
            }
            snprintf(response_,sizeof(response_),"{\"ok\":true,\"channel\":%u,\"fault\":false,\"pwm\":100}",static_cast<unsigned>(action.channel));
            reply("200 OK",response_,"application/json");return;
        }
        case Request::Action:{
            char topic[96];const int n=snprintf(topic,sizeof(topic),"%s/%s",mqtt.baseTopic(),action.topic);
            const bool ok=n>0&&static_cast<size_t>(n)<sizeof(topic)&&mqtt.applyCommand(topic,action.payload,now);
            reply(ok?"200 OK":"409 Conflict",ok?"{\"ok\":true}":"{\"ok\":false}","application/json");return;
        }
        case Request::Metadata:{
            char result[metadatawire::ResponseCapacity];
            const bool ok=metadatawire::executeLine(metadata,action.metadata,now,PortableMetadata::Owner::Web,result);
            strcpy(response_,result);
            reply(ok?"200 OK":"409 Conflict",response_,"text/plain; charset=utf-8");return;
        }
        case Request::Forbidden:reply("403 Forbidden","{\"error\":\"local origin\"}","application/json");return;
        case Request::Invalid:reply("400 Bad Request","{\"error\":\"request\"}","application/json");return;
    }
}
}
#endif
