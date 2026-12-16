#include <algorithm>
#include <cassert>
#include <iostream>
#include <string>
#include "Arduino.h"
#include "esp_timer.h"
#include "../../src/Light/LightMqtt.h"
#include "../../src/Light/C6PinConfig.h"

FakeTimer testTimer{};
static bool otaBusy = false;
namespace lightota { bool busy() { return otaBusy; } }
static std::string request(const char* cmd) {
    char bytes[160]; std::strncpy(bytes, cmd, sizeof(bytes)); bytes[sizeof(bytes)-1] = 0;
    char* rest = nullptr; const char* name = strtok_r(bytes, " ", &rest);
    Serial.out.clear(); lightpins::console(name, rest, Serial); return Serial.out;
}
static unsigned presses() {
    return std::count_if(mock::gpioEvents.begin(), mock::gpioEvents.end(), [](const mock::GpioEvent& event) {
        return event.kind == mock::GpioEvent::Mode && event.pin == 18 && event.value == OUTPUT_OPEN_DRAIN;
    });
}
static void release() {
    testTimer.callback(testTimer.arg);
    assert(mock::pinModes[18] == INPUT);
}

int main() {
    lightpins::begin();
    assert(request("PINCFG SETROLES 0 -1 -1 -1 -1 -1 -1 -1 18 23") == "OK PINCFG_SAVED\n");
    assert(request("PCSTATE POLARITY high") == "OK PCSTATE_SAVED\n");
    lightpins::begin();
    mock::digitalLevels[23] = LOW;
    lightpins::pollPowerSense(0); lightpins::pollPowerSense(2000);
    mock::currentMs = 2000;
    ArgbController leds;
    assert(leds.begin());
    const std::string base = "fanargb-c6-aabbccddeeff";
    const auto topic = [&](const char* suffix) { return base + "/pc/" + suffix; };
    struct Settings { bool mqtt = true; uint16_t port = 1883; const char* host = "broker.local";
                      const char* user = ""; const char* password = ""; } settings;
    lightnet::LightMqtt mqtt;
    mqtt.updateLink(true, settings, base.c_str());
    mqtt_mock::step();
    assert(mqtt_mock::client.willTopic == base + "/availability" && mqtt_mock::client.willText == "offline");
    mqtt_mock::connection(true);
    assert(mqtt.connected());
    for (const auto& expected : {topic("set"), topic("force_off/set"), base + "/light/+/set", base + "/light/+/+/set", base + "/group/+/+/set", base + "/settings/+/set"})
        assert(std::find(mqtt_mock::client.subscriptions.begin(), mqtt_mock::client.subscriptions.end(), expected) !=
               mqtt_mock::client.subscriptions.end());
    auto poll = [&] { lightpins::pollPowerSense(mock::currentMs); mqtt.poll(leds, true, mock::currentMs); };
    auto publish = [&] { mock::currentMs += 200; poll(); mqtt_mock::step(); };
    poll(); mqtt_mock::step();
    assert(mqtt_mock::last(topic("state")) == "OFF");
    assert(mqtt_mock::last(topic("availability")) == "online");
    assert(mqtt_mock::last(topic("force_off/availability")) == "offline");
    const auto switchConfig = mqtt_mock::last("homeassistant/switch/" + base + "/pc_power/config");
    const auto buttonConfig = mqtt_mock::last("homeassistant/button/" + base + "/pc_force_off/config");
    assert(!switchConfig.empty() && !buttonConfig.empty());
    assert(mqtt_mock::client.publications.back().topic == base + "/availability");
    assert(mqtt_mock::client.publications.back().text == "online");
    for (const auto& message : mqtt_mock::client.publications) assert(message.qos == 0 && message.retained);

    mqtt_mock::data(topic("set"), "ON", true);
    mqtt_mock::data(topic("set"), "ON", false, true);
    mqtt_mock::data(topic("set"), "ON", false, false, 1);
    mqtt_mock::data(topic("set"), "ON", false, false, 0, 1);
    mqtt_mock::data(topic("set"), "ON", false, false, 0, 0, 3);
    mqtt_mock::data(topic("set"), std::string("ON\0OFF", 6));
    mqtt_mock::data(topic("set"), "ON ");
    mqtt_mock::data(topic("force_off/set"), "ON");
    mqtt_mock::data(base + "/other/pc/set", "ON");
    poll(); assert(presses() == 0);

    mqtt_mock::data(topic("set"), "ON");
    mqtt_mock::data(topic("set"), "ON");
    assert(presses() == 0); // The ESP-MQTT callback never touches GPIO.
    poll();
    assert(presses() == 1 && testTimer.micros == 500000);
    assert(mqtt_mock::last(topic("state")) == "OFF"); // No optimistic state.
    release();
    mock::currentMs += 10000;
    mqtt_mock::data(topic("set"), "ON");
    poll(); assert(presses() == 1); // Repeat after release/timeout is still latched.
    mock::digitalLevels[23] = HIGH;
    publish();
    assert(mqtt_mock::last(topic("state")) == "None");
    assert(mqtt_mock::last(topic("force_off/availability")) == "offline");
    mqtt_mock::data(topic("force_off/set"), "PRESS");
    poll(); assert(presses() == 1); // Unsettled feedback cannot authorize force.
    publish();
    assert(mqtt_mock::last(topic("state")) == "ON");
    assert(mqtt_mock::last(topic("force_off/availability")) == "online");

    // A partial differential publish must be repaired even if state returns
    // to the last complete snapshot before the broker accepts another update.
    otaBusy = true;
    mqtt_mock::client.failAfterPublish = 1;
    publish();
    assert(mqtt_mock::last(topic("availability")) == "offline");
    otaBusy = false;
    publish();
    assert(mqtt_mock::last(topic("availability")) == "online");
    assert(mqtt_mock::last(topic("force_off/availability")) == "online");

    // A reconnect during a blocking publication cannot send the remaining
    // PC snapshot to the new connection, even when the broker is the same.
    otaBusy = true;
    const auto beforeReconnect = mqtt_mock::client.publications.size();
    mqtt_mock::afterPublish = [] { mqtt_mock::connection(false); mqtt_mock::connection(true); };
    publish();
    assert(mqtt_mock::client.publications.size() == beforeReconnect + 1);
    otaBusy = false;
    publish();
    assert(mqtt_mock::last(topic("state")) == "ON");
    assert(mqtt_mock::last(topic("availability")) == "online");

    // The same fence applies when a slow publish consumes the snapshot's age.
    otaBusy = true;
    const auto beforeDelay = mqtt_mock::client.publications.size();
    mqtt_mock::afterPublish = [] { mock::currentMs += 1001; };
    publish();
    assert(mqtt_mock::client.publications.size() == beforeDelay + 1);
    otaBusy = false;
    publish();
    assert(mqtt_mock::last(topic("availability")) == "online");
    assert(mqtt_mock::last(topic("force_off/availability")) == "online");
    mqtt_mock::data(topic("set"), "ON"); poll(); assert(presses() == 1);
    mqtt_mock::data(topic("set"), "OFF");
    mqtt_mock::data(topic("set"), "OFF");
    poll(); assert(presses() == 2 && testTimer.micros == 500000); release();
    mqtt_mock::data(topic("set"), "OFF"); poll(); assert(presses() == 2);
    mqtt_mock::data(topic("force_off/set"), "PRESS", true);
    mqtt_mock::data(topic("force_off/set"), "PRESS", false, true);
    poll(); assert(presses() == 2);
    mqtt_mock::data(topic("force_off/set"), "PRESS"); poll();
    assert(presses() == 3 && testTimer.micros == 5000000); release();
    mqtt_mock::data(topic("force_off/set"), "PRESS"); poll(); assert(presses() == 3);
    publish(); assert(mqtt_mock::last(topic("force_off/availability")) == "offline");
    mock::digitalLevels[23] = LOW;
    publish(); mock::currentMs += 2000; publish();
    assert(mqtt_mock::last(topic("state")) == "OFF");
    mqtt_mock::data(topic("set"), "OFF");
    mqtt_mock::data(topic("force_off/set"), "PRESS"); poll(); assert(presses() == 3);

    mqtt_mock::data(topic("set"), "ON");
    mqtt_mock::connection(false); assert(!mqtt.connected());
    mqtt_mock::connection(true); assert(mqtt.connected());
    poll(); assert(presses() == 3); // Still fresh, but from the old connection.
    mqtt_mock::data(topic("set"), "ON");
    mock::currentMs += 1001; poll(); assert(presses() == 3); // Age fence too.
    mqtt_mock::data(topic("set"), "ON", true); poll(); assert(presses() == 3);
    mqtt_mock::data(topic("set"), "ON"); poll(); assert(presses() == 4); release();
    mqtt_mock::connection(false); mqtt_mock::connection(true);
    mqtt_mock::data(topic("set"), "ON"); poll(); assert(presses() == 4); // Latch survives reconnect.

    // A blocked broker must never revive an old queued state as current.
    const auto beforeStall = mqtt_mock::client.publications.size();
    mock::currentMs += 1001; mqtt_mock::step();
    assert(mqtt_mock::client.publications.size() == beforeStall);
    publish(); assert(mqtt_mock::last(topic("state")) == "OFF");
    assert(request("PCSTATE POLARITY none") == "OK PCSTATE_SAVED\n");
    publish();
    assert(mqtt_mock::last(topic("state")) == "None");
    assert(mqtt_mock::last(topic("availability")) == "offline");
    assert(request("PINCFG SETROLES 0 -1 -1 -1 -1 -1 -1 -1 -1 -1") == "OK PINCFG_SAVED\n");
    lightpins::begin(); publish();
    assert(mqtt_mock::last("homeassistant/switch/" + base + "/pc_power/config").empty());
    assert(mqtt_mock::last("homeassistant/button/" + base + "/pc_force_off/config").empty());
    mqtt.updateLink(false, settings, base.c_str());
    assert(!mqtt.connected()); mqtt_mock::step();
    assert(mqtt_mock::last(base + "/availability") == "offline");
    assert(presses() == 4);

    char smallTopic[10], smallConfig[10];
    assert(!lightnet::powerDiscoveryRecord(base.c_str(), false, true, smallTopic, sizeof(smallTopic), smallConfig, sizeof(smallConfig)));
    char fullTopic[110];
    assert(!lightnet::powerDiscoveryRecord(base.c_str(), true, true, fullTopic, sizeof(fullTopic), smallConfig, sizeof(smallConfig)));
    std::cout << switchConfig << '\n' << buttonConfig << '\n';
}
