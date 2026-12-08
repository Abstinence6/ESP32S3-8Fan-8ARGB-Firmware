#include "../../src/Light/LightMqttWire.h"
#include <cassert>
#include "seed_light_c6_pins.h"
using namespace lightnet;
int main() {
    seedLightC6Pins("18 -1 -1 -1 -1 -1 -1 -1");
    ArgbController leds;
    leds.begin();
    const char* base = "fanargb-c6-aabbccddeeff";
    const char* power = "fanargb-c6-aabbccddeeff/light/1/set";
    const char* rgb = "fanargb-c6-aabbccddeeff/light/1/rgb/set";
    const char* brightness = "fanargb-c6-aabbccddeeff/light/1/brightness/set";
    LightCommand cmd;
    auto decode = [&](const char* topic, const char* data, bool retained = false, bool dup = false,
                      int qos = 0, int offset = 0, int total = -1, int len = -1) {
        if (len < 0) len = strlen(data);
        return decodeCommand(base, topic, strlen(topic), data, len, total < 0 ? len : total,
                             offset, retained, dup, qos, cmd);
    };
    assert(!decode(power, "ON", true));
    assert(!decode(power, "ON", false, true));
    assert(!decode(power, "ON", false, false, 1));
    assert(!decode(power, "ON", false, false, 0, 1));
    assert(!decode(power, "ON", false, false, 0, 0, 3));
    assert(!decode(power, "ON\0OFF", false, false, 0, 0, 6, 6));
    assert(!decode(power, "ON "));
    assert(!decode("fanargb-c6-aabbccddeeff/fan/1/set", "ON"));
    assert(!decode("fanargb-c6-aabbccddeeff/light/9/set", "ON"));
    assert(!decode(rgb, "8,256,5"));
    assert(!decode(brightness, "-1"));
    assert(!decode(rgb, "8,7,5,4"));
    assert(decode(rgb, "8,7,5"));
    cmd.session = 4; cmd.when = 10;
    assert(!freshCommand(cmd, 5, 11) && !freshCommand(cmd, 4, 1011));
    assert(freshCommand(cmd, 4, 11));
    assert(applyCommand(leds, cmd));
    auto state = readLight(leds, 0);
    assert(state.available && state.on && state.r == 8 && state.g == 7 && state.b == 5);
    assert(decode(brightness, "42") && applyCommand(leds, cmd));
    assert(readLight(leds, 0).brightness == 42);
    assert(decode(power, "OFF") && applyCommand(leds, cmd));
    assert(!readLight(leds, 0).on);
    assert(!readLight(leds, 1).available);
    assert(decode("fanargb-c6-aabbccddeeff/light/2/set", "ON") && !applyCommand(leds, cmd));
    char topic[100], config[1536];
    assert(discoveryRecord(base, 1, true, topic, sizeof(topic), config, sizeof(config)));
    assert(!strcmp(topic, "homeassistant/light/fanargb-c6-aabbccddeeff/ch1/config"));
    assert(strstr(config, "\"command_topic\":\"~/light/1/set\""));
    assert(strstr(config, "\"availability_topic\":\"~/availability\""));
    assert(strstr(config, "\"qos\":0,\"retain\":false"));
    assert(discoveryRecord(base, 1, false, topic, sizeof(topic), config, sizeof(config)) && !config[0]);
}
