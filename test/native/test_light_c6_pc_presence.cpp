#include <cassert>
#include <iostream>
#include "Arduino.h"
#include "ArgbController.h"
#include "LightPcPresence.h"
#include "Preferences.h"
#include "seed_light_c6_pins.h"

using lightpresence::State;

static void drive(ArgbController& leds,uint32_t now) {
    for(unsigned i=0;i<8;++i) {
        mock::currentMs=now+i*6;
        leds.update(millis());
    }
}
static void black(uint8_t pin) {
    for(auto pixel:Adafruit_NeoPixel::shown(pin)) assert(pixel==0);
}
static void reset(const char* pins) {
    Preferences::reset();mock::currentMs=0;
    seedLightC6Pins(pins);
}

static void checkTimer() {
    lightpresence::Watchdog watch;
    watch.begin(0);
    assert(watch.state(0)==State::Unarmed && watch.remainingMs(0)==0);
    watch.poll(UINT32_MAX);
    watch.poll(0);
    assert(watch.state(0)==State::Unarmed && !watch.paused());
    watch.heartbeat(1000);
    assert(watch.state(30999)==State::Alive && watch.remainingMs(30999)==1);
    watch.poll(31000);
    assert(watch.state(31000)==State::Absent && watch.remainingMs(31000)==0);
    // Expired presence cannot spontaneously return after the 32-bit wrap.
    watch.poll(0);
    assert(watch.state(0)==State::Absent && watch.remainingMs(0)==0);
    watch.heartbeat(UINT32_MAX-999U);
    assert(watch.state(28999)==State::Alive && watch.remainingMs(28999)==1);
    watch.poll(29000);
    assert(watch.state(29000)==State::Absent);
    watch.heartbeat(40000);
    assert(watch.state(40000)==State::Alive && watch.remainingMs(40000)==30000);
    // Reading the countdown repeatedly never renews it.
    for(uint32_t now=40000;now<70000;now+=1000) assert(watch.remainingMs(now)==70000-now);
    assert(watch.state(70000)==State::Absent);
}

