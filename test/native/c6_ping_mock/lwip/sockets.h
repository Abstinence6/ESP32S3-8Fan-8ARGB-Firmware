#pragma once
#include "inet_chksum.h"
#include <cassert>
#include <cstring>
namespace fakeping {
inline uint32_t peer,from;
inline unsigned starts,stops;
inline uint8_t request[8],response[28];
inline bool ready;
inline void reply(uint32_t addr){
    from=addr;ready=true;
    response[0]=0x45;
    memcpy(response+24,request+4,4);
    response[22]=response[23]=0;
    uint16_t sum=inet_chksum(response+20,8);
    memcpy(response+22,&sum,2);
}
inline int openSocket(int family,int kind,int protocol) {
    assert(family==AF_INET&&kind==SOCK_RAW&&protocol==IPPROTO_ICMP);return 7;
}
inline int closeSocket(int fd){assert(fd==7);++stops;return 0;}
inline int sendEcho(int fd,const void* data,size_t n,int flags,sockaddr* addr,socklen_t) {
    assert(fd==7&&flags==MSG_DONTWAIT&&n==8&&inet_chksum(data,n)==0);
    memcpy(request,data,n);assert(request[0]==8&&request[1]==0);
    peer=reinterpret_cast<sockaddr_in*>(addr)->sin_addr.s_addr;++starts;return 8;
}
inline int readEcho(int fd,void* data,size_t n,int flags,sockaddr* addr,socklen_t*) {
    assert(fd==7&&flags==MSG_DONTWAIT&&n>=28);
    if(!ready)return -1;
    ready=false;reinterpret_cast<sockaddr_in*>(addr)->sin_addr.s_addr=from;
    memcpy(data,response,28);return 28;
}
}
#define socket fakeping::openSocket
#define close fakeping::closeSocket
#define sendto fakeping::sendEcho
#define recvfrom fakeping::readEcho
