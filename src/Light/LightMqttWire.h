#pragma once
#include "ArgbController.h"
#include "MetadataWire.h"

namespace lightnet {
enum class Action : uint8_t { On, Off, RGB, Brightness };
struct LightCommand { uint32_t session = 0, when = 0; uint8_t channel = 0; Action action = Action::Off; uint8_t a = 0, b = 0, c = 0; };
inline bool decodeCommand(const char* base, const char* topic, int topicLen, const char* payload,
                          int len, int total, int offset, bool retain, bool duplicate, int qos, LightCommand& out) {
    if (retain || duplicate || qos != 0 || offset || !topic || !payload || len <= 0 || len > 11 || len != total ||
        topicLen <= 0 || topicLen >= 80 || memchr(topic, 0, topicLen) || memchr(payload, 0, len)) return false;
    char path[80] = {}, data[12] = {};
    memcpy(path, topic, topicLen);
    memcpy(data, payload, len);
    const size_t n = strlen(base);
    if (size_t(topicLen) < n + 12 || strncmp(path, base, n) || strncmp(path + n, "/light/", 7)) return false;
    const char* route = path + n + 7;
    if (*route < '1' || *route > '0' + board::kChannelCount) return false;
    out.channel = static_cast<uint8_t>(*route++ - '1');
    if (!strcmp(route, "/set")) {
        if (!strcmp(data, "ON")) out.action = Action::On;
        else if (!strcmp(data, "OFF")) out.action = Action::Off;
        else return false;
    } else if (!strcmp(route, "/brightness/set")) {
        uint32_t value;
        if (!metadatawire::number(data, 255, value)) return false;
        out.action = Action::Brightness;
        out.a = static_cast<uint8_t>(value);
    } else if (!strcmp(route, "/rgb/set")) {
        char* g = strchr(data, ',');
        if (!g) return false;
        *g++ = 0;
        char* b = strchr(g, ',');
        if (!b) return false;
        *b++ = 0;
        uint32_t rVal, gVal, bVal;
        if (!metadatawire::number(data, 255, rVal) || !metadatawire::number(g, 255, gVal) ||
            !metadatawire::number(b, 255, bVal)) return false;
        out.action = Action::RGB;
        out.a = static_cast<uint8_t>(rVal); out.b = static_cast<uint8_t>(gVal); out.c = static_cast<uint8_t>(bVal);
    } else return false;
    return true;
}
inline bool freshCommand(const LightCommand& command, uint32_t session, uint32_t now) {
    return session && command.session == session && now - command.when <= 1000U;
}
struct LightState { bool available = false, on = false; uint8_t r = 0, g = 0, b = 0, brightness = 0; };
inline LightState readLight(const ArgbController& leds, uint8_t ch) {
    LightState state;
    if (!leds.pixelCount(ch) || !leds.solidColor(ch, state.r, state.g, state.b)) return state;
    state.available = true;
    state.on = leds.lightingOutputEnabled() && leds.getMode(ch) != ArgbController::Mode::Off;
    state.brightness = leds.getBrightness(ch);
    return state;
}
inline bool applyCommand(ArgbController& leds, const LightCommand& command) {
    const uint8_t ch = command.channel;
    const auto state = readLight(leds, ch);
    if (!state.available) return false;
    switch (command.action) {
        case Action::Off: return leds.setOff(ch);
        case Action::On:
            if (state.on) return true; // Preserve USB effects when already on.
            if (!state.r && !state.g && !state.b) return leds.setSolid(ch, 255, 255, 255);
            return leds.setSolid(ch, state.r, state.g, state.b);
        case Action::RGB: return leds.setSolid(ch, command.a, command.b, command.c);
        case Action::Brightness:
            // Live slider traffic must not wear the settings partition.
            return leds.setRuntimeBrightness(ch, command.a);
    }
    return false;
}
inline bool discoveryRecord(const char* base, unsigned zone, bool enabled, char* topic, size_t topicCapacity,
                            char* config, size_t configCapacity) {
    const int topicSize = snprintf(topic, topicCapacity, "homeassistant/light/%s/ch%u/config", base, zone);
    if (topicSize < 0 || size_t(topicSize) >= topicCapacity || !configCapacity) return false;
    if (!enabled) { config[0] = 0; return true; }
    // The '~' alias is expanded by Home Assistant on topic fields.
    const int n = snprintf(config, configCapacity,
        "{\"~\":\"%s\",\"name\":\"ARGB %u\",\"unique_id\":\"%s_ch%u\","
        "\"command_topic\":\"~/light/%u/set\",\"state_topic\":\"~/light/%u/state\","
        "\"rgb_command_topic\":\"~/light/%u/rgb/set\",\"rgb_state_topic\":\"~/light/%u/rgb/state\","
        "\"brightness_command_topic\":\"~/light/%u/brightness/set\",\"brightness_state_topic\":\"~/light/%u/brightness/state\","
        "\"availability_topic\":\"~/availability\",\"qos\":0,\"retain\":false,\"on_command_type\":\"first\","
        "\"device\":{\"identifiers\":[\"%s\"],\"name\":\"FanARGB C6 Light\",\"model\":\"ESP32-C6 Light\"}}",
        base, zone, base, zone, zone, zone, zone, zone, zone, zone, base);
    return n > 0 && size_t(n) < configCapacity;
}
}
