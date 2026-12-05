#include <cassert>
#include <iostream>
#include <string>
#include "Arduino.h"
#include "MqttBridge.h"
#include "DeviceReadback.h"

static void testQualifiedCooling(MqttBridge& mqtt, FanController& fans, CoolingController& cooling) {
    if (!fans.dcHardwareAvailable()) return;
    constexpr uint8_t ch = 2;
    const std::string fan = std::string(mqtt.baseTopic()) + "/fan/3";
    auto command = [&](const char* suffix, const char* value) {
        return mqtt.applyCommand((fan + suffix).c_str(), value, millis());
    };
    auto update = [&](uint8_t pulses) {
        mock::pulse(board::kFanTachPins[ch], pulses);
        mock::currentMs += 500;
        cooling.setTemperature(ch, 450, millis());
        fans.update(millis());
        cooling.update(millis());
    };
    update(20);
    update(20);
    assert(cooling.startCalibration(ch, millis()));
    assert(!command("/duty/set", "42") && !command("/rpm/set", "1200"));
    assert(!command("/mode/set", "manual") && !command("/mode/set", "auto"));
    for (unsigned i = 0; i < 200 && cooling.calibrationActive(); ++i) {
        const uint8_t duty = fans.getPercent(ch);
        update(duty >= 25 ? duty / 5 + 3 : 0);
    }
    assert(!cooling.calibrationActive() && cooling.hasCalibration(ch));
    for (unsigned i = 0; i < 6; ++i) update(20); // allow post-calibration spinup to finish
    const size_t writes = Preferences::writeCount();
    for (const char* invalid : {"", "-1", "+1", " 1200", "1200rpm", "1200.0", "20001", "65536"})
        assert(!command("/rpm/set", invalid));
    assert(command("/rpm/set", "20000"));
    assert(command("/rpm/set", "1200"));
    assert(cooling.mode(ch) == CoolingController::Mode::FixedRpm);
    assert(mqtt.rpmRequest(ch) == 1200 && mqtt.dutyRequest(ch) == -1);
    update(17);
    update(17);
    assert(cooling.rpmTarget(ch) == 1200 && fans.getRpm(ch) != 1200);
    const auto rpmSnapshot = readback::capture(fans,cooling,ch,millis());
    assert(rpmSnapshot.canSetRpm && rpmSnapshot.rpmRequest == 1200);
    assert(rpmSnapshot.rpm == static_cast<int>(fans.getRpm(ch)) && rpmSnapshot.rpm != rpmSnapshot.rpmRequest);

    assert(command("/duty/set", "42"));
    assert(cooling.mode(ch) == CoolingController::Mode::Manual && fans.getPercent(ch) == 42);
    assert(command("/mode/set", "manual") && fans.getPercent(ch) == 42);
    assert(Preferences::writeCount() == writes);
    cooling.setTemperature(ch, 1100, millis());
    assert(command("/duty/set", "10") && fans.getPercent(ch) == 100);
    assert(mqtt.dutyRequest(ch) == 10 && mqtt.rpmRequest(ch) == -1);
    assert(command("/rpm/set", "1000"));
    mock::currentMs += 500;
    cooling.update(millis());
    assert(fans.getPercent(ch) == 100);
    assert(mqtt.rpmRequest(ch) == 1000);
    assert(cooling.setFixedRpm(ch, 1300)); // e.g. a subsequent USB or LAN command
    assert(mqtt.rpmRequest(ch) == 1300);
    assert(cooling.setManual(ch, 27));
    assert(mqtt.dutyRequest(ch) == 27 && mqtt.rpmRequest(ch) == -1);
    auto snapshot = readback::capture(fans, cooling, ch, millis());
    assert(snapshot.dutyRequest == 27 && snapshot.pwm == 100);
    assert(std::string(snapshot.reason) == "overheat" && std::string(snapshot.tempSource) == "usb");
    snapshot = readback::capture(fans, cooling, ch, millis()+CoolingController::kSensorTimeoutMs+1);
    assert(snapshot.temp == -1 && snapshot.tempSource == nullptr);
    const size_t afterFaultLog = Preferences::writeCount(); // normal safety history may persist
    assert(command("/mode/set", "auto"));
    assert(cooling.mode(ch) == CoolingController::Mode::Auto);
    assert(mqtt.rpmRequest(ch) == -1 && mqtt.dutyRequest(ch) == -1);
    assert(Preferences::writeCount() == afterFaultLog);
}

