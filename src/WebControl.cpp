#include "WebControl.h"
#if FANARGB_LAN_OTA
#include "FirmwareBuild.h"
#include "PinMapSettings.h"
#include <sys/socket.h>
#include <errno.h>
#include <stdio.h>
#include <stdarg.h>
namespace webcontrol {
namespace {
const char kPage[]=R"WEBPAGE(<!doctype html><html lang="uk"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>FanARGB · Web</title><style>
*{box-sizing:border-box}body{margin:0;background:#101720;color:#dfe8f4;font:15px system-ui}header,main{max-width:920px;margin:auto;padding:16px}
h1{font-size:24px;margin:0 0 8px}h2{font-size:18px}p,small{color:#a7b6c9}
section{border:1px solid #344357;background:#1a2430;border-radius:12px;padding:13px;margin:12px 0}
label{display:block;color:#a7b6c9;font-size:12px;margin:8px 0 3px}input,select,button{font:inherit;max-width:100%;background:#243141;border:1px solid #4a6076;color:#e3ecf7;border-radius:7px;padding:9px}
input[type=password],select{width:100%}button{cursor:pointer}button:disabled{opacity:.5}button.primary{background:#266fa0}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(245px,1fr));gap:10px}.card{border:1px solid #344357;border-radius:8px;padding:12px}
.row{display:flex;gap:8px;align-items:center;flex-wrap:wrap}.row input[type=number]{width:86px}.value{font-size:20px;color:#79cfff;font-weight:600}.warn{color:#ffb571}
</style><header><h1>FanARGB · ESP32</h1><p>Локальне керування · без Windows</p></header><main>
<section><label>Ключ доступу (32 hex)</label><input id="key" type="password" autocomplete="off" maxlength="32"><p>Ключ задається через USB у FanARGB. HTTP без TLS — лише довірена LAN.</p><button class="primary" id="connect">Підключитися</button> <button id="disconnect">Від’єднатися</button><p id="status" role="status">Не підключено</p></section>
<section id="controls" hidden><p id="version"></p><h2>Охолодження</h2><small>Ручний PWM не обходить тепловий захист. Для звичайної роботи обирайте Auto.</small><div id="fans" class="grid"></div><h2>ARGB канали</h2><div id="lights" class="grid"></div><h2>Групові ефекти</h2><small>Геометрію та членство груп налаштовують у Windows. Зміни тут діють у RAM.</small><div id="groups" class="grid"></div></section></main>
<script>
const names=["Gradient","Wave","Breathe","Chase","Comet","Scanner","Rainbow drift","Plasma","Fire","Sparkle","Rain","Gradient flow","Ripple","Starfield","Color wipe","Lava","Aurora","Noise","Dual comet","Collision","Pulse train","Color bands","Theater chase","Twinkle fade","Fireflies","Meteor shower","Ocean","Neon trail","Color shift","Interference"];
const $=id=>document.getElementById(id);let token="",busy=false,session=0,last=null;
function el(tag,text,parent){const e=document.createElement(tag);if(text!==null)e.textContent=text;if(parent)parent.append(e);return e}
function button(p,text,fn){const b=el("button",text,p);b.onclick=fn;return b}
function field(p,label,min,max,value){el("label",label,p);const e=el("input",null,p);e.type="number";e.min=min;e.max=max;e.value=value;return e}
function select(p,label){el("label",label,p);const e=el("select",null,p);names.forEach((n,i)=>{const o=el("option",n,e);o.value=i+1});return e}
function card(p,name){const c=el("div",null,p);c.className="card";el("strong",name,c);return c}
async function request(url,body){const res=await fetch(url,{method:body===undefined?"GET":"POST",headers:{Authorization:"Bearer "+token,...(body===undefined?{}:{"Content-Type":"text/plain"})},body,cache:"no-store"});if(!res.ok)throw Error(res.status===401?"Ключ не прийнято":"ESP32 відхилив команду ("+res.status+")");return res.json()}
function validNumber(e){const v=Number(e.value);return e.value!==""&&Number.isInteger(v)&&v>=Number(e.min)&&v<=Number(e.max)}
async function action(topic,value,input){if(!token||busy)return;if(input&&!validNumber(input)){$("status").textContent="Некоректне значення";return}busy=true;const id=session;try{await request("/api/action",topic+"="+value);if(id===session){$("status").textContent="Команду прийнято; зчитую стан";await refresh(true,id)}}catch(e){if(id===session)$("status").textContent=e.message}finally{busy=false}}
function build(data){for(const id of ["fans","lights","groups"])$(id).replaceChildren();
data.fans.forEach((f,i)=>{const n=i+1,c=card($("fans"),"FAN "+n);el("p","",c).id="f"+n;if(!f.available)return;const p=field(c,"PWM, %",0,100,f.pwm);button(c,"Auto",()=>action("fan/"+n+"/mode/set","auto"));button(c,"Застосувати PWM",()=>action("fan/"+n+"/set",p.value,p))});
data.lights.forEach((l,i)=>{const n=i+1,c=card($("lights"),"ARGB "+n);el("p","",c).id="l"+n;if(!l.available)return;const s=select(c,"Ефект");s.value=l.pattern;button(c,"Застосувати",()=>action("light/"+n+"/effect/set",s.value));button(c,"Off",()=>action("light/"+n+"/set","OFF"));const b=field(c,"Яскравість 0–255",0,255,l.brightness);button(c,"Записати",()=>action("light/"+n+"/brightness/set",b.value,b));const color=el("input",null,c);color.type="color";color.value="#26aaff";button(c,"Колір",()=>{const h=color.value;action("light/"+n+"/rgb/set",[1,3,5].map(i=>parseInt(h.slice(i,i+2),16)).join(","))})});
data.groups.forEach((g,i)=>{const n=i+1,c=card($("groups"),"Група "+n);el("p","",c).id="g"+n;if(!g.configured)return;const s=select(c,"Ефект");s.value=g.pattern;button(c,"Застосувати",()=>action("group/"+n+"/effect/set",s.value));button(c,"On",()=>action("group/"+n+"/set","ON"));button(c,"Off",()=>action("group/"+n+"/set","OFF"));const b=field(c,"Яскравість 0–255",0,255,g.brightness),v=field(c,"Швидкість 1–10",1,10,g.speed);button(c,"Яскравість",()=>action("group/"+n+"/brightness/set",b.value,b));button(c,"Швидкість",()=>action("group/"+n+"/speed/set",v.value,v))})}
function refreshView(d){if(!last||JSON.stringify(d.groups.map(x=>x.configured))!==JSON.stringify(last.groups.map(x=>x.configured))||JSON.stringify(d.fans.map(x=>x.available))!==JSON.stringify(last.fans.map(x=>x.available))||JSON.stringify(d.lights.map(x=>x.available))!==JSON.stringify(last.lights.map(x=>x.available)))build(d);
$("version").textContent="Прошивка: "+d.release+" · uptime "+d.uptime+" с";
d.fans.forEach((f,i)=>{$("f"+(i+1)).textContent=f.available?f.pwm+"% · "+(f.rpm===null?"—":f.rpm)+" RPM · "+(f.temp===null?"—":f.temp/10+" °C")+" · "+(f.fault?"АВАРІЯ":f.mode):"Недоступно"});
d.lights.forEach((l,i)=>{$("l"+(i+1)).textContent=l.available?l.mode+" · "+l.brightness+"/255"+(l.group?" · група "+l.group:""):"Недоступно"});
d.groups.forEach((g,i)=>{$("g"+(i+1)).textContent=g.configured?(g.mask?names[g.pattern-1]+" · mask "+g.mask:"Зупинено")+" · "+g.brightness+"/255 · speed "+g.speed:"Не налаштовано"});last=d;$("controls").hidden=false}
async function refresh(force=false,id=session){if(!token||id!==session||busy&&!force)return;try{const d=await request("/api/state");if(id===session){refreshView(d);$("status").textContent="ESP32 на зв’язку"}}catch(e){if(id===session){$("status").textContent=e.message;$("controls").hidden=true}}}
$("connect").onclick=()=>{const v=$("key").value.trim();if(!/^[a-f0-9]{32}$/.test(v)){$("status").textContent="Потрібно 32 малі hex-символи";return}token=v;$("key").value="";last=null;session++;refresh()};
$("disconnect").onclick=()=>{token="";session++;last=null;$("key").value="";$("controls").hidden=true;$("status").textContent="Не підключено"};
setInterval(()=>refresh(),3000);
</script></html>)WEBPAGE";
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
    ready_=storage_.begin("fanweb-v1",false);
    memset(key_,0,sizeof(key_));
    if(!ready_)return false;
    if(storage_.getBytesLength("key")==sizeof(key_)&&
       storage_.getBytes("key",key_,sizeof(key_))==sizeof(key_)&&key_[32]==0&&validKey(key_))return true;
    memset(key_,0,sizeof(key_));return true; // absent/corrupt is disabled
}
bool Service::setKey(const char* value){
    if(!ready_||!value)return false;
    char next[33]={};
    if(strcmp(value,"OFF")) {
        if(!validKey(value))return false;
        memcpy(next,value,32);
    }
    if(!memcmp(key_,next,sizeof(key_)))return true;
    if(storage_.putBytes("key",next,sizeof(next))!=sizeof(next))return false;
    memcpy(key_,next,sizeof(key_));suspend();return true;
}
void Service::status(Stream& out) const{
    out.print(F("WEB READY="));out.print(ready_?1:0);
    out.print(F(" ENABLED="));out.print(key_[0]?1:0);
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
        ok=append(response_,sizeof(response_),used,"%s{\"available\":%s,\"pwm\":%u,\"rpm\":%s,\"temp\":%s,\"mode\":\"%s\",\"fault\":%s}",ch?",":"",pinmap::fanEnabled(ch)?"true":"false",static_cast<unsigned>(cooling.appliedPwm(ch)),rpm,temp,fanMode(cooling.mode(ch)),cooling.faulted(ch)?"true":"false");
    }
    ok=ok&&append(response_,sizeof(response_),used,"],\"lights\":[");
    for(uint8_t ch=0;ch<board::kChannelCount&&ok;++ch)
        ok=append(response_,sizeof(response_),used,"%s{\"available\":%s,\"mode\":\"%s\",\"brightness\":%u,\"pattern\":%u,\"group\":%u}",ch?",":"",pinmap::argbEnabled(ch)?"true":"false",lightMode(leds.getMode(ch)),static_cast<unsigned>(leds.getBrightness(ch)),static_cast<unsigned>(leds.effect(ch).pattern),static_cast<unsigned>(leds.groupOwner(ch)));
    ok=ok&&append(response_,sizeof(response_),used,"],\"groups\":[");
    for(uint8_t slot=1;slot<=board::kChannelCount&&ok;++slot){
        const auto& g=leds.group(slot);
        ok=append(response_,sizeof(response_),used,"%s{\"configured\":%s,\"mask\":%u,\"pattern\":%u,\"brightness\":%u,\"speed\":%u}",slot>1?",":"",argbeffects::validGroup(g)?"true":"false",static_cast<unsigned>(leds.groupActiveMask(slot)),static_cast<unsigned>(g.scene.pattern),static_cast<unsigned>(g.scene.brightness),static_cast<unsigned>(g.scene.speed));
    }
    ok=ok&&append(response_,sizeof(response_),used,"]}");
    reply(ok?"200 OK":"500 Internal Server Error",ok?response_:"{\"error\":\"state\"}","application/json");
}
void Service::poll(FanController& fans,CoolingController& cooling,ArgbController& leds,MqttBridge& mqtt,uint32_t now){
    if(!ready_||!key_[0]||WiFi.status()!=WL_CONNECTED){suspend();return;}
    if(!listening_){server_.begin();listening_=true;}
    if(!phase_){client_=server_.available();if(!client_)return;phase_=1;started_=now;received_=0;}
    if(now-started_>3000U){drop();return;}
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
    switch(parseRequest(request_,received_,key_,action)){
        case Request::Pending:return;
        case Request::Page:reply("200 OK",kPage,"text/html; charset=utf-8");return;
        case Request::State:state(fans,cooling,leds,now);return;
        case Request::Action:{
            char topic[96];const int n=snprintf(topic,sizeof(topic),"%s/%s",mqtt.baseTopic(),action.topic);
            const bool ok=n>0&&static_cast<size_t>(n)<sizeof(topic)&&mqtt.applyCommand(topic,action.payload,now);
            reply(ok?"200 OK":"409 Conflict",ok?"{\"ok\":true}":"{\"ok\":false}","application/json");return;
        }
        case Request::Unauthorized:reply("401 Unauthorized","{\"error\":\"key\"}","application/json");return;
        case Request::Invalid:reply("400 Bad Request","{\"error\":\"request\"}","application/json");return;
    }
}
}
#endif