static void checkSceneAndStorage() {
    reset("18 19 20 -1 -1 -1 -1 -1");
    ArgbController leds;
    assert(leds.begin());
    for(uint8_t ch=0;ch<3;++ch) assert(leds.configureStrip(ch,12,false));
    assert(leds.configureFanLeds(0,8,4));
    argbeffects::Group g;
    g.count=2;g.channels[0]=1;g.channels[1]=2;g.layout=11;
    g.scene={1,{30,50,70},{30,50,70},3,123,0};
    for(auto& xy:g.xy) {xy[0]=200;xy[1]=200;}
    assert(leds.setGroup(1,g));
    assert(leds.setBrightness(0,77));
    assert(leds.setOff(2));
    assert(leds.flushLastLighting());
    const auto writes=Preferences::writeCount();
    drive(leds,100);
    const auto before=Adafruit_NeoPixel::shown(18);
    assert(before[0]!=0 && leds.pcPresenceState(millis())==State::Unarmed);
    black(20);
    drive(leds,90000);
    assert(leds.lightingOutputEnabled() && Adafruit_NeoPixel::shown(18)==before);
    mock::currentMs=100000;leds.pcHeartbeat(millis());
    drive(leds,130000);
    assert(!leds.pcStandby() && !leds.lightingOutputEnabled());
    assert(leds.pcPresenceState(millis())==State::Absent);
    assert(leds.groupActiveMask(1)==3 && leds.getMode(0)==ArgbController::Mode::Effect);
    assert(leds.getBrightness(0)==77 && leds.getMode(2)==ArgbController::Mode::Off);
    for(uint8_t pin:{18,19,20}) black(pin);
    assert(Preferences::writeCount()==writes);
    mock::currentMs=140000;leds.pcHeartbeat(millis());
    drive(leds,140000);
    assert(!leds.pcStandby() && Adafruit_NeoPixel::shown(18)==before);
    black(20);
    assert(leds.groupActiveMask(1)==3 && leds.fanGeometry(0).hub==4);
    assert(Preferences::writeCount()==writes);
    // Heartbeats and timeouts do not even attempt an NVS write.
    Preferences::failNextWrite();
    drive(leds,170000);
    leds.pcHeartbeat(millis());
    drive(leds,170100);
    assert(!leds.setBrightness(0,78));
    assert(leds.getStoredBrightness(0)==77 && Preferences::writeCount()==writes);
    // Master-off remains an independent user choice when presence resumes.
    leds.setLightingEnabled(false);
    leds.pcHeartbeat(millis());
    drive(leds,180000);
    assert(!leds.lightingEnabled() && !leds.lightingOutputEnabled());
    black(18);black(19);
    leds.setLightingEnabled(true);
    drive(leds,180100);
    assert(Adafruit_NeoPixel::shown(18)==before);
    // A heartbeat/update cannot undo an independent standby request either.
    leds.setPcStandby(true);
    mock::currentMs=181000;leds.pcHeartbeat(millis());
    drive(leds,181000);
    assert(leds.pcStandby() && !leds.lightingOutputEnabled());
    black(18);black(19);
    leds.setPcStandby(false);
    drive(leds,181100);
    assert(leds.lightingOutputEnabled() && Adafruit_NeoPixel::shown(18)==before);
    // OFF while absent stays OFF after wake and after a controller restart.
    drive(leds,211000);
    assert(!leds.lightingOutputEnabled());
    assert(leds.setOff(0) && leds.flushLastLighting());
    mock::currentMs=212000;leds.pcHeartbeat(millis());
    drive(leds,212000);
    assert(leds.getMode(0)==ArgbController::Mode::Off && leds.groupActiveMask(1)==2);
    black(18);black(20);
    assert(Adafruit_NeoPixel::shown(19)[0]!=0);
    const auto stored=Preferences::writeCount();
    drive(leds,243000);
    ArgbController boot;
    assert(boot.begin());
    assert(boot.pcPresenceState(millis())==State::Unarmed && !boot.pcStandby());
    assert(boot.getMode(0)==ArgbController::Mode::Off && boot.groupActiveMask(1)==2);
    assert(boot.getBrightness(1)==123 && boot.fanGeometry(0).hub==4);
    assert(Preferences::writeCount()==stored);
}

static void checkOverlays() {
    reset("18 -1 -1 -1 -1 -1 -1 -1");
    ArgbController leds;
    assert(leds.begin());
    leds.setSafetyWarning(0,2);
    mock::currentMs=1000;leds.pcHeartbeat(millis());
    drive(leds,1000);
    assert(Adafruit_NeoPixel::shown(18)[0]!=0);
    drive(leds,31000); // Warning pulse is on, but absent-PC output remains black.
    black(18);
    assert(!leds.identify(0,millis()) && !leds.setFirstPixelCalibration(0,true,millis()));
    leds.setSafetyWarning(0,0);
    mock::currentMs=40000;leds.pcHeartbeat(millis());
    assert(leds.setFirstPixelCalibration(0,true,millis()));
    drive(leds,40000);
    assert(Adafruit_NeoPixel::shown(18)[0]!=0);
    const auto writes=Preferences::writeCount();
    drive(leds,70000);
    black(18);
    mock::currentMs=71000;leds.pcHeartbeat(millis());
    drive(leds,71000);
    black(18); // The still-within-60s calibration cannot reappear on wake.
    assert(leds.getMode(0)==ArgbController::Mode::Off);
    // A heartbeat arriving before update() notices expiry also cancels the overlay.
    mock::currentMs=80000;leds.pcHeartbeat(millis());
    assert(leds.setFirstPixelCalibration(0,true,millis()));
    drive(leds,80000);
    mock::currentMs=111000;leds.pcHeartbeat(millis());
    drive(leds,111000);
    black(18);
    assert(Preferences::writeCount()==writes);
}

