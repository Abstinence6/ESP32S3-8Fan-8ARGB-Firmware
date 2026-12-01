#include <cassert>
#include <iostream>
#include "Arduino.h"
#include "PcPowerController.h"

int main() {
    mock::currentMs = 0;
    mock::gpioEvents.clear();
    PcPowerController disabled;
    assert(disabled.begin());
    assert(!disabled.enabled());
    assert(mock::gpioEvents.empty()); // The LC25 profile does not opt the feature in.
    assert(!disabled.begin(44, 43));
    assert(!disabled.begin(38, 44));
    assert(!disabled.begin(43, 38));
    assert(mock::gpioEvents.empty()); // Invalid assignments must never touch GPIO.

    // U1.31 GPIO38 sources U5 LED current; U1.37 GPIO43 senses U6 collector.
    mock::digitalLevels[38] = HIGH;
    mock::digitalLevels[43] = HIGH; // Open U6: PC is OFF.
    PcPowerController pc;
    assert(pc.begin(38, 43));
    assert(mock::digitalLevels[38] == LOW);
    assert(mock::pinModes[38] == OUTPUT);
    assert(mock::pinModes[43] == INPUT);
    bool lowWritten = false, outputEnabled = false;
    for (const auto& event : mock::gpioEvents) {
        if (event.pin != 38) continue;
        if (event.kind == mock::GpioEvent::Write) {
            assert(event.value == LOW); // No activation pulse during initialization.
            lowWritten = true;
        } else if (event.kind == mock::GpioEvent::Mode) {
            assert(lowWritten && event.value == OUTPUT);
            outputEnabled = true;
        }
    }
    assert(outputEnabled);
    assert(!pc.request(PcPowerController::Action::On, 0));
    pc.update(1999);
    assert(pc.state() == PcPowerController::State::Unknown);
    pc.update(2000);
    assert(pc.state() == PcPowerController::State::Off);
    assert(!pc.standbyOff(4999));
    assert(pc.standbyOff(5000));
    assert(!pc.request(PcPowerController::Action::Off, 2000));
    assert(pc.request(PcPowerController::Action::On, 2000));
    assert(mock::digitalLevels[38] == HIGH && pc.busy());
    pc.update(2299);
    assert(mock::digitalLevels[38] == HIGH);
    pc.update(2300);
    assert(mock::digitalLevels[38] == LOW && !pc.busy());

    // A lit PLED turns U6 on: LOW is ON and immediately revokes standby trust.
    mock::digitalLevels[43] = LOW;
    pc.update(2400);
    assert(!pc.standbyOff(2400));
    pc.update(2499);
    assert(pc.state() == PcPowerController::State::Off);
    pc.update(2500);
    assert(pc.state() == PcPowerController::State::On);
    assert(!pc.request(PcPowerController::Action::ForceOff, 2500)); // Cooldown.
    assert(pc.request(PcPowerController::Action::ForceOff, 3300));
    pc.update(9299);
    assert(pc.busy() && mock::digitalLevels[38] == HIGH);
    pc.update(9300);
    assert(!pc.busy() && mock::digitalLevels[38] == LOW);

    mock::digitalLevels[43] = HIGH;
    pc.update(9400);
    pc.update(11399);
    assert(pc.state() == PcPowerController::State::On);
    pc.update(11400);
    assert(pc.state() == PcPowerController::State::Off);
    assert(!pc.standbyOff(14399));
    assert(pc.standbyOff(14400));
    mock::digitalLevels[43] = LOW;
    pc.update(14401);
    assert(pc.state() == PcPowerController::State::Off); // Debounce still pending.
    assert(!pc.standbyOff(14401));
    std::cout << "PASS: LC25 opt-in PC interface, safe active-high pulses and active-low PLED debounce\n";
}
