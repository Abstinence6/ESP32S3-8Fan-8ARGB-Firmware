#pragma once
#include <arpa/inet.h>
#include <stdint.h>
inline uint16_t inet_chksum(const void* data,uint16_t size) {
    auto p=static_cast<const uint8_t*>(data);uint32_t sum=0;
    for(int i=0;i<size;i+=2)sum+=(p[i]<<8)|p[i+1];
    while(sum>>16)sum=(sum&65535)+(sum>>16);
    return htons(uint16_t(~sum));
}
