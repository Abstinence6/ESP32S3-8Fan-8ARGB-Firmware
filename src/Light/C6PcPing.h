#pragma once
#include "ArgbController.h"
#include "C6Lan.h"
#include <atomic>
#include <ping/ping_sock.h>

// One station-local peer. Only the Light loop can renew presence or touch LEDs.
// The IDF worker may deliver a final callback after stop, so drain it before reuse.
namespace lightnet {
class PcPing {
public:
    void stop() {
        if(handle_&&!stopping_) {
            stopping_=true;
            esp_ping_stop(handle_);
        }
    }
    void poll(ArgbController& leds,uint32_t now,uint32_t local,uint32_t mask) {
        const auto& policy=leds.pcPolicy();
        const uint32_t peer=htonl(policy.address);
        const bool wanted=policy.enabled&&lightpresence::usesPing(policy.source)&&
            lightlan::trustedAddress(peer)&&lightlan::sameSubnetPeer(peer,local,mask);
        if(handle_&&(peer!=target_||!wanted))stop();
        if(stopping_) {
            if(!ended_.load())return;
            esp_ping_delete_session(handle_);
            handle_=nullptr;stopping_=false;
        }
        if(!wanted)return;
        if(!handle_) {
            if(retry_&&now-attempt_<5000U)return;
            retry_=true;attempt_=now;
            esp_ping_config_t config=ESP_PING_DEFAULT_CONFIG();
            config.count=ESP_PING_COUNT_INFINITE;
            config.interval_ms=1000;config.timeout_ms=750;
            ip_addr_set_ip4_u32(&config.target_addr,peer);
            esp_ping_callbacks_t callbacks{};
            callbacks.cb_args=this;
            callbacks.on_ping_success=[](esp_ping_handle_t h,void* context) {
                auto& self=*static_cast<PcPing*>(context);
                ip_addr_t from{};
                if(esp_ping_get_profile(h,ESP_PING_PROF_IPADDR,&from,sizeof(from))==ESP_OK&&
                   IP_IS_V4(&from)&&ip4_addr_get_u32(ip_2_ip4(&from))==self.target_)
                    self.reply_.store(true);
            };
            callbacks.on_ping_end=[](esp_ping_handle_t,void* context) {
                static_cast<PcPing*>(context)->ended_.store(true);
            };
            ended_=false;reply_=false;target_=peer;
            esp_ping_handle_t created=nullptr;
            if(esp_ping_new_session(&config,&callbacks,&created)!=ESP_OK)return;
            if(esp_ping_start(created)!=ESP_OK){esp_ping_delete_session(created);return;}
            handle_=created;retry_=false;
        }
        if(reply_.exchange(false))leds.pcHeartbeat(now,lightpresence::Signal::Ping);
    }
private:
    esp_ping_handle_t handle_=nullptr;
    uint32_t target_=0,attempt_=0;
    bool stopping_=false,retry_=false;
    std::atomic<bool> reply_{false},ended_{false};
};
}