static void checkHostAwakeAfterExpiry() {
    reset("18 -1 -1 -1 -1 -1 -1 -1");
    ArgbController leds;
    assert(leds.begin());
    mock::currentMs=1000;leds.pcHeartbeat(millis());
    assert(leds.setFirstPixelCalibration(0,true,millis()));
    drive(leds,1000);
    assert(Adafruit_NeoPixel::shown(18)[0]!=0);
    const auto writes=Preferences::writeCount();
    // A fresh host event must preserve a still-valid calibration.
    mock::currentMs=2000;leds.pcHostState(lightpresence::HostState::Awake,millis());
    drive(leds,2000);
    assert(Adafruit_NeoPixel::shown(18)[0]!=0);
    // No update() observes the timeout before AWAKE renews presence. The
    // 60-second calibration is still within its own lifetime, but must end.
    mock::currentMs=32000;
    assert(leds.pcPresenceState(millis())==State::Absent);
    leds.pcHostState(lightpresence::HostState::Awake,millis());
    assert(leds.pcPresenceState(millis())==State::Alive);
    drive(leds,32000);
    black(18);
    assert(leds.getMode(0)==ArgbController::Mode::Off);
    assert(Preferences::writeCount()==writes);
}

static void checkAcceptedFrames() {
    reset("18 -1 -1 -1 -1 -1 -1 -1");
    ArgbController leds;
    assert(leds.begin() && leds.setSolid(0,50,0,0) && leds.flushLastLighting());
    const auto writes=Preferences::writeCount();
    drive(leds,100);
    const auto nativePixels=Adafruit_NeoPixel::shown(18);
    assert(nativePixels[0]!=0);
    const uint8_t rgb[]={25,50,75};
    mock::currentMs=1000;leds.pcHeartbeat(millis());
    drive(leds,31000);
    assert(leds.pcPresenceState(millis())==State::Absent);
    assert(!leds.setPixels(0,nullptr,1));
    assert(!leds.setPixels(0,rgb,0));
    assert(!leds.setPixels(0,rgb,171));
    assert(!leds.setPixels(0,rgb,31));
    assert(!leds.setPixels(1,rgb,1));
    assert(leds.pcPresenceState(millis())==State::Absent);
    // The same setSolid path used by MQTT cannot claim PC presence.
    assert(leds.setSolid(0,50,0,0));
    assert(leds.pcPresenceState(millis())==State::Absent);
    mock::currentMs=32000;
    assert(leds.setPixels(0,rgb,1));
    assert(leds.pcPresenceState(millis())==State::Alive && !leds.pcStandby());
    drive(leds,32000);
    assert(Adafruit_NeoPixel::shown(18)[0]==0x19324b);
    mock::currentMs=36000;
    assert(!leds.setPixels(1,rgb,1));
    assert(leds.pcPresenceRemainingMs(millis())==26000);
    drive(leds,36000);
    assert(leds.getMode(0)==ArgbController::Mode::Solid); // external TTL restores the native scene
    assert(Adafruit_NeoPixel::shown(18)==nativePixels);
    mock::currentMs=63000;leds.pcHeartbeat(millis());
    drive(leds,63000);
    assert(Adafruit_NeoPixel::shown(18)==nativePixels); // Fresh heartbeat restores the native scene, never stale pixels.
    assert(Preferences::writeCount()==writes);
    ArgbController boot;
    assert(boot.begin());
    assert(boot.getMode(0)==ArgbController::Mode::Solid); // temporary RGB never replaced NVS
}

int main() {
    checkTimer();
    checkSceneAndStorage();
    checkOverlays();
    checkHostAwakeAfterExpiry();
    checkAcceptedFrames();
    std::cout << "PASS: C6 PC presence timeout/wrap, scene/OFF/NVS preservation, overlays and RGB acceptance\n";
}
