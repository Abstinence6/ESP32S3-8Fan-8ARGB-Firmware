#include <cassert>
#include <cstring>
#include <string>
#include "Arduino.h"
#include "Preferences.h"
#include "esp_timer.h"
#include "nvs.h"
#include "../../src/Light/C6PinConfig.h"
#include "../../src/Light/C6PowerSense.h"

FakeTimer testTimer{};
static bool otaBusy = false;
namespace lightota { bool busy() { return otaBusy; } }
using lightpower::Command;
using lightpower::Result;
using lightpower::State;

static std::string request(const char* cmd) {
    char bytes[160]; std::strncpy(bytes, cmd, sizeof(bytes)); bytes[sizeof(bytes)-1] = 0;
    char* rest = nullptr; const char* name = strtok_r(bytes, " ", &rest);
    Serial.out.clear(); lightpins::console(name, rest, Serial); return Serial.out;
}
static void level(int value, uint32_t now, int pin = 23) {
    mock::currentMs = now; mock::digitalLevels[pin] = value; lightpins::pollPowerSense(now);
}
static void released() {
    assert(testTimer.callback);
    testTimer.callback(testTimer.arg);
    assert(mock::pinModes[18] == INPUT && !lightpins::pcPowerStatus().busy);
}

int main() {
    constexpr const char* pinsA = "PINCFG SETROLES -1 -1 -1 -1 -1 -1 -1 -1 18 23";
    constexpr const char* pinsB = "PINCFG SETROLES -1 -1 -1 -1 -1 -1 -1 -1 18 22";
    lightpins::begin();
    assert(request("PCSTATE?") == "PCSTATE POLARITY=none STATE=unknown PWR_LED_LEVEL=NA\n");
    assert(request("PCSTATE POLARITY high") == "ERR PCSTATE PWR_LED unavailable\n");
    assert(request(pinsA) == "OK PINCFG_SAVED\n");
    assert(request("PCSTATE POLARITY high") == "OK PCSTATE_SAVED\n");
    assert(request("PCSTATE?") == "PCSTATE POLARITY=high STATE=unknown PWR_LED_LEVEL=NA\n");
    assert(lightpins::requestPcPower(Command::On) == Result::Unavailable);
    lightpins::begin();
    level(LOW, 0); level(LOW, 1999);
    assert(lightpins::pcPowerStatus().state == State::Unknown);
    level(LOW, 2000);
    assert(request("PCSTATE?") == "PCSTATE POLARITY=high STATE=off PWR_LED_LEVEL=0\n");
    assert(lightpins::requestPcPower(Command::Off) == Result::NoChange);
    assert(lightpins::requestPcPower(Command::ForceOff) == Result::Unavailable);
    assert(mock::pinModes[18] == INPUT);

    const auto writes = Preferences::writeCount();
    assert(request("PCSTATE POLARITY high") == "OK PCSTATE_SAVED\n");
    for (const auto* bad : {"PCSTATE? extra", "PCSTATE POLARITY", "PCSTATE POLARITY HIGH",
                            "PCSTATE POLARITY low extra", "PCSTATE SET high", "PCSTATE"})
        assert(request(bad) == "ERR PCSTATE arguments\n");
    assert(Preferences::writeCount() == writes);
    assert(lightpins::pcPowerStatus().state == State::Off);

    testTimer.fail = true;
    assert(lightpins::requestPcPower(Command::On) == Result::TimerFailed);
    assert(mock::pinModes[18] == INPUT);
    testTimer.fail = false;
    assert(lightpins::requestPcPower(Command::On) == Result::Started);
    assert(testTimer.micros == 500000 && mock::pinModes[18] == OUTPUT_OPEN_DRAIN && mock::digitalLevels[18] == LOW);
    assert(request("PCSTATE POLARITY low") == "ERR PCSTATE busy\n");
    released();
    assert(lightpins::requestPcPower(Command::On) == Result::Repeated);
    level(LOW, 100000); // Waiting never automatically retries or unlatches.
    assert(lightpins::requestPcPower(Command::On) == Result::Repeated);
    level(HIGH, 100001); level(HIGH, 100100);
    assert(lightpins::pcPowerStatus().state == State::Unknown);
    assert(lightpins::requestPcPower(Command::ForceOff) == Result::Unavailable);
    level(HIGH, 100101);
    assert(lightpins::pcPowerStatus().state == State::On);
    assert(lightpins::requestPcPower(Command::On) == Result::NoChange);
    assert(lightpins::requestPcPower(Command::Off) == Result::Started);
    assert(testTimer.micros == 500000); released();
    assert(lightpins::requestPcPower(Command::Off) == Result::Repeated);
    level(LOW, 101000); level(HIGH, 101001); level(HIGH, 101101);
    assert(lightpins::requestPcPower(Command::Off) == Result::Repeated); // Unknown is no new state.
    assert(lightpins::pcPowerStatus().forceAvailable);
    assert(lightpins::requestPcPower(Command::ForceOff) == Result::Started);
    assert(testTimer.micros == 5000000 && !lightpins::pcPowerStatus().forceAvailable);
    released(); // Timer release works without another GPIO poll or MQTT visit.
    assert(lightpins::requestPcPower(Command::ForceOff) == Result::Repeated);
    level(LOW, 102000); level(LOW, 104000);
    assert(lightpins::requestPcPower(Command::ForceOff) == Result::Unavailable);
    assert(lightpins::requestPcPower(Command::On) == Result::Started); released();

    assert(request("PCSTATE POLARITY low") == "OK PCSTATE_SAVED\n");
    assert(lightpins::pcPowerStatus().state == State::Unknown);
    level(LOW, 105000); level(LOW, 105100);
    assert(request("PCSTATE?") == "PCSTATE POLARITY=low STATE=on PWR_LED_LEVEL=0\n");
    level(HIGH, 106000); level(HIGH, 107999);
    assert(lightpins::pcPowerStatus().state == State::Unknown);
    level(HIGH, 108000);
    assert(lightpins::pcPowerStatus().state == State::Off);
    lightpins::begin(); // Persisted active-low selection also restarts the debounce.
    assert(lightpins::pcPowerStatus().state == State::Unknown);
    level(LOW, 109000); level(LOW, 109100);
    assert(lightpins::pcPowerStatus().state == State::On);
    otaBusy = true;
    assert(!lightpins::pcPowerStatus().available);
    assert(lightpins::requestPcPower(Command::ForceOff) == Result::Unavailable);
    assert(request("PCSTATE POLARITY high") == "ERR PCSTATE OTA busy\n");
    otaBusy = false;

    Preferences::failNextWrite();
    assert(request("PCSTATE POLARITY high") == "ERR PCSTATE NVS\n");
    assert(request("PCSTATE?") == "PCSTATE POLARITY=low STATE=on PWR_LED_LEVEL=0\n");
    Preferences::failNextWrite();
    assert(request(pinsB) == "ERR PINCFG NVS\n"); // Failed invalidation must reject the map.
    assert(request("PCSTATE?") == "PCSTATE POLARITY=low STATE=on PWR_LED_LEVEL=0\n");
    Preferences::failWriteAfter(1);
    assert(request(pinsB) == "ERR PINCFG NVS\n"); // Invalidation persisted; map itself failed.
    assert(request("PCSTATE?").find("PCSTATE POLARITY=none STATE=unknown ") == 0);
    lightpins::begin();
    assert(request("PCSTATE?").find("PCSTATE POLARITY=none STATE=unknown ") == 0);

    assert(request("PCSTATE POLARITY high") == "OK PCSTATE_SAVED\n");
    assert(request(pinsB) == "OK PINCFG_SAVED\n");
    assert(request(pinsA) == "OK PINCFG_SAVED\n"); // A -> B -> A cannot revive old polarity.
    assert(request("PCSTATE?").find("PCSTATE POLARITY=none STATE=unknown ") == 0);
    lightpins::begin();
    assert(request("PCSTATE?").find("PCSTATE POLARITY=none STATE=unknown ") == 0);
    assert(request(pinsB) == "OK PINCFG_SAVED\n");
    assert(request("PCSTATE POLARITY low") == "OK PCSTATE_SAVED\n");
    assert(request("PCSTATE?").find("PCSTATE POLARITY=low STATE=unknown ") == 0);
    lightpins::begin();
    level(LOW, 110000, 22); level(LOW, 110100, 22);
    assert(lightpins::pcPowerStatus().state == State::On);

    nvs_mock::readError = ESP_FAIL;
    assert(request("PCSTATE POLARITY high") == "ERR PCSTATE NVS\n");
    nvs_mock::readError = ESP_OK;
    assert(lightpins::pcPowerStatus().state == State::Unknown);
    assert(lightpins::requestPcPower(Command::ForceOff) == Result::Unavailable);
    assert(mock::pinModes[18] == INPUT);
    uint8_t record[12]{};
    assert(nvs_mock::store.getBytes("pc-sense", record, sizeof(record)) == sizeof(record));
    record[11] ^= 1;
    assert(nvs_mock::store.putBytes("pc-sense", record, sizeof(record)) == sizeof(record));
    lightpins::begin();
    level(HIGH, 111000, 22); level(HIGH, 111100, 22);
    assert(request("PCSTATE?") == "PCSTATE POLARITY=none STATE=unknown PWR_LED_LEVEL=1\n");
    assert(lightpins::requestPcPower(Command::On) == Result::Unavailable);

    lightpower::LedSense wrapped;
    wrapped.begin(22, lightpower::Polarity::High);
    mock::digitalLevels[22] = LOW;
    wrapped.poll(0xffffff00U); wrapped.poll(1743U);
    assert(wrapped.state() == State::Unknown);
    wrapped.poll(1744U);
    assert(wrapped.state() == State::Off);
}
