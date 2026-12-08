#pragma once
#include <stdint.h>
class ArgbController;
class Stream;
class PortableMetadata;

namespace lightlan {
void poll(ArgbController& leds, const char* deviceId, uint32_t now, uint32_t local, uint32_t mask);
void suspend();
void setMetadata(PortableMetadata* value);
bool takeRebootRequest(uint32_t now);
void status(Stream& out, bool ready, bool enabled, const char* ip);
}
