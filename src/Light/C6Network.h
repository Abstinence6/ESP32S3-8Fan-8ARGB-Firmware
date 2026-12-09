#pragma once
#include <stdint.h>

class ArgbController;
class Stream;
class PortableMetadata;

namespace lightnet {
enum class IndicatorState { Offline, WifiConnecting, WifiOnline, MqttOnline, OtaActive };
IndicatorState indicatorState();
void begin();
bool storageReady();
void suspend(ArgbController& leds);
bool ownsDirectRgb(uint8_t ch);
void usbFrameAccepted(uint8_t ch);
void setMetadata(PortableMetadata* value);
bool takeRebootRequest(uint32_t now);
void poll(ArgbController& leds);
bool console(const char* command, char*& arguments, Stream& out, bool remote = false);
}
