#include <cassert>
#include <iostream>
#include <string>
#include "SerialConsole.h"
#include "MqttBridge.h"
#include "DeviceReadback.h"
#include "WebRequest.h"

int main() {
    assert(pinmap::settings().begin());
    FanController fans;
    ArgbController leds;
    assert(fans.begin() && leds.begin());
    CoolingController cooling(fans, Serial);
    assert(cooling.begin());
    OfflineProfiles profiles(cooling, leds);
    assert(profiles.begin() && profiles.capture(1) && profiles.activate(1));
    NetworkRgbBridge network(leds);
    PcPowerController pc;
    assert(pc.begin(14, 13)); // mock pins only
    MqttBridge mqtt(cooling, fans, leds, network, &pc, &profiles);
    assert(mqtt.begin() && mqtt.setExternalTemperatures(true));
    SerialConsole console(Serial, fans, leds, cooling, &network, &mqtt, &pc, nullptr, nullptr, nullptr, &profiles);
    console.begin();
    const auto serial = [&](const std::string& line) {
        Serial.out.clear();
        Serial.send(line + "\n");
        console.poll();
        return Serial.out;
    };
    const auto mqttCommand = [&](const char* topic, const char* payload) {
        return mqtt.applyCommand((std::string(mqtt.baseTopic()) + "/" + topic).c_str(), payload, millis());
    };
    constexpr char host[] = "192.0.2.10:8080";
    webcontrol::Action action;
    const auto http = [&](const std::string& path, const std::string& body) {
        const auto req = "POST " + path + " HTTP/1.1\r\nHost: " + host + "\r\nX-FanARGB-Local: 1\r\nContent-Length: " +
            std::to_string(body.size()) + "\r\n\r\n" + body;
        return webcontrol::parseRequest(req.c_str(), req.size(), host, action);
    };
    const auto tick = [&] {
        mock::currentMs += 1000;
        for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) if (pinmap::fanEnabled(ch))
            cooling.setHardwareTemperature(ch, 350, millis());
        mock::pulse(pinmap::tachPin(0), 40);
        mock::pulse(pinmap::tachPin(2), 40);
        fans.update(millis());
        cooling.update(millis());
        pc.update(millis());
    };
    for (int i = 0; i < 5; ++i) tick();
    constexpr uint8_t mask = 0b101;
    constexpr uint32_t owner = 42;
    assert(!mqttCommand("benchmark/start", "42"));
    assert(serial("BENCHMARK START 42").find("ERR ") == 0);
    assert(http("/api/benchmark/start", "owner=42") == webcontrol::Request::Invalid);
    cooling.setHardwareTemperature(7, 950, millis()); // already hot unselected fan
    assert(!cooling.startBenchmarkLease(owner, mask, {75, 0, 80}, millis()));
    cooling.setHardwareTemperature(7, 350, millis());
    const auto id = cooling.startBenchmarkLease(owner, mask, {75, 0, 80}, millis());
    assert(id);
    tick();
    const auto writes = Preferences::writeCount();
    for (const char* cmd : {"FAN 1 30", "FAN 4 30", "AUTO 1", "ALLAUTO", "ALLFAN 60", "RTCURVE BEGIN",
                            "RTCURVE CLEAR", "CAL START 1", "CURVE 1 25 30 35 40 50 55 65 80 80 100",
                            "PUMP SET 1 900 100 CONFIRM", "PROFILE CLEAR", "PROFILE SELECT 1", "TEMP 1 250",
                            "GPIO BEGIN", "FANPWM 500", "CRIT 1 100"})
        assert(serial(cmd).find("ERR ") == 0);
    assert(serial("READBACK 1").find("READBACK_END\n") != std::string::npos);
    for (const auto& [topic, payload] : {std::pair{"fan/1/duty/set", "35"}, {"fan/3/power/set", "OFF"},
                                         {"fan/1/mode/set", "manual"}, {"fan/1/mode/set", "auto"},
                                         {"fan/1/rpm/set", "0"}, {"profile/set", "Base"},
                                         {"fan/1/temp/set", "250"}, {"fan/1/temp2/set", "250"}})
        assert(!mqttCommand(topic, payload));
    assert(http("/api/action", "fan/1/duty/set=55") == webcontrol::Request::Action);
    // WebControl dispatches validated actions through this same MqttBridge route.
    assert(!mqttCommand(action.topic, action.payload));
    assert(Preferences::writeCount() == writes && profiles.active() == 1);
    assert(fans.getPercent(0) == 75 && fans.getPercent(2) == 80);
    assert(cooling.benchmarkReadback(owner, id).id == id);

    assert(mqttCommand("all/fans/set", "OFF")); // master is authoritative
    assert(!cooling.benchmarkReadback(owner, id).id && !cooling.masterFansEnabled());
    assert(fans.getPercent(0) == 0 && fans.getPercent(2) == 0);
    assert(mqttCommand("all/fans/set", "ON"));
    tick();
    const auto standby = cooling.startBenchmarkLease(owner, mask, {75, 0, 80}, millis());
    assert(standby);
    cooling.setPcStandby(true, false, 0, millis());
    assert(!cooling.benchmarkReadback(owner, standby).id && cooling.pcStandby());
    cooling.setPcStandby(false, false, 0, millis());
    tick();
    const auto power = cooling.startBenchmarkLease(owner, mask, {75, 0, 80}, millis());
    assert(power && pc.state() == PcPowerController::State::Off);
    assert(serial("PC ON") == "OK PC_PULSE_STARTED\n");
    assert(!cooling.benchmarkReadback(owner, power).id && pc.busy());
    mock::digitalLevels[13] = HIGH;
    tick();
    tick();
    const auto mqttPower = cooling.startBenchmarkLease(owner, mask, {75, 0, 80}, millis());
    assert(mqttPower && pc.state() == PcPowerController::State::On);
    assert(mqttCommand("pc/set", "OFF"));
    assert(!cooling.benchmarkReadback(owner, mqttPower).id && pc.busy());
    tick();
    const auto hot = cooling.startBenchmarkLease(owner, mask, {75, 0, 80}, millis());
    assert(hot);
    cooling.setHardwareTemperature(0, 950, millis());
    assert(fans.getPercent(0) == 100 && fans.getPercent(2) == 100); // before the next controller tick
    assert(!cooling.benchmarkReadback(owner, hot).id);
    std::cout << "PASS: real console (shared USB/LAN handler), MQTT, parsed Web actions and safety preemption\n";
}