static void testReadbackJson(FanController& fans, CoolingController& cooling, ArgbController& lights) {
    const uint32_t now = millis();
    const auto state = readback::capture(fans,cooling,0,now);
    assert(state.rpm == -1 && state.partialPwm == fans.dcHardwareAvailable());
    assert(!state.canSetRpm);
    const auto unavailable = readback::capture(fans,cooling,board::kChannelCount,now);
    assert(!unavailable.available && unavailable.pwm == -1 && unavailable.rpm == -1 && !unavailable.canSetAuto);
    assert(lights.setSolid(0,25,0,99));
    lights.setLightingEnabled(false);
    char channel[readback::kChannelCapacity], dashboard[6144], shortBuffer[12];
    assert(!readback::channelJson(shortBuffer,sizeof(shortBuffer),state,lights,0,now));
    assert(!readback::dashboardJson(shortBuffer,sizeof(shortBuffer),fans,cooling,lights,"native",now));
    assert(readback::channelJson(channel,sizeof(channel),state,lights,0,now));
    assert(readback::dashboardJson(dashboard,sizeof(dashboard),fans,cooling,lights,"native",now));
    const std::string wire(channel), http(dashboard);
    assert(wire.find("\"rpm\":null") != std::string::npos);
    assert(wire.find("\"mode\":\"SOLID\"") != std::string::npos);
    assert(wire.find("\"solidColor\":[25,0,99]") != std::string::npos);
    assert(wire.find("\"outputEnabled\":false") != std::string::npos);
    for (const char* key : {"\"fan\":", "\"light\":", "\"group\":"}) {
        const size_t first=wire.find(key)+strlen(key);
        assert(http.find(wire.substr(first,wire.find('}',first)-first+1)) != std::string::npos);
    }
    lights.setLightingEnabled(true);
}

