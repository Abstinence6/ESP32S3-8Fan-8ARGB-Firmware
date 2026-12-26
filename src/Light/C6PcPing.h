#pragma once
#include "ArgbController.h"
#include "C6Lan.h"
#include <cstring>
#include <lwip/sockets.h>
#include <lwip/inet_chksum.h>

// Single local peer, one ICMP Echo per second. Share the network loop with
// the other receivers instead of allocating a separate task and callback queue.
namespace lightnet {
class PcPing {
public:
    void stop() {
        if(fd_>=0)close(fd_);
        fd_=-1;target_=0;pending_=false;
    }
    void poll(ArgbController& leds,uint32_t now,uint32_t local,uint32_t mask) {
        const auto& p=leds.pcPolicy();
        const uint32_t peer=htonl(p.address);
        if(!p.enabled||!lightpresence::usesPing(p.source)||!lightlan::trustedAddress(peer)||
           !lightlan::sameSubnetPeer(peer,local,mask))return stop();
        if(peer!=target_) {
            stop();target_=peer;sent_=now-1000U;
        }
        if(now-sent_>=1000U) {
            sent_=now;pending_=false;
            if(fd_<0)fd_=socket(AF_INET,SOCK_RAW,IPPROTO_ICMP);
            if(fd_<0)return;
            sockaddr_in dest{};dest.sin_family=AF_INET;dest.sin_addr.s_addr=peer;
            ++sequence_;
            uint16_t echo[]={htons(8U<<8),0,htons(0x4c54),htons(sequence_)};
            echo[1]=inet_chksum(echo,sizeof(echo));
            pending_=sendto(fd_,echo,sizeof(echo),MSG_DONTWAIT,
                            reinterpret_cast<sockaddr*>(&dest),sizeof(dest))==sizeof(echo);
            checked_=now;
        }
        if(!pending_||now-sent_>=750U||now-checked_<20U)return;
        checked_=now;
        // lwIP includes the IPv4 header (20..60 bytes). Reject truncation,
        // other peers, stale sequences, non-replies and corrupt ICMP checksums.
        uint8_t packet[69];
        sockaddr_in from{};socklen_t size=sizeof(from);
        const int n=recvfrom(fd_,packet,sizeof(packet),MSG_DONTWAIT,reinterpret_cast<sockaddr*>(&from),&size);
        if(n<28||from.sin_addr.s_addr!=peer||(packet[0]>>4)!=4)return;
        const int h=(packet[0]&15)*4;
        if(h<20||n!=h+8||packet[h]||packet[h+1]||packet[h+4]!=0x4c||packet[h+5]!=0x54||
           packet[h+6]!=(sequence_>>8)||packet[h+7]!=(sequence_&255)||inet_chksum(packet+h,8))return;
        pending_=false;
        leds.pcHeartbeat(now,lightpresence::Signal::Ping);
    }
private:
    int fd_=-1;
    uint32_t target_=0,sent_=0,checked_=0;
    uint16_t sequence_=0;
    bool pending_=false;
};
}
