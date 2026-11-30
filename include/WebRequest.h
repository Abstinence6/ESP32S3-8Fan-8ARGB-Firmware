#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>

namespace webcontrol {
enum class Request {Pending, Invalid, Unauthorized, Page, State, Action};
struct Action {char topic[48]={};char payload[48]={};};
inline bool validKey(const char* key) {
    if(!key||strlen(key)!=32)return false;
    for(size_t i=0;i<32;++i)if(!((key[i]>='0'&&key[i]<='9')||(key[i]>='a'&&key[i]<='f')))return false;
    return true;
}
inline bool allowedTopic(const char* p) {
    if(!p)return false;
    const bool fan=!strncmp(p,"fan/",4),light=!strncmp(p,"light/",6),group=!strncmp(p,"group/",6);
    if(!fan&&!light&&!group)return false;
    p+=fan?4:6;
    if(*p<'1'||*p>'8'||p[1]!='/')return false;
    p+=2;
    if(fan)return !strcmp(p,"set")||!strcmp(p,"mode/set");
    return !strcmp(p,"set")||!strcmp(p,"effect/set")||!strcmp(p,"brightness/set")||
        (group&&!strcmp(p,"speed/set"))||(light&&!strcmp(p,"rgb/set"));
}
inline Request parseRequest(const char* data,size_t size,const char* key,Action& action) {
    if(!data||size>2047||memchr(data,0,size))return Request::Invalid;
    const char* end=strstr(data,"\r\n\r\n");
    if(!end)return Request::Pending;
    const char* line=strstr(data,"\r\n");
    if(!line||line>end)return Request::Invalid;
    const size_t length=line-data;
    const auto same=[&](const char* s){return length==strlen(s)&&!memcmp(data,s,length);};
    const bool page=same("GET / HTTP/1.1")||same("GET / HTTP/1.0");
    const bool state=same("GET /api/state HTTP/1.1")||same("GET /api/state HTTP/1.0");
    const bool post=same("POST /api/action HTTP/1.1")||same("POST /api/action HTTP/1.0");
    if(!page&&!state&&!post)return Request::Invalid;
    bool authSeen=false,authorized=false,hasLength=false;
    size_t bodyLength=0;
    for(const char* p=line+2;p<end;p=line+2) {
        line=strstr(p,"\r\n");
        if(!line||line>end)return Request::Invalid;
        const char* colon=static_cast<const char*>(memchr(p,':',line-p));
        if(!colon||colon==p)return Request::Invalid;
        const char* value=colon+1;
        while(value<line&&(*value==' '||*value=='\t'))++value;
        const size_t nameLength=colon-p,valueLength=line-value;
        if(nameLength==13&&!strncasecmp(p,"Authorization",13)) {
            if(authSeen)return Request::Invalid;
            authSeen=true;
            if(valueLength==39&&!memcmp(value,"Bearer ",7)&&validKey(key)) {
                unsigned diff=0;
                for(size_t i=0;i<32;++i)diff|=static_cast<unsigned char>(value[7+i]^key[i]);
                authorized=diff==0;
            }
        } else if(nameLength==14&&!strncasecmp(p,"Content-Length",14)) {
            if(hasLength||!valueLength||valueLength>3)return Request::Invalid;
            hasLength=true;
            for(const char* c=value;c<line;++c) {
                if(*c<'0'||*c>'9')return Request::Invalid;
                bodyLength=bodyLength*10U+(*c-'0');
            }
            if(bodyLength>95)return Request::Invalid;
        } else if(nameLength==17&&!strncasecmp(p,"Transfer-Encoding",17))return Request::Invalid;
    }
    const char* body=end+4;
    const size_t headerLength=body-data;
    if(!post&&bodyLength)return Request::Invalid;
    if(post&&(!hasLength||!bodyLength))return Request::Invalid;
    if(size<headerLength+bodyLength)return Request::Pending;
    if(size!=headerLength+bodyLength)return Request::Invalid; // no pipelining
    if(page)return Request::Page;
    if(!authorized)return Request::Unauthorized;
    if(state)return Request::State;
    const char* equals=static_cast<const char*>(memchr(body,'=',bodyLength));
    if(!equals)return Request::Invalid;
    const size_t topicLength=equals-body,payloadLength=bodyLength-topicLength-1;
    if(!topicLength||topicLength>=sizeof(action.topic)||!payloadLength||payloadLength>=sizeof(action.payload))return Request::Invalid;
    for(size_t i=0;i<bodyLength;++i)if(body[i]<32||body[i]>126)return Request::Invalid;
    action={};memcpy(action.topic,body,topicLength);memcpy(action.payload,equals+1,payloadLength);
    return allowedTopic(action.topic)?Request::Action:Request::Invalid;
}
}
