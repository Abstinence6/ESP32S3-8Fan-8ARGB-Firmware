#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>

namespace webcontrol {
enum class Request {Pending, Invalid, Forbidden, Page, State, Action, Metadata, FaultReset};
struct Action {char topic[48]={};char payload[48]={};char metadata[240]={};uint8_t channel=0;};
inline bool allowedTopic(const char* p) {
    if(!p)return false;
    const bool fan=!strncmp(p,"fan/",4),light=!strncmp(p,"light/",6),group=!strncmp(p,"group/",6);
    if(!fan&&!light&&!group)return false;
    p+=fan?4:6;
    if(*p<'1'||*p>'8'||p[1]!='/')return false;
    p+=2;
    if(fan)return !strcmp(p,"set")||!strcmp(p,"duty/set")||!strcmp(p,"rpm/set")||!strcmp(p,"mode/set");
    return !strcmp(p,"set")||!strcmp(p,"effect/set")||!strcmp(p,"brightness/set")||
        (group&&!strcmp(p,"speed/set"))||(light&&!strcmp(p,"rgb/set"));
}
// No credential. Host must be the board's numeric IPv4:8080. POST requires
// a non-simple public header, not a secret, so cross-site forms and fetch
// cannot write through a browser (no CORS/OPTIONS support). The fault reset
// additionally requires an exact same-origin HTTP Origin and explicit intent.
inline Request parseRequest(const char* data,size_t size,const char* expectedHost,Action& action) {
    if(!data||!expectedHost||size>2047||memchr(data,0,size))return Request::Invalid;
    const char* end=strstr(data,"\r\n\r\n");
    if(!end)return Request::Pending;
    const char* line=strstr(data,"\r\n");
    if(!line||line>end)return Request::Invalid;
    const size_t length=line-data;
    const auto same=[&](const char* s){return length==strlen(s)&&!memcmp(data,s,length);};
    const bool page=same("GET / HTTP/1.1")||same("GET / HTTP/1.0");
    const bool state=same("GET /api/state HTTP/1.1")||same("GET /api/state HTTP/1.0");
    const bool post=same("POST /api/action HTTP/1.1")||same("POST /api/action HTTP/1.0");
    const bool meta=same("POST /api/meta HTTP/1.1")||same("POST /api/meta HTTP/1.0");
    const bool reset=same("POST /api/fault/reset HTTP/1.1")||same("POST /api/fault/reset HTTP/1.0");
    if(!page&&!state&&!post&&!meta&&!reset)return Request::Invalid;
    const bool writing=post||meta||reset;
    bool hostSeen=false,hostValid=false,headerSeen=false,localHeader=false,hasLength=false;
    bool originSeen=false,originValid=false;
    size_t bodyLength=0;
    for(const char* p=line+2;p<end;p=line+2) {
        line=strstr(p,"\r\n");
        if(!line||line>end)return Request::Invalid;
        const char* colon=static_cast<const char*>(memchr(p,':',line-p));
        if(!colon||colon==p)return Request::Invalid;
        const char* value=colon+1;
        while(value<line&&(*value==' '||*value=='\t'))++value;
        const char* valueEnd=line;
        while(valueEnd>value&&(valueEnd[-1]==' '||valueEnd[-1]=='\t'))--valueEnd;
        const size_t nameLength=colon-p,valueLength=valueEnd-value;
        if(nameLength==4&&!strncasecmp(p,"Host",4)) {
            if(hostSeen)return Request::Invalid;
            hostSeen=true;hostValid=valueLength==strlen(expectedHost)&&!memcmp(value,expectedHost,valueLength);
        } else if(nameLength==15&&!strncasecmp(p,"X-FanARGB-Local",15)) {
            if(headerSeen)return Request::Invalid;
            headerSeen=true;localHeader=valueLength==1&&*value=='1';
        } else if(reset&&nameLength==6&&!strncasecmp(p,"Origin",6)) {
            if(originSeen)return Request::Invalid;
            originSeen=true;
            const size_t hostLength=strlen(expectedHost);
            originValid=valueLength==7+hostLength&&!memcmp(value,"http://",7)&&!memcmp(value+7,expectedHost,hostLength);
        } else if(nameLength==14&&!strncasecmp(p,"Content-Length",14)) {
            if(hasLength||!valueLength||valueLength>3)return Request::Invalid;
            hasLength=true;
            for(const char* c=value;c<valueEnd;++c) {
                if(*c<'0'||*c>'9')return Request::Invalid;
                bodyLength=bodyLength*10U+(*c-'0');
            }
            if(bodyLength>(meta?239U:95U))return Request::Invalid;
        } else if(nameLength==17&&!strncasecmp(p,"Transfer-Encoding",17))return Request::Invalid;
    }
    const char* body=end+4;
    const size_t headerLength=body-data;
    if(!writing&&bodyLength)return Request::Invalid;
    if(writing&&(!hasLength||!bodyLength))return Request::Invalid;
    if(size<headerLength+bodyLength)return Request::Pending;
    if(size!=headerLength+bodyLength)return Request::Invalid;
    if(!hostValid||(writing&&!localHeader)||(reset&&!originValid))return Request::Forbidden;
    if(page)return Request::Page;
    if(state)return Request::State;
    for(size_t i=0;i<bodyLength;++i)if(body[i]<32||body[i]>126)return Request::Invalid;
    action={};
    if(reset) {
        if(bodyLength!=19||memcmp(body,"channel=",8)||body[8]<'1'||body[8]>'8'||memcmp(body+9,"&confirm=1",10))return Request::Invalid;
        action.channel=static_cast<uint8_t>(body[8]-'0');
        return Request::FaultReset;
    }
    if(meta) {
        if(!((bodyLength==5&&!memcmp(body,"META?",5))||(bodyLength>5&&!memcmp(body,"META ",5))))return Request::Invalid;
        memcpy(action.metadata,body,bodyLength);return Request::Metadata;
    }
    const char* equals=static_cast<const char*>(memchr(body,'=',bodyLength));
    if(!equals)return Request::Invalid;
    const size_t topicLength=equals-body,payloadLength=bodyLength-topicLength-1;
    if(!topicLength||topicLength>=sizeof(action.topic)||!payloadLength||payloadLength>=sizeof(action.payload))return Request::Invalid;
    memcpy(action.topic,body,topicLength);memcpy(action.payload,equals+1,payloadLength);
    return allowedTopic(action.topic)?Request::Action:Request::Invalid;
}
}
