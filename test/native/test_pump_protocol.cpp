#include <cassert>
#include <iostream>
#include <string>
#include "SerialConsole.h"
#include "MqttBridge.h"
#include "DeviceReadback.h"

int main() {
    FanController fans;
    ArgbController leds;
    assert(fans.begin());
    assert(leds.begin());
    CoolingController cooling(fans, Serial);
    assert(cooling.begin());
    SerialConsole console(Serial, fans, leds, cooling);
    console.begin();
    const auto usb = [&](const std::string& input) {
        Serial.out.clear();
        Serial.send(input + "\n");
        console.poll();
        return Serial.out;
    };
    assert(usb("VERSION?").find(" PUMP_NVS=1 ") != std::string::npos);
    const size_t writes = Preferences::writeCount();
    for (const char* bad : {"PUMP? 0", "PUMP? 1 extra", "PUMP SET 1 900 100",
                            "PUMP SET 1 59 100 CONFIRM", "PUMP SET 1 25001 100 CONFIRM",
                            "PUMP SET 1 900 0 CONFIRM", "PUMP SET 1 +900 100 CONFIRM",
                            "PUMP SET 1 900 100 CONFIRM extra", "PUMP OFF 1"}) {
        assert(usb(bad).find("ERR ") == 0);
        assert(Preferences::writeCount() == writes);
    }
    assert(usb("PUMP? 1") == "PUMP CH=1 AVAILABLE=1 STATE=off MIN_RPM=0 RUN_PWM=0\nPUMP_END\n");
    assert(usb("PUMP SET 2 900 100 CONFIRM").find("ERR ") == 0); // missing GPIO
    Preferences::failNextWrite();
    assert(usb("PUMP SET 1 900 100 CONFIRM").find("ERR ") == 0);
    assert(usb("PUMP SET 1 900 100 CONFIRM") == "OK PUMP\n");
    assert(usb("PUMP? 1") == "PUMP CH=1 AVAILABLE=1 STATE=starting MIN_RPM=900 RUN_PWM=100\nPUMP_END\n");
    assert(usb("STATUS").find(" MODE=pump ") != std::string::npos);
    assert(usb("HEALTH 1").find(" MODE=pump\n") != std::string::npos);
    auto json = usb("READBACK 1");
    for (const char* token : {"\"mode\":\"pump\"", "\"pumpState\":\"starting\"", "\"pumpMinRpm\":900",
                              "\"canSetAuto\":false", "\"canSetDuty\":false", "\"canSetRpm\":false",
                              "READBACK_END\n"}) assert(json.find(token) != std::string::npos);
    assert(usb("FAN 1 0").find("ERR ") == 0);
    assert(usb("ALLFAN 100").find("ERR ") == 0);
    assert(usb("AUTO 1").find("ERR ") == 0);
    assert(usb("ALLAUTO") == "OK\n");

    NetworkRgbBridge network(leds);
    MqttBridge mqtt(cooling, fans, leds, network);
    assert(mqtt.begin());
    const std::string base = mqtt.baseTopic();
    for (const auto& cmd : {std::pair<const char*, const char*>{"/fan/1/set", "0"},
                            {"/fan/1/power/set", "OFF"}, {"/fan/1/mode/set", "auto"},
                            {"/fan/1/rpm/set", "0"}, {"/fan/1/pump/set", "OFF"}})
        assert(!mqtt.applyCommand((base + cmd.first).c_str(), cmd.second, millis()));
    assert(fans.getPercent(0) == 100);

    // Web uses the same capture/actuation engine as MQTT and the same guarded reset as its dashboard.
    for (unsigned i = 0; i < 4; ++i) {
        mock::currentMs += 1000;
        fans.update(millis());
        cooling.update(millis());
    }
    json = usb("READBACK 1");
    assert(json.find("\"pumpState\":\"fault\"") != std::string::npos);
    assert(json.find("\"reason\":\"pump_fault\"") != std::string::npos);
    assert(webcontrol::resetFanFault(fans, cooling, 1) == webcontrol::FaultResetResult::Cleared);
    assert(cooling.pumpState(0) == CoolingController::PumpState::Starting);
    assert(usb("PUMP OFF 1 CONFIRM") == "OK PUMP\n");
    assert(usb("PUMP? 1").find("STATE=off") != std::string::npos);
    std::cout << "PASS: pump USB provisioning, canonical readback, guarded reset and MQTT/Web actuation restrictions\n";
}
