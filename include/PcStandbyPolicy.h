#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include <string.h>

// No network probe. Observe incoming complete text or CRC-valid RGB frames.
class PcStandbyPolicy {
public:
    enum Mode : uint8_t { Disabled=0, Pled=1, Port=2, Both=3 };
    struct Config {uint8_t mode=0;uint16_t timeout=30;uint16_t cooldown=60;uint8_t targets=3;};
    static bool valid(const Config& c) {
        return c.mode<=Both&&c.timeout>=15&&c.timeout<=300&&
            c.cooldown>=30&&c.cooldown<=600&&c.targets>=1&&c.targets<=3;
    }
    bool begin(uint32_t now) {
        ready_=storage_.begin("pc-standby-v1",false);
        config_={};reset(now);
        if(!ready_)return false;
        uint8_t bytes[14]={};
        if(storage_.getBytesLength("policy")==0)return true;
        if(storage_.getBytesLength("policy")!=sizeof(bytes)||
           storage_.getBytes("policy",bytes,sizeof(bytes))!=sizeof(bytes))return false;
        for(unsigned i=0;i<7;++i)if(static_cast<uint8_t>(bytes[i]^bytes[i+7])!=255U)return false;
        Config c;
        c.mode=bytes[1];c.timeout=static_cast<uint16_t>(bytes[2]|(bytes[3]<<8U));
        c.cooldown=static_cast<uint16_t>(bytes[4]|(bytes[5]<<8U));c.targets=bytes[6];
        if(bytes[0]!=1||!valid(c))return false;
        config_=c;return true;
    }
    bool configure(const Config& c,uint32_t now) {
        if(!ready_||!valid(c))return false;
        if(config_.mode==c.mode&&config_.timeout==c.timeout&&config_.cooldown==c.cooldown&&config_.targets==c.targets)return true;
        uint8_t bytes[14]={1,c.mode,static_cast<uint8_t>(c.timeout),static_cast<uint8_t>(c.timeout>>8),
            static_cast<uint8_t>(c.cooldown),static_cast<uint8_t>(c.cooldown>>8),c.targets};
        for(unsigned i=0;i<7;++i)bytes[i+7]=static_cast<uint8_t>(~bytes[i]);
        if(storage_.putBytes("policy",bytes,sizeof(bytes))!=sizeof(bytes))return false;
        config_=c;reset(now);return true;
    }
    void noteActivity(uint32_t now) {lastRx_=now;quiet_=false;}
    void update(uint32_t now,bool pledOff) {
        if(!quiet_&&now-lastRx_>=static_cast<uint32_t>(config_.timeout)*1000U)quiet_=true;
        const bool off=(config_.mode==Pled&&pledOff)||(config_.mode==Port&&quiet_)||
                       (config_.mode==Both&&pledOff&&quiet_);
        if(!off){off_=fanDelayDone_=false;return;}
        if(!off_){off_=true;offSince_=now;}
        if(!fanDelayDone_&&now-offSince_>=static_cast<uint32_t>(config_.cooldown)*1000U)fanDelayDone_=true;
    }
    const Config& config() const{return config_;}
    bool ready() const{return ready_;}
    bool quiet() const{return quiet_;}
    bool off() const{return off_;}
    bool argbPaused() const{return off_&&(config_.targets&1U);}
    bool fansPaused() const{return off_&&fanDelayDone_&&(config_.targets&2U);}
    bool trustedOff() const{return fansPaused()&&(config_.mode==Pled||config_.mode==Both);}
private:
    void reset(uint32_t now){lastRx_=offSince_=now;quiet_=off_=fanDelayDone_=false;}
    Preferences storage_;
    Config config_;
    uint32_t lastRx_=0,offSince_=0;
    bool ready_=false,quiet_=false,off_=false,fanDelayDone_=false;
};
