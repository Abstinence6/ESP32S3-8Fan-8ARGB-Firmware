#pragma once
#include <stdint.h>

class Stream;
namespace lightpins {
void begin();
void disableOutputs();
void pollPowerSense(uint32_t now);
const char* powerLedLevel();
void readStatus(Stream& out, bool full, bool status = false);
int statusLedPin();
bool restartPending();
void powerConsole(char*& arguments, Stream& out);
// True only when the USB command accepted a reboot; diagnostics and saves return false.
bool console(const char* command, char*& arguments, Stream& out);
}
