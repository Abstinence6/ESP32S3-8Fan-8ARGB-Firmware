#include <cassert>
#include <iostream>
#include <string>
#include "Arduino.h"
#include "MqttBridge.h"
#include "PinMapSettings.h"

int main() {
    FanController fans;assert(fans.begin());
    ArgbController leds;assert(leds.begin());
    CoolingController cooling(fans,Serial);assert(cooling.begin());
    NetworkRgbBridge network(leds);
    MqttBridge mqtt(cooling,fans,leds,network);assert(mqtt.begin());
    const std::string base=mqtt.baseTopic();
    auto command=[&](const char* suffix,const char* value){
        return mqtt.applyCommand((base+suffix).c_str(),value,mock::currentMs);
    };
    const auto writes=Preferences::writeCount();
    assert(cooling.masterFansEnabled()&&leds.lightingEnabled());
    assert(!command("/all/argb/set","false"));
    assert(!command("/all/fans/set","1"));
    assert(!mqtt.applyCommand("esp32fan/other/all/argb/set","OFF",0));

    argbeffects::Group group;
    group.count=2;group.channels[0]=1;group.channels[1]=2;
    assert(leds.setGroup(1,group));
    assert(leds.setSolid(2,255,255,255));
    assert(leds.setRuntimeBrightness(2,255));
    uint32_t idle=0;
    for(uint8_t ch=0;ch<board::kChannelCount;++ch)idle+=leds.pixelCount(ch);
    assert(leds.estimatedFullCurrent()>idle);
    assert(command("/all/argb/set","OFF"));
    assert(!leds.lightingEnabled()&&leds.estimatedFullCurrent()==idle);
    assert(leds.groupActiveMask(1)==3);
    const uint8_t pixel[]={255,255,255};
    assert(leds.setPixels(3,pixel,1)); // host/OpenRGB cannot unmute
    assert(command("/light/3/rgb/set","0,255,255"));
    assert(command("/group/1/effect/set","Dual comet"));
    assert(leds.identify(4,0));
    leds.update(40);
    assert(leds.estimatedFullCurrent()==idle);
    leds.setSafetyWarning(4,2); // pre-existing diagnostic priority
    leds.update(80);
    assert(leds.estimatedFullCurrent()>idle);
    leds.setSafetyWarning(4,0);
    assert(leds.estimatedFullCurrent()==idle);
    assert(command("/all/argb/set","ON"));
    assert(leds.lightingEnabled()&&leds.estimatedFullCurrent()>idle);
    assert(leds.groupActiveMask(1)==3&&leds.group(1).scene.pattern==19);
    assert(leds.getMode(3)==ArgbController::Mode::External);
    assert(Preferences::writeCount()==writes);

    auto allDuty=[&](uint8_t expected){
        for(uint8_t ch=0;ch<board::kChannelCount;++ch)
            if(pinmap::fanEnabled(ch))assert(fans.getPercent(ch)==expected);
    };
    auto temps=[&](uint16_t temp){
        for(uint8_t ch=0;ch<board::kChannelCount;++ch)
            if(pinmap::fanEnabled(ch))cooling.setTemperature(ch,temp,mock::currentMs);
    };
    if(!fans.dcHardwareAvailable()) {
        assert(!command("/all/fans/set","OFF"));
        assert(cooling.masterFansEnabled());allDuty(100);
    } else {
        assert(command("/all/fans/set","OFF")); // startup/no samples => fail ON
        assert(!cooling.masterFansEnabled()&&!cooling.masterFansStopped());allDuty(100);
        mock::currentMs=5000;temps(350);
        cooling.update(mock::currentMs);
        assert(cooling.masterFansStopped());allDuty(0);
        assert(command("/fan/1/set","75")); // latent preference only
        assert(cooling.mode(0)==CoolingController::Mode::Manual);allDuty(0);
        mock::currentMs+=250;temps(440);cooling.update(mock::currentMs);
        assert(cooling.masterFansStopped());allDuty(0);
        mock::currentMs+=250;temps(450);cooling.update(mock::currentMs);
        assert(!cooling.masterFansStopped());allDuty(100);
        mock::currentMs+=250;temps(420);cooling.update(mock::currentMs);
        allDuty(100); // hysteresis
        mock::currentMs+=250;temps(350);cooling.update(mock::currentMs);
        allDuty(0);
        mock::currentMs+=250;cooling.setTemperature(1,950,mock::currentMs);
        cooling.update(mock::currentMs);allDuty(100);
        mock::currentMs+=250;temps(350);cooling.update(mock::currentMs);allDuty(0);
        mock::currentMs+=CoolingController::kSensorTimeoutMs+1U;
        cooling.update(mock::currentMs);allDuty(100);
        mock::currentMs+=250;temps(350);cooling.update(mock::currentMs);allDuty(0);
        assert(command("/all/fans/set","ON"));
        assert(cooling.masterFansEnabled()&&!cooling.masterFansStopped());
        for(int i=0;i<8;++i){mock::currentMs+=250;temps(350);cooling.update(mock::currentMs);}
        assert(fans.getPercent(0)==75);
        assert(cooling.mode(0)==CoolingController::Mode::Manual);
        assert(command("/all/fans/set","OFF"));
        assert(!cooling.startCalibration(0,mock::currentMs));
        // Independent PC gate: a trusted PLED shutdown can survive expired
        // host telemetry, but silence alone never waives sensor safety.
        assert(command("/all/fans/set","ON"));
        mock::currentMs+=CoolingController::kSensorTimeoutMs+250U;
        cooling.setPcStandby(true,false,0,mock::currentMs);allDuty(100);
        cooling.setPcStandby(true,true,0,mock::currentMs);allDuty(0);
        assert(cooling.masterFansEnabled()&&cooling.pcStandby());
        assert(command("/all/fans/set","ON"));allDuty(0);
        cooling.setPcStandby(true,true,1,mock::currentMs);allDuty(100);
        cooling.setHardwareTemperature(0,350,mock::currentMs,false);
        cooling.update(mock::currentMs+250);allDuty(0);
        cooling.setHardwareTemperature(0,950,mock::currentMs+250,false);
        cooling.update(mock::currentMs+500);allDuty(100);
        cooling.setHardwareTemperature(0,350,mock::currentMs+500,false);
        cooling.update(mock::currentMs+750);allDuty(0);
        cooling.setPcStandby(false,false,1,mock::currentMs+750);allDuty(100);
        assert(cooling.masterFansEnabled()&&!cooling.pcStandby());
        assert(leds.lightingEnabled());
        leds.setPcStandby(true);assert(!leds.lightingOutputEnabled());
        assert(command("/all/argb/set","OFF"));leds.setPcStandby(false);
        assert(!leds.lightingOutputEnabled());
        CoolingController restarted(fans,Serial);assert(restarted.begin());
        assert(restarted.masterFansEnabled()&&!restarted.masterFansStopped());allDuty(100);
    }
    std::cout<<"PASS: HA master switches, stream blackout, hysteresis and fail-on safety\n";
}
