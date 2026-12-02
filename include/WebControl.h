#pragma once
#include "LanOta.h"
#if FANARGB_LAN_OTA
#include "MqttBridge.h"
#include "WebRequest.h"
#include "PortableMetadata.h"
namespace webcontrol {
class Service {
public:
    bool begin();
    bool setEnabled(bool enabled);
    void status(Stream& out) const;
    bool discoveryReady() { return ready_ && enabled_ && listening_ && static_cast<bool>(server_); }
    void suspend();
    void poll(FanController&,CoolingController&,ArgbController&,MqttBridge&,PortableMetadata&,uint32_t now);
private:
    void drop();
    void reply(const char* status,const char* content,const char* type);
    void state(FanController&,CoolingController&,ArgbController&,uint32_t now);
    Preferences storage_;
    WiFiServer server_{8080};
    WiFiClient client_;
    bool ready_=false,listening_=false;
    bool enabled_=false;
    uint8_t phase_=0;
    uint32_t started_=0;
    char request_[2048]={},response_[4096]={},headers_[640]={};
    size_t received_=0,headerSize_=0,headerAt_=0,bodySize_=0,bodyAt_=0;
    const char* body_=nullptr;
};
Service& service();
}
#endif
