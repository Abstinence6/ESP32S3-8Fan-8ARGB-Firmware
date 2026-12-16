#include <cassert>
#include <cstring>
#include <string>
#include "Arduino.h"
#include "esp_timer.h"
#include "../../src/Light/C6PinConfig.h"
FakeTimer testTimer{};
namespace lightota { bool busy() { return false; } }
static std::string pins(const char* cmd) {
    char buf[128]; std::strncpy(buf, cmd, sizeof(buf)); buf[sizeof(buf)-1]=0;
    char* rest=nullptr; const char* name=strtok_r(buf," ",&rest);
    Serial.out.clear(); lightpins::console(name, rest, Serial); return Serial.out;
}
static std::string pc(const char* args) {
    char buf[64]; std::strncpy(buf,args,sizeof(buf)); buf[sizeof(buf)-1]=0;
    char* rest=buf; Serial.out.clear(); lightpins::powerConsole(rest,Serial); return Serial.out;
}
int main() {
    lightpins::begin();
    assert(pc("PRESS")=="ERR PC unavailable\n");
    assert(pins("PINCFG SETROLES -1 -1 -1 -1 -1 -1 -1 -1 18 23")=="OK PINCFG_SAVED\n");
    testTimer.failCreate = true;
    mock::gpioEvents.clear();
    lightpins::begin();
    assert(mock::pinModes[18] == INPUT && mock::pinModes[23] == INPUT_PULLUP);
    assert(pc("PRESS") == "ERR PC unavailable\n");
    for (const auto& e : mock::gpioEvents)
        if (e.pin == 18) assert(e.kind == mock::GpioEvent::Mode && e.value == INPUT);
    testTimer.failCreate = false;
    mock::gpioEvents.clear();
    lightpins::begin();
    assert(mock::pinModes[18] == INPUT); // Idle is high-Z, not push-pull HIGH/LOW.
    assert(mock::pinModes[23] == INPUT_PULLUP);
    for (const auto& e : mock::gpioEvents)
        if (e.pin == 18) assert(e.kind == mock::GpioEvent::Mode && e.value == INPUT);
    mock::gpioEvents.clear();
    assert(pc("FORCE")=="ERR PC unavailable\n");
    assert(pins("PCSTATE POLARITY high")=="OK PCSTATE_SAVED\n");
    mock::digitalLevels[23] = HIGH;
    lightpins::pollPowerSense(0);
    lightpins::pollPowerSense(100);
    assert(pc("PRESS")=="OK PC_PULSE\n");
    assert(mock::pinModes[18] == OUTPUT_OPEN_DRAIN && mock::digitalLevels[18] == LOW && testTimer.micros==500000);
    assert(pc("FORCE")=="ERR PC busy\n");
    testTimer.callback(testTimer.arg); assert(mock::pinModes[18]==INPUT);
    assert(pc("FORCE")=="OK PC_PULSE\n");
    assert(mock::pinModes[18] == OUTPUT_OPEN_DRAIN && mock::digitalLevels[18] == LOW && testTimer.micros==5000000);
    testTimer.callback(testTimer.arg); assert(mock::pinModes[18]==INPUT);
    testTimer.fail=true; assert(pc("PRESS")=="ERR PC unavailable\n"); assert(mock::pinModes[18]==INPUT);
    // No sourcing or push-pull output during either pulse or failed timer arm.
    // Every sink enable must be preceded by an explicit LOW latch write.
    unsigned pulses = 0;
    bool wasLow = false;
    for (const auto& e : mock::gpioEvents) {
        if (e.pin != 18) continue;
        if (e.kind == mock::GpioEvent::Write) {
            assert(e.value == LOW);
            wasLow = true;
        } else if (e.value == OUTPUT_OPEN_DRAIN) {
            assert(wasLow);
            ++pulses;
            wasLow = false;
        } else {
            assert(e.value == INPUT);
            wasLow = false;
        }
    }
    assert(pulses == 2);
}
