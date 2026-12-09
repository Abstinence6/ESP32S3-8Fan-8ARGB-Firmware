#pragma once
#include <stdint.h>
#include "C6PowerState.h"

class Stream;
namespace lightpins {
void begin();
bool storageReady();
void disableOutputs();
void pollPowerSense(uint32_t now);
const char* powerLedLevel();
// Main-loop-owned state and actuation; network tasks enqueue typed commands.
lightpower::Status pcPowerStatus();
lightpower::Result requestPcPower(lightpower::Command command);
void readStatus(Stream& out, bool full, bool status = false);
int statusLedPin();
bool restartPending();
void powerConsole(char*& arguments, Stream& out);
// True only when the USB command accepted a reboot; diagnostics and saves return false.
bool console(const char* command, char*& arguments, Stream& out);
}
