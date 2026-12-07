#pragma once
#include <cassert>
#include <cstring>
#include "Arduino.h"
#include "../../src/Light/C6PinConfig.h"

inline void seedLightC6Pins(const char* map) {
    lightpins::begin();
    std::string text = std::string("PINCFG SET ") + map;
    char* args = nullptr;
    const char* command = strtok_r(text.data(), " ", &args);
    assert(!lightpins::console(command, args, Serial));
    assert(Serial.out == "OK PINCFG_SAVED\n");
    Serial.out.clear();
    lightpins::begin();
}