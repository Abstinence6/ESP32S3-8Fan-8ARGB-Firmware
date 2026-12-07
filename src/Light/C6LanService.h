#pragma once
#include <stdint.h>
class ArgbController;
class Stream;

namespace lightlan {
void poll(ArgbController& leds, const char* deviceId, uint32_t now, uint32_t local, uint32_t mask);
void suspend();
void status(Stream& out, bool ready, bool enabled, const char* ip);
}
