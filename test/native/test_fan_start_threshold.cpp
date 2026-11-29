#include <cassert>
#include <iostream>
#include "Arduino.h"
#include "FanController.h"
#include "CoolingController.h"

int main() {
    Preferences::reset();
    FanController fans;
    assert(fans.begin());
    CoolingController cooling(fans, Serial);
    assert(cooling.begin());
    const uint8_t ch = 0;
    const uint8_t tach = board::kFanTachPins[ch];
    bool spinning = true;
    bool coast = false;
    auto tick = [&](bool stuck = false) {
        const uint8_t duty = fans.getPercent(ch);
        if (duty == 0) {
            if (coast || stuck) mock::pulse(tach, 8);
            coast = false;
            spinning = false;
        } else {
            if (duty >= 35) spinning = true;
            else if (duty < 20) spinning = false;
            if (spinning) mock::pulse(tach, 12);
        }
        mock::currentMs += 500;
        cooling.setTemperature(ch, 400, mock::currentMs);
        fans.update(mock::currentMs);
        cooling.update(mock::currentMs);
    };
    for (unsigned i = 0; i < 12; ++i) tick();
    assert(fans.tachReliable(ch));
    assert(cooling.startCalibration(ch, mock::currentMs, true));
    coast = true;
    for (unsigned i = 0; i < 500 && cooling.calibrationActive(); ++i) tick();
    assert(!cooling.calibrationActive());
    assert(cooling.hasCalibration(ch));
    assert(cooling.minStartPwm(ch) == 35);
    assert(cooling.minRunPwm(ch) == 20);
    assert(!cooling.hasCalibration(1));
    assert(Serial.out.find("CAL_MIN 1 35 20") != std::string::npos);

    // No calibration may overwrite the old successful thresholds if the
    // stopped fan continues to generate pulses at zero duty.
    for (unsigned i = 0; i < 12; ++i) tick();
    assert(cooling.startCalibration(ch, mock::currentMs, true));
    for (unsigned i = 0; i < 50 && cooling.calibrationActive(); ++i) tick(true);
    assert(!cooling.calibrationActive());
    assert(Serial.out.find("CAL_ERROR 1 NO_STOP") != std::string::npos);
    assert(cooling.hasCalibration(ch) && cooling.minStartPwm(ch) == 35);
    assert(cooling.minRunPwm(ch) == 20);

    // Zero remains available and manual commissioning stays raw. Automatic
    // control must jump directly to the learned start floor from a stop.
    for (unsigned i = 0; i < 12; ++i) tick();
    assert(cooling.setManual(ch, 0));
    for (unsigned i = 0; i < 4; ++i) tick();
    assert(fans.getPercent(ch) == 0);
    const CoolingController::CurvePoint low[5] = {{20,5},{30,5},{40,5},{50,5},{60,5}};
    assert(cooling.setCurve(ch, low));
    assert(cooling.setAuto(ch));
    tick();
    assert(fans.getPercent(ch) == 35);
    for (unsigned i = 0; i < 20; ++i) tick();
    assert(fans.getPercent(ch) == 20);
    assert(cooling.setManual(ch, 5));
    assert(fans.getPercent(ch) == 5);
    cooling.setTemperature(ch, 1000, mock::currentMs);
    cooling.update(mock::currentMs + 250);
    assert(fans.getPercent(ch) == 100);

    CoolingController reboot(fans, Serial);
    assert(reboot.begin());
    assert(reboot.hasCalibration(ch));
    assert(reboot.minStartPwm(ch) == 35 && reboot.minRunPwm(ch) == 20);
    std::cout << "PASS: automatic starting and running PWM calibration\n";
}
