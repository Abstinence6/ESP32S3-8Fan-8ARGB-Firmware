#pragma once
#include "PortableMetadata.h"
#include <stdio.h>
#include <string.h>

// Shared bounded ASCII protocol for USB, LAN and the local HTTP editor.
// Requests are already split into command and strtok_r continuation.
namespace metadatawire {
constexpr size_t ResponseCapacity=256;
inline bool number(const char* s,uint32_t max,uint32_t& result) {
    if(!s||!*s)return false;
    uint32_t value=0;
    for(;*s;++s) {
        if(*s<'0'||*s>'9')return false;
        const uint32_t d=static_cast<uint32_t>(*s-'0');
        if(d>max||value>(max-d)/10U)return false;
        value=value*10U+d;
    }
    result=value;return true;
}
inline int nibble(char c) {
    if(c>='0'&&c<='9')return c-'0';
    if(c>='A'&&c<='F')return c-'A'+10;
    if(c>='a'&&c<='f')return c-'a'+10;
    return -1;
}
inline bool execute(PortableMetadata& meta,const char* command,char*& save,
                    uint32_t now,PortableMetadata::Owner owner,char (&out)[ResponseCapacity]) {
    auto next=[&save](){return strtok_r(nullptr," \t",&save);};
    auto fail=[&out](){strcpy(out,"ERR META invalid/conflict/NVS");return false;};
    if(!meta.ready()||!command)return fail();
    meta.expire(now);
    if(!strcmp(command,"META?")) {
        if(next())return fail();
        snprintf(out,sizeof(out),"META STATE %u %lu",unsigned(meta.size()),static_cast<unsigned long>(meta.crc()));return true;
    }
    if(strcmp(command,"META"))return fail();
    const char* op=next();
    if(!op)return fail();
    uint32_t crc=0;
    if(!strcmp(op,"BEGIN")) {
        uint32_t base=0,n=0;
        if(!number(next(),UINT32_MAX,base)||!number(next(),PortableMetadata::Capacity,n)||
           !number(next(),UINT32_MAX,crc)||next()||!meta.start(base,static_cast<uint16_t>(n),crc,now,owner))return fail();
        snprintf(out,sizeof(out),"META ACK %lu 0",static_cast<unsigned long>(crc));return true;
    }
    if(!number(next(),UINT32_MAX,crc))return fail();
    if(!strcmp(op,"CANCEL")) {
        if(next())return fail();
        meta.cancel(crc,owner);strcpy(out,"OK META_CANCEL");return true;
    }
    if(!strcmp(op,"COMMIT")) {
        if(next()||!meta.commit(crc,now,owner))return fail();
        snprintf(out,sizeof(out),"OK META_SAVED %lu",static_cast<unsigned long>(crc));return true;
    }
    uint32_t offset=0;
    if(!number(next(),PortableMetadata::Capacity,offset))return fail();
    if(!strcmp(op,"READ")) {
        if(next()||crc!=meta.crc()||offset>=meta.size())return fail();
        const size_t remain=meta.size()-offset;
        const size_t count=remain<PortableMetadata::ChunkSize?remain:PortableMetadata::ChunkSize;
        const int n=snprintf(out,sizeof(out),"META DATA %lu %lu ",static_cast<unsigned long>(crc),static_cast<unsigned long>(offset));
        if(n<0||static_cast<size_t>(n)+2*count>=sizeof(out))return fail();
        static const char digits[]="0123456789ABCDEF";
        for(size_t i=0;i<count;++i) {
            const uint8_t b=meta.data()[offset+i];
            out[n+2*i]=digits[b>>4U];out[n+2*i+1]=digits[b&15U];
        }
        out[n+2*count]=0;return true;
    }
    if(!strcmp(op,"CHUNK")) {
        const char* hex=next();
        const size_t n=hex?strlen(hex):0;
        if(!n||n%2||n>2*PortableMetadata::ChunkSize||next())return fail();
        uint8_t bytes[PortableMetadata::ChunkSize];
        for(size_t i=0;i<n/2;++i) {
            const int hi=nibble(hex[2*i]),lo=nibble(hex[2*i+1]);
            if(hi<0||lo<0)return fail();
            bytes[i]=static_cast<uint8_t>((hi<<4)|lo);
        }
        if(!meta.append(crc,static_cast<uint16_t>(offset),bytes,static_cast<uint16_t>(n/2),now,owner))return fail();
        snprintf(out,sizeof(out),"META ACK %lu %lu",static_cast<unsigned long>(crc),static_cast<unsigned long>(offset+n/2));return true;
    }
    return fail();
}
inline bool executeLine(PortableMetadata& meta,char* line,uint32_t now,
                        PortableMetadata::Owner owner,char (&out)[ResponseCapacity]) {
    char* save=nullptr;const char* command=strtok_r(line," \t",&save);
    return execute(meta,command,save,now,owner,out);
}
}
