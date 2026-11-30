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
    // Two-pin channel: no tach and no learned RPM curve are required.
    const uint8_t two=1;
    assert(reboot.setFanType(two,FanController::Type::TwoPin));
    assert(!reboot.hasCalibration(two) && !fans.hasRpmFeedback(two));
    assert(reboot.setPwmFloors(two,fanpwm::Floors(40,25)));
    assert(reboot.setCurve(two,low));
    assert(!reboot.setPwmFloors(two,fanpwm::Floors(20,40)));
    assert(!reboot.setPwmFloors(board::kChannelCount,fanpwm::Floors(40,25)));
    const auto writes=Preferences::writeCount();
    assert(reboot.setPwmFloors(two,fanpwm::Floors(40,25)));
    assert(Preferences::writeCount()==writes);
    Preferences::failNextWrite();
    assert(!reboot.setPwmFloors(two,fanpwm::Floors(50,30)));
    assert(reboot.pwmFloorSettings(two).start==40);
    mock::currentMs+=5000;
    reboot.setTemperature(two,400,mock::currentMs);
    assert(reboot.setManual(two,0));
    assert(fans.getPercent(two)==0);
    assert(reboot.setAuto(two));
    auto tickTwo=[&]() {
        mock::currentMs+=250;
        reboot.setTemperature(two,400,mock::currentMs);
        reboot.update(mock::currentMs);
    };
    tickTwo();
    assert(fans.getPercent(two)==40);
    for(unsigned i=0;i<3;++i) {tickTwo();assert(fans.getPercent(two)==40);}
    for(unsigned i=0;i<20;++i) tickTwo();
    assert(fans.getPercent(two)==25);
    const CoolingController::CurvePoint stopped[5]={{20,0},{30,0},{40,0},{50,0},{60,0}};
    assert(reboot.setCurve(two,stopped));
    tickTwo();assert(fans.getPercent(two)==0);
    assert(reboot.setManual(two,5));assert(fans.getPercent(two)==5);
    reboot.setTemperature(two,1000,mock::currentMs);
    mock::currentMs+=250;reboot.update(mock::currentMs);
    assert(fans.getPercent(two)==100);
    CoolingController restored(fans,Serial);
    assert(restored.begin());
    assert(restored.pwmFloorSettings(two).start==40 && restored.pwmFloorSettings(two).run==25);
    assert(!restored.hasCalibration(two));
    assert(restored.pwmFloorSettings(ch).start==fanpwm::kAuto);
    assert(restored.effectivePwmFloors(ch).start==35);
    assert(restored.setPwmFloors(two,fanpwm::Floors()));
    assert(!restored.pwmFloorSettings(two).manual());
    assert(restored.effectivePwmFloors(two).run==0);
    std::cout << "PASS: automatic and user-defined starting/running PWM thresholds\n";
}