int main() {
    FanController fans;
    ArgbController lights;
    assert(fans.begin());
    assert(lights.begin());
    CoolingController cooling(fans, Serial);
    assert(cooling.begin());
    testReadbackJson(fans,cooling,lights);
    NetworkRgbBridge network(lights);
    MqttBridge mqtt(cooling, fans, lights, network);
    assert(mqtt.begin());
    assert(!mqtt.connected());
    assert(!mqtt.setBroker("", 1883));
    assert(!mqtt.setBroker("127.0.0.1", 0));
    assert(mqtt.setBroker("127.0.0.1", 1883));
    assert(mqtt.setCredentials("fan", "test"));
    assert(mqtt.setEnabled(false));
    assert(mqtt.setEnabled(true));
    MqttBridge afterReboot(cooling, fans, lights, network);
    assert(afterReboot.begin());
    afterReboot.printStatus(Serial);
    assert(Serial.out.find("HOST=127.0.0.1 PORT=1883 AUTH=1") != std::string::npos);
    const std::string base = afterReboot.baseTopic();
    const bool dc = fans.dcHardwareAvailable();
    assert(afterReboot.applyCommand((base+"/fan/1/set").c_str(), "50", 1000) == dc);
    assert(afterReboot.applyCommand((base+"/fan/1/power/set").c_str(), "OFF", 1000) == dc);
    assert(afterReboot.applyCommand((base+"/fan/1/mode/set").c_str(), "auto", 1000));
    assert(fans.getPercent(0) == 100 && cooling.mode(0) == CoolingController::Mode::Auto);
    assert(afterReboot.applyCommand((base+"/fan/1/set").c_str(), "100", 1000));
    assert(!afterReboot.applyCommand((base+"/fan/1/set").c_str(), "101", 1000));
    assert(!afterReboot.applyCommand((base+"/fan/1/set").c_str(), "-1", 1000));
    assert(!afterReboot.applyCommand((base+"/fan/9/set").c_str(), "100", 1000));
    assert(!afterReboot.applyCommand("esp32fan/untrusted/fan/1/set", "100", 1000));
    assert(afterReboot.applyCommand((base+"/fan/1/duty/set").c_str(), "35", 1000) == dc);
    assert(afterReboot.applyCommand((base+"/fan/1/duty/set").c_str(), "100", 1000));
    assert(afterReboot.applyCommand((base+"/fan/1/mode/set").c_str(), "auto", 1000));
    assert(afterReboot.applyCommand((base+"/fan/1/mode/set").c_str(), "manual", 1000));
    assert(cooling.mode(0) == CoolingController::Mode::Manual && fans.getPercent(0) == 100);
    assert(!afterReboot.applyCommand((base+"/fan/1/mode/set").c_str(), "calibration", 1000));
    assert(!afterReboot.applyCommand((base+"/fan/1/mode/set").c_str(), "fixed_rpm", 1000));
    for (const char* invalid : {"", "-1", "+1", " 10", "10 ", "10.0", "1e1", "101", "4294967296"})
        assert(!afterReboot.applyCommand((base+"/fan/1/duty/set").c_str(), invalid, 1000));
    assert(!afterReboot.applyCommand((base+"/fan/01/duty/set").c_str(), "100", 1000));
    assert(!afterReboot.applyCommand((base+"/fan/1/rpm/set").c_str(), "1200", 1000)); // no TACH/calibration
    assert(!afterReboot.applyCommand((base+"/fan/1/temp/set").c_str(), "550", 1200));
    assert(cooling.temperature(0) == 0);
    assert(afterReboot.setExternalTemperatures(true));
    assert(afterReboot.applyCommand((base+"/fan/1/temp/set").c_str(), "550", 1200));
    assert(cooling.temperature(0) == 550);
    // Fresh USB temperature preempts MQTT; MQTT may resume only after expiry.
    cooling.setTemperature(0, 650, 1300);
    assert(!afterReboot.applyCommand((base+"/fan/1/temp/set").c_str(), "250", 1400));
    assert(cooling.temperature(0) == 650);
    assert(afterReboot.applyCommand((base+"/fan/1/temp/set").c_str(), "450", 11500));
    assert(cooling.temperature(0) == 450);
    MqttBridge afterTempReboot(cooling, fans, lights, network);
    assert(afterTempReboot.begin());
    assert(afterTempReboot.externalTemperaturesEnabled());
    assert(!afterReboot.applyCommand((base+"/fan/1/temp/set").c_str(), "1500", 1200));
    assert(afterReboot.applyCommand((base+"/fan/1/mode/set").c_str(), "auto", 1200));
    assert(afterReboot.applyCommand((base+"/light/2/rgb/set").c_str(), "255,0,14", 1200));
    assert(lights.getMode(1) == ArgbController::Mode::Solid);
    assert(!afterReboot.applyCommand((base+"/light/2/rgb/set").c_str(), "256,0,14", 1200));
    assert(afterReboot.applyCommand((base+"/light/2/set").c_str(), "OFF", 1200));
    assert(afterReboot.applyCommand((base+"/light/2/mode/set").c_str(), "SOLID", 1200));
    uint8_t r=0, g=0, b=0;
    assert(lights.solidColor(1, r, g, b) && r == 255 && g == 0 && b == 14);
    assert(lights.getMode(1) == ArgbController::Mode::Solid);
    assert(!afterReboot.applyCommand((base+"/light/2/mode/set").c_str(), "EXTERNAL", 1200));
    assert(!afterReboot.applyCommand((base+"/light/2/mode/set").c_str(), "SOLID ", 1200));
    assert(afterReboot.applyCommand((base+"/light/2/mode/set").c_str(), "OFF", 1200));
    // MQTT reactive slots accept only bounded nonnegative data and never
    // change cooling or 12V outputs. Same slots as USB RVAL.
    assert(afterReboot.applyCommand((base+"/reactive/3/set").c_str(), "883", 2000));
    uint32_t sample = 0;
    assert(lights.reactiveInput(27, 2001, sample) && sample == 883);
    assert(!afterReboot.applyCommand((base+"/reactive/9/set").c_str(), "883", 2000));
    assert(!afterReboot.applyCommand((base+"/reactive/3/set").c_str(), "-1", 2000));
    assert(!afterReboot.applyCommand((base+"/reactive/3/set").c_str(), "10000001", 2000));
    assert(!afterReboot.applyCommand("esp32fan/untrusted/reactive/3/set", "990", 2000));
    assert(fans.getPercent(0) == 100);

    OfflineProfiles offline(cooling,lights);
    assert(offline.begin());
    assert(offline.capture(1));
    AirflowAssistant airflow(fans);
    assert(airflow.begin());
    assert(airflow.configure(0,1,2000,900,80));
    MqttBridge integrated(cooling,fans,lights,network,nullptr,&offline,&airflow);
    assert(integrated.begin());
    assert(integrated.applyCommand((base+"/profile/set").c_str(),"Profile 1",2000));
    assert(offline.active()==1);
    assert(!integrated.applyCommand((base+"/profile/set").c_str(),"Profile 2",2000));
    assert(!integrated.applyCommand((base+"/profile/set").c_str(),"Profile 9",2000));
    assert(integrated.applyCommand((base+"/profile/set").c_str(),"Base",2000));
    assert(!cooling.offlineProfileActive());
    assert(integrated.applyCommand((base+"/light/2/effect/set").c_str(),"EFFECT",2000));
    assert(lights.getMode(1)==ArgbController::Mode::Effect);
    assert(!integrated.applyCommand((base+"/light/2/effect/set").c_str(),"NOTREAL",2000));
    assert(fans.getPercent(0)==100);

    assert(integrated.applyCommand((base+"/audio/set").c_str(),"5,10,20,40",2100));
    assert(lights.audioFresh(2101));
    assert(!integrated.applyCommand((base+"/audio/set").c_str(),"256,5,6,7",2100));
    assert(!integrated.applyCommand((base+"/audio/set").c_str(),"5,5,6,7,8",2100));
    assert(integrated.applyCommand((base+"/light/2/effect/set").c_str(),"AUDIO",2101));
    assert(lights.getMode(1)==ArgbController::Mode::Audio);
    assert(fans.getPercent(0)==100);

    const size_t rgbWrites=Preferences::writeCount();
    assert(integrated.applyCommand((base+"/light/2/effect/set").c_str(),"Interference",2200));
    assert(lights.effect(1).pattern==30);
    assert(integrated.applyCommand((base+"/light/2/brightness/set").c_str(),"123",2200));
    assert(lights.getBrightness(1)==123 && lights.effect(1).brightness==123);
    assert(!integrated.applyCommand((base+"/light/2/brightness/set").c_str(),"256",2200));
    assert(!integrated.applyCommand((base+"/group/1/set").c_str(),"ON",2200));
    argbeffects::Group group;
    group.count=2;group.channels[0]=1;group.channels[1]=2;
    assert(lights.setGroup(1,group));
    assert(integrated.applyCommand((base+"/group/1/effect/set").c_str(),"Dual comet",2200));
    assert(lights.group(1).scene.pattern==19);
    assert(integrated.applyCommand((base+"/group/1/brightness/set").c_str(),"92",2200));
    assert(integrated.applyCommand((base+"/group/1/speed/set").c_str(),"10",2200));
    assert(lights.group(1).scene.brightness==92&&lights.group(1).scene.speed==10);
    assert(!integrated.applyCommand((base+"/light/1/brightness/set").c_str(),"42",2200));
    assert(!integrated.applyCommand((base+"/group/1/speed/set").c_str(),"0",2200));
    assert(integrated.applyCommand((base+"/group/1/set").c_str(),"OFF",2200));
    assert(!integrated.applyCommand((base+"/group/1/speed/set").c_str(),"3",2200));
    assert(integrated.applyCommand((base+"/group/1/set").c_str(),"ON",2200));
    assert(lights.groupActiveMask(1)==3);
    assert(Preferences::writeCount()==rgbWrites&&fans.getPercent(0)==100);

    // Stage multiple MQTT changes without mutating NVS or the active broker.
    const size_t beforeTxWrites = Preferences::writeCount();
    assert(afterReboot.txBegin());
    assert(afterReboot.txSetBroker("new.local", 2883));
    assert(afterReboot.txSetCredentials("operator", "another-password"));
    assert(afterReboot.txSetOptions(true, false, false));
    assert(Preferences::writeCount() == beforeTxWrites);
    MqttBridge stillOld(cooling, fans, lights, network);
    assert(stillOld.begin());
    Serial.out.clear();
    stillOld.printConfig(Serial);
    assert(Serial.out.find("HOST_HEX=3132372E302E302E31") != std::string::npos);
    Preferences::failNextWrite();
    assert(!afterReboot.txCommit());
    assert(Preferences::writeCount() == beforeTxWrites);
    Serial.out.clear();
    afterReboot.printConfig(Serial);
    assert(Serial.out.find("HOST_HEX=3132372E302E302E31") != std::string::npos);
    assert(afterReboot.txCommit());
    assert(Preferences::writeCount() == beforeTxWrites + 1);
    MqttBridge persisted(cooling, fans, lights, network);
    assert(persisted.begin());
    Serial.out.clear();
    persisted.printConfig(Serial);
    assert(Serial.out.find("HOST_HEX=6E65772E6C6F63616C") != std::string::npos);
    assert(Serial.out.find("PORT=2883") != std::string::npos);
    assert(Serial.out.find("DISCOVERY=0 TEMP_ALLOW=0") != std::string::npos);
    assert(!persisted.externalTemperaturesEnabled());
    assert(persisted.txBegin());
    assert(persisted.txSetBroker("temporary", 9999));
    persisted.txCancel();
    assert(Preferences::writeCount() == beforeTxWrites + 1);
    assert(persisted.setBroker("new.local", 2883));
    assert(Preferences::writeCount() == beforeTxWrites + 1); // NVS no-op
    assert(persisted.setCredentials("operator", "another-password"));
    assert(Preferences::writeCount() == beforeTxWrites + 1);
    assert(persisted.setDiscovery(false));
    assert(Preferences::writeCount() == beforeTxWrites + 1);
    testQualifiedCooling(persisted, fans, cooling);
    std::cout << "PASS: MQTT NVS, fan interlock, temp and ARGB routing\n";
}
