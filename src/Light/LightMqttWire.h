#pragma once
#include "ArgbController.h"
#include "MetadataWire.h"
#include "C6PowerState.h"

namespace lightnet {
enum class Action : uint8_t { On, Off, RGB, Brightness, PcOn, PcOff, PcForceOff };
struct LightCommand { uint32_t session = 0, when = 0; uint8_t channel = 0; Action action = Action::Off; uint8_t a = 0, b = 0, c = 0; };
inline bool decodeCommand(const char* base, const char* topic, int topicLen, const char* payload,
                          int len, int total, int offset, bool retain, bool duplicate, int qos, LightCommand& out) {
    if (retain || duplicate || qos != 0 || offset || !topic || !payload || len <= 0 || len > 11 || len != total ||
        topicLen <= 0 || topicLen >= 80 || memchr(topic, 0, topicLen) || memchr(payload, 0, len)) return false;
    char path[80] = {}, data[12] = {};
    memcpy(path, topic, topicLen);
    memcpy(data, payload, len);
    const size_t n = strlen(base);
    if (size_t(topicLen) <= n || strncmp(path, base, n)) return false;
    if (!strcmp(path + n, "/pc/set")) {
        if (!strcmp(data, "ON")) out.action = Action::PcOn;
        else if (!strcmp(data, "OFF")) out.action = Action::PcOff;
        else return false;
        return true;
    }
    if (!strcmp(path + n, "/pc/force_off/set")) {
        if (strcmp(data, "PRESS")) return false;
        out.action = Action::PcForceOff;
        return true;
    }
    if (size_t(topicLen) < n + 12 || strncmp(path + n, "/light/", 7)) return false;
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
inline bool powerCommand(const LightCommand& command) {
    return command.action == Action::PcOn || command.action == Action::PcOff || command.action == Action::PcForceOff;
}
inline lightpower::Command pcAction(const LightCommand& command) {
    return command.action == Action::PcOn ? lightpower::Command::On :
           command.action == Action::PcOff ? lightpower::Command::Off : lightpower::Command::ForceOff;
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
        case Action::PcOn:
        case Action::PcOff:
        case Action::PcForceOff: return false; // Only the main-loop PC bridge may actuate PWR_SW.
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
inline bool powerDiscoveryRecord(const char* base, bool force, bool enabled, char* topic, size_t topicCapacity,
                                 char* config, size_t configCapacity) {
    const char* component = force ? "button" : "switch";
    const char* entity = force ? "pc_force_off" : "pc_power";
    const int topicSize = snprintf(topic, topicCapacity, "homeassistant/%s/%s/%s/config", component, base, entity);
    if (topicSize < 0 || size_t(topicSize) >= topicCapacity || !configCapacity) return false;
    if (!enabled) { config[0] = 0; return true; }
    const int n = snprintf(config, configCapacity,
        "{\"~\":\"%s\",\"name\":\"%s\",\"unique_id\":\"%s_%s\","
        "\"command_topic\":\"~/pc/%s\",%s"
        "\"availability\":[{\"topic\":\"~/availability\"},{\"topic\":\"~/pc/%savailability\"}],"
        "\"availability_mode\":\"all\",\"qos\":0,\"retain\":false,\"icon\":\"%s\","
        "\"device\":{\"identifiers\":[\"%s\"],\"name\":\"FanARGB C6 Light\",\"model\":\"ESP32-C6 Light\"}}",
        base, force ? "PC Force Off" : "PC Power", base, entity, force ? "force_off/set" : "set",
        force ? "\"payload_press\":\"PRESS\"," :
                "\"state_topic\":\"~/pc/state\",\"payload_on\":\"ON\",\"payload_off\":\"OFF\",\"optimistic\":false,",
        force ? "force_off/" : "", force ? "mdi:power-plug-off" : "mdi:desktop-tower", base);
    return n > 0 && size_t(n) < configCapacity;
}
}
