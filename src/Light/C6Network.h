#pragma once
#include <stdint.h>

class ArgbController;
class Stream;

namespace lightnet {
enum class IndicatorState { Offline, WifiConnecting, WifiOnline, MqttOnline, OtaActive };
IndicatorState indicatorState();
void begin();
void suspend(ArgbController& leds);
bool ownsDirectRgb(uint8_t ch);
void usbFrameAccepted(uint8_t ch);
void poll(ArgbController& leds);
bool console(const char* command, char*& arguments, Stream& out);
}
