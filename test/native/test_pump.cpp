#include <cassert>
#include <iostream>
#include "CoolingController.h"
#include "PinMapSettings.h"

int main() {
    Preferences::reset();
    auto& map = pinmap::settings();
    assert(map.begin());
    FanController fans;
    assert(fans.begin());
    CoolingController cooling(fans, Serial);
    assert(cooling.begin());
    using State = CoolingController::PumpState;
    const uint8_t run = fans.dcHardwareAvailable() ? 60 : 100;
    auto time = [&](uint32_t delta, unsigned pulses, int temp = 350) {
        mock::currentMs += delta;
        if (temp >= 0) for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
            cooling.setTemperature(ch, temp, millis());
        mock::pulse(pinmap::tachPin(0), pulses);
        fans.update(millis());
        cooling.update(millis());
    };
    assert(cooling.pumpState(0) == State::Off);
    assert(!cooling.setPump(0, 59, run));
    assert(!cooling.setPump(0, 900, 0));
    assert(!cooling.setPump(1, 900, 100)); // N16R8 with disabled FAN2
    assert(cooling.setFanType(3, FanController::Type::TwoPin));
    assert(!cooling.setPump(3, 900, 100));
    if (!fans.dcHardwareAvailable()) assert(!cooling.setPump(0, 900, 60));
    time(1000, 40); // valid TACH measured before provisioning is not startup proof
    assert(fans.tachReliable(0));
    Preferences::failNextWrite();
    assert(!cooling.setPump(0, 900, run));
    assert(cooling.pumpState(0) == State::Off);
    assert(cooling.setPump(0, 900, run));
    assert(cooling.mode(0) == CoolingController::Mode::Pump);
    assert(cooling.pumpState(0) == State::Starting && fans.getPercent(0) == 100);
    const auto writes = Preferences::writeCount();
    assert(cooling.setPump(0, 900, run));
    assert(Preferences::writeCount() == writes);
    assert(!cooling.setFanType(0, FanController::Type::TwoPin));
    assert(!cooling.setPulsesPerRevolution(0, 3));
    assert(!cooling.setFanThresholds(0, 3, 85, 120));
    assert(!cooling.setPwmFrequency(500));
    assert(!cooling.setManual(0, 0));
    assert(!cooling.setAuto(0));
    assert(!cooling.setAutoMask(0b101));
    assert(!cooling.setManualMask(0b101, 100));
    assert(cooling.mode(2) == CoolingController::Mode::Auto);
    assert(!cooling.setFixedRpm(0, 0));
    assert(!cooling.startCalibration(0, millis()));

    for (int i = 0; i < 3; ++i) {
        time(1000, 0);
        assert(fans.getPercent(0) == 100 && cooling.pumpState(0) == State::Starting);
    }
    time(1000, 0);
    assert(cooling.pumpState(0) == State::Fault && cooling.faulted(0));
    assert(fans.getPercent(0) == 100 && !fans.tachObserved(2));
    assert(cooling.faultAt(cooling.faultCount() - 1).code == 5);
    time(1000, 40);
    assert(cooling.pumpState(0) == State::Fault); // no automatic unlatch
    assert(cooling.clearFault(0));
    for (int i = 0; i < 3; ++i) {
        time(1000, 40);
        assert(fans.getPercent(0) == 100);
    }
    time(1000, 40);
    assert(cooling.pumpState(0) == State::Running && fans.getPercent(0) == run);
    time(1000, 40, 950);
    assert(fans.getPercent(0) == 100);
    time(1000, 40);
    assert(fans.getPercent(0) == run);
    for (unsigned i = 0; i < 10; ++i) time(1000, 40, -1);
    assert(cooling.pumpState(0) == State::Running && fans.getPercent(0) == run);
    time(1000, 40, -1);
    assert(cooling.pumpState(0) == State::Running && fans.getPercent(0) == 100);
    time(11000, 440); // stalled sampling loop cannot supply a current TACH window
    assert(fans.getPercent(0) == 100);
    assert(cooling.pumpState(0) == State::Fault);
    assert(cooling.faultAt(cooling.faultCount() - 1).code == 6);
    assert(mock::duty[0] == 255);
    assert(cooling.clearFault(0));
    for (int i = 0; i < 4; ++i) time(1000, 40);
    time(1000, 20); // electrically plausible but below the commissioned RPM
    assert(fans.tachReliable(0) && cooling.pumpState(0) == State::Fault);
    assert(cooling.faultAt(cooling.faultCount() - 1).code == 6);
    assert(fans.getPercent(0) == 100);
    assert(cooling.clearFault(0));
    for (int i = 0; i < 4; ++i) time(1000, 40);

    if (fans.dcHardwareAvailable()) {
        assert(cooling.setMasterFansEnabled(false, millis()));
        assert(cooling.masterFansStopped() && cooling.pumpState(0) == State::Paused);
        assert(fans.getPercent(0) == 0);
        time(5000, 0);
        assert(!cooling.faulted(0));
        assert(cooling.setMasterFansEnabled(true, millis()));
        time(1000, 40);
        assert(cooling.pumpState(0) == State::Starting && fans.getPercent(0) == 100);
        for (int i = 0; i < 4; ++i) time(1000, 40);
        cooling.setPcStandby(true, true, 0, millis());
        assert(cooling.masterFansStopped() && fans.getPercent(0) == 0);
        cooling.setPcStandby(false, false, 0, millis());
        assert(fans.getPercent(0) == 100);
    } else {
        assert(!cooling.setMasterFansEnabled(false, millis()));
        cooling.setPcStandby(true, true, 0, millis());
        assert(!cooling.masterFansStopped() && fans.getPercent(0) == 100);
    }

    CoolingController reboot(fans, Serial);
    assert(reboot.begin());
    assert(reboot.pumpState(0) == State::Starting && fans.getPercent(0) == 100);
    assert(reboot.pumpMinRpm(0) == 900 && reboot.pumpRunPwm(0) == run);
    Preferences::failNextWrite();
    assert(!reboot.setPump(0, 0, 0));
    assert(reboot.pumpState(0) == State::Starting);
    assert(reboot.setPump(0, 0, 0));
    assert(reboot.mode(0) == CoolingController::Mode::Auto);
    CoolingController unprovisioned(fans, Serial);
    assert(unprovisioned.begin() && unprovisioned.pumpState(0) == State::Off);

    Preferences nvs;
    assert(nvs.begin("cooling-v1", false));
    const uint8_t corrupt = 1;
    assert(nvs.putBytes("pump1", &corrupt, sizeof(corrupt)) == sizeof(corrupt));
    CoolingController bad(fans, Serial);
    assert(bad.begin());
    assert(bad.pumpState(0) == State::ConfigFault && !bad.setManual(0, 0));
    assert(fans.getPercent(0) == 100);
    assert(bad.setPump(0, 0, 0));

    assert(bad.setPump(0, 900, run));
    assert(map.start(millis()));
    assert(map.set(0, 0, 0, millis()) && map.set(1, 0, 0, millis()));
    assert(map.commit(millis()));
    assert(pinmap::fanEnabled(0)); // save for reboot only
    assert(!bad.setPump(0, 1000, run)); // no new setup against a pending changed map
    assert(map.begin() && !pinmap::fanEnabled(0));
    const uint8_t oldTach = board::kFanTachPins[0];
    mock::pin[0] = 0;
    mock::handlers[oldTach] = nullptr;
    mock::duty[0] = 0;
    FanController remappedFans;
    assert(remappedFans.begin());
    CoolingController remapped(remappedFans, Serial);
    assert(remapped.begin() && remapped.pumpState(0) == State::ConfigFault);
    assert(!remapped.setPump(0, 900, run));
    assert(remapped.setPump(0, 0, 0));
    assert(mock::pin[0] == 0 && mock::duty[0] == 0 && mock::handlers[oldTach] == nullptr);
    std::cout << "PASS: pump NVS, unverified startup, latched TACH loss and explicit global power controls\n";
}
