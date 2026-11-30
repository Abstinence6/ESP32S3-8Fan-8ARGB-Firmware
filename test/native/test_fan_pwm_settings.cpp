#include <cassert>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <vector>
#include "Arduino.h"
#include "CoolingController.h"

// Deployed v4 image: old calibration has no record of its PWM frequency.
struct FanV4 {
    uint32_t magic;
    uint8_t version;
    CoolingController::CurvePoint curve[5];
    CoolingController::CurvePoint secondCurve[5];
    uint16_t rpm[21];
    uint8_t calibrated, minStart, minRun, ppr, criticalC;
    uint16_t stallRpm;
    uint8_t pidEnabled, dualEnabled, fanType;
    uint32_t checksum;
};

static void seedCalibration(const char* key) {
    FanV4 fan = {};
    fan.magic = 0x46414E53UL;
    fan.version = 4;
    const CoolingController::CurvePoint curve[5] = {
        {25,30}, {35,45}, {50,60}, {65,85}, {80,100}
    };
    std::memcpy(fan.curve, curve, sizeof(curve));
    std::memcpy(fan.secondCurve, curve, sizeof(curve));
    fan.calibrated = 1;
    fan.minStart = 45;
    fan.minRun = 35;
    fan.ppr = 4;
    fan.criticalC = 90;
    fan.stallRpm = 150;
    fan.pidEnabled = 1;
    fan.dualEnabled = 1;
    fan.fanType = 3;
    fan.rpm[20] = 1800;
    uint32_t hash = 2166136261UL;
    const auto* bytes = reinterpret_cast<const uint8_t*>(&fan);
    for (size_t i = 0; i < offsetof(FanV4, checksum); ++i)
        hash = (hash ^ bytes[i]) * 16777619UL;
    fan.checksum = hash;
    Preferences storage;
    assert(storage.begin("cooling-v1", false));
    assert(storage.putBytes(key, &fan, sizeof(fan)) == sizeof(fan));
}

static void assertProfilePreserved(const CoolingController& cooling) {
    assert(cooling.curve(0)[0].pwm == 30);
    assert(cooling.curve(0, true)[1].pwm == 45);
    assert(cooling.pulsesPerRevolution(0) == 4);
    assert(cooling.criticalTemperature(0) == 90);
    assert(cooling.stallThreshold(0) == 150);
    assert(cooling.dualSensor(0));
    assert(cooling.fanType(0) == FanController::Type::ThreePin);
}

static void seedAllCalibrations() {
    for (uint8_t ch = 0; ch < 8; ++ch) {
        char key[8];
        std::snprintf(key, sizeof(key), "fan%u", ch + 1);
        seedCalibration(key);
    }
}

static void establishFrequency() {
    Preferences::reset();
    FanController fans;
    assert(fans.begin());
    CoolingController cooling(fans, Serial);
    assert(cooling.begin());
}

static void freshTemperatureAndTach(FanController& fans, CoolingController& cooling) {
    mock::currentMs += 5000;
    fans.update(mock::currentMs);
    for (uint8_t ch = 0; ch < 8; ++ch)
        if (board::channelEnabled(ch)) mock::pulse(board::kFanTachPins[ch], 40);
    mock::currentMs += 1000;
    fans.update(mock::currentMs);
    for (uint8_t ch = 0; ch < 8; ++ch) {
        cooling.setTemperature(ch, 450, mock::currentMs);
        cooling.setTemperature(ch, 450, mock::currentMs, true);
    }
}

static void assertCalibrationCleared(const CoolingController& cooling, uint8_t ch) {
    assert(!cooling.hasCalibration(ch));
    assert(!cooling.closedLoop(ch));
    assert(cooling.rpmAt(ch, 20) == 0);
    assert(cooling.minStartPwm(ch) == 30);
    assert(cooling.minRunPwm(ch) == 20);
}

static void unknownFrequencyInvalidatesLegacyCalibration() {
    Preferences::reset();
    seedCalibration("fan1");
    FanController fans;
    assert(fans.begin());
    CoolingController cooling(fans, Serial);
    assert(cooling.begin());
    // Missing frequency identity must not revive calibration after an upgrade.
    assertCalibrationCleared(cooling, 0);
    assertProfilePreserved(cooling);
    assert(cooling.pwmFrequency() == board::kFanPwmFrequencyHz);
}

static void changePersistsAndInvalidatesAllCalibrations() {
    establishFrequency();
    seedAllCalibrations();
    FanController fans;
    assert(fans.begin());
    CoolingController cooling(fans, Serial);
    assert(cooling.begin());
    assert(cooling.hasCalibration(0)); // Known identity preserves valid v4 data.
    freshTemperatureAndTach(fans, cooling);
    assert(cooling.setFixedRpm(0, 1200));
    assert(cooling.setManual(2, 37));
    assert(fans.getPercent(2) == 37);
    const size_t beforeWrites = Preferences::writeCount();
    const size_t beforeSetups = mock::pwmSetupCalls;
    for (uint32_t impossible : {0U, 152U, 156556U, 16777216U, UINT32_MAX}) {
        assert(!cooling.setPwmFrequency(impossible));
        assert(cooling.hasCalibration(0));
        assert(cooling.closedLoop(0));
        assert(cooling.rpmAt(0, 20) == 1800);
        assert(cooling.minStartPwm(0) == 45);
        assert(cooling.minRunPwm(0) == 35);
        assert(cooling.mode(0) == CoolingController::Mode::FixedRpm);
        assert(fans.getPercent(2) == 37);
    }
    assert(Preferences::writeCount() == beforeWrites);
    assert(mock::pwmSetupCalls == beforeSetups);
    assert(cooling.setPwmFrequency(25000));
    assert(cooling.pwmFrequency() == 25000);
    assert(cooling.mode(0) == CoolingController::Mode::Auto);
    assert(fans.getPercent(0) == 100);
    assert(cooling.mode(2) == CoolingController::Mode::Manual);
    assert(fans.getPercent(2) == 37);
    assert(!fans.tachReliable(2)); // Do not reuse a measurement across the change.
    for (uint8_t ch = 0; ch < 8; ++ch) assertCalibrationCleared(cooling, ch);
    assertProfilePreserved(cooling);
    const size_t writes = Preferences::writeCount();
    const size_t setups = mock::pwmSetupCalls;
    assert(cooling.setPwmFrequency(25000));
    assert(!cooling.setPwmFrequency(152));
    assert(!cooling.setPwmFrequency(156556));
    assert(Preferences::writeCount() == writes);
    assert(mock::pwmSetupCalls == setups);

    FanController rebootFans;
    assert(rebootFans.begin());
    CoolingController reboot(rebootFans, Serial);
    assert(reboot.begin());
    assert(reboot.pwmFrequency() == 25000);
    for (uint8_t ch = 0; ch < 8; ++ch) assertCalibrationCleared(reboot, ch);
    assertProfilePreserved(reboot);

    freshTemperatureAndTach(rebootFans, reboot);
    assert(reboot.startCalibration(0, mock::currentMs));
    const size_t busyWrites = Preferences::writeCount();
    assert(!reboot.setPwmFrequency(1000));
    assert(reboot.calibrationActive());
    assert(reboot.pwmFrequency() == 25000);
    assert(Preferences::writeCount() == busyWrites);
    assert(reboot.cancelCalibration());
}

static void frequencyChangeHonorsImmediateSafety() {
    establishFrequency();
    FanController fans;
    assert(fans.begin());
    CoolingController cooling(fans, Serial);
    assert(cooling.begin());
    freshTemperatureAndTach(fans, cooling);
    assert(cooling.setManual(0, 37));
    assert(cooling.setManual(2, 37));
    // Safety must be checked without waiting for a regulation tick.
    mock::currentMs += 10001;
    assert(fans.getPercent(0) == 37);
    assert(cooling.setPwmFrequency(1500));
    assert(fans.getPercent(0) == 100);
    assert(fans.getPercent(2) == 100);
    freshTemperatureAndTach(fans, cooling);
    assert(cooling.setManual(0, 37));
    cooling.setTemperature(0, 1000, mock::currentMs);
    assert(cooling.setPwmFrequency(2000));
    assert(fans.getPercent(0) == 100);
    // Startup/restart protection also remains in force on the next change.
    assert(cooling.clearFault(2));
    assert(cooling.setPwmFrequency(250));
    assert(fans.getPercent(2) == 100);
}

static void partialInvalidationFailureKeepsOldFrequency() {
    establishFrequency();
    seedAllCalibrations();
    FanController fans;
    assert(fans.begin());
    CoolingController cooling(fans, Serial);
    assert(cooling.begin());
    freshTemperatureAndTach(fans, cooling);
    assert(cooling.setFixedRpm(0, 1200));
    const size_t setups = mock::pwmSetupCalls;
    Preferences::failWriteAfter(1);
    assert(!cooling.setPwmFrequency(1500));
    assert(mock::pwmSetupCalls == setups);
    assert(cooling.pwmFrequency() == board::kFanPwmFrequencyHz);
    assertCalibrationCleared(cooling, 0);
    assert(cooling.mode(0) == CoolingController::Mode::Auto);
    assert(fans.getPercent(0) == 100);
    assert(cooling.hasCalibration(2)); // Still valid at the unchanged frequency.
    FanController rebootFans;
    assert(rebootFans.begin());
    CoolingController reboot(rebootFans, Serial);
    assert(reboot.begin());
    assert(reboot.pwmFrequency() == board::kFanPwmFrequencyHz);
    assertCalibrationCleared(reboot, 0);
    assert(reboot.hasCalibration(2));
}

static void frequencyRecordFailureRestoresHardwareAndOldBootValue() {
    establishFrequency();
    FanController fans;
    assert(fans.begin());
    CoolingController cooling(fans, Serial);
    assert(cooling.begin());
    freshTemperatureAndTach(fans, cooling);
    assert(cooling.setManual(0, 37));
    const size_t writes = Preferences::writeCount();
    Preferences::failNextWrite();
    assert(!cooling.setPwmFrequency(1500));
    assert(Preferences::writeCount() == writes);
    assert(cooling.pwmFrequency() == board::kFanPwmFrequencyHz);
    assert(fans.getPercent(0) == 37);
    assert(mock::pwmFrequencyHz[0] == board::kFanPwmFrequencyHz);
    FanController rebootFans;
    assert(rebootFans.begin());
    CoolingController reboot(rebootFans, Serial);
    assert(reboot.begin());
    assert(reboot.pwmFrequency() == board::kFanPwmFrequencyHz);
}

static void failedStorageRollbackLocksFullSpeedUntilRepair() {
    establishFrequency();
    FanController fans;
    assert(fans.begin());
    CoolingController cooling(fans, Serial);
    assert(cooling.begin());
    freshTemperatureAndTach(fans, cooling);
    assert(cooling.setManual(0, 37));
    size_t channels = 0;
    for (uint8_t ch = 0; ch < 8; ++ch) channels += board::channelEnabled(ch);
    mock::pwmSetupFailures = {mock::pwmSetupCalls + channels + 3};
    Preferences::failNextWrite();
    assert(!cooling.setPwmFrequency(1500));
    assert(cooling.pwmFrequency() == 0);
    assert(fans.getPercent(0) == 100);
    assert(!cooling.setManual(0, 0));
    mock::currentMs += 250;
    cooling.update(mock::currentMs);
    assert(fans.getPercent(0) == 100);
    mock::pwmSetupFailures.clear();
    assert(cooling.setPwmFrequency(board::kFanPwmFrequencyHz));
    assert(cooling.pwmFrequency() == board::kFanPwmFrequencyHz);
    assert(cooling.setManual(0, 37));
    assert(fans.getPercent(0) == 37);
}

static void corruptRecordCannotReviveCalibration() {
    establishFrequency();
    {
        FanController fans;
        assert(fans.begin());
        CoolingController cooling(fans, Serial);
        assert(cooling.begin());
        assert(cooling.setPwmFrequency(1500));
    }
    seedAllCalibrations();
    Preferences storage;
    assert(storage.begin("cooling-v1", false));
    std::vector<uint8_t> corrupt(storage.getBytesLength("pwm-hz"));
    assert(!corrupt.empty());
    assert(storage.getBytes("pwm-hz", corrupt.data(), corrupt.size()) == corrupt.size());
    corrupt[0] ^= 1;
    assert(storage.putBytes("pwm-hz", corrupt.data(), corrupt.size()) == corrupt.size());
    FanController fans;
    assert(fans.begin());
    CoolingController cooling(fans, Serial);
    assert(cooling.begin());
    assert(cooling.pwmFrequency() == board::kFanPwmFrequencyHz);
    for (uint8_t ch = 0; ch < 8; ++ch) assertCalibrationCleared(cooling, ch);
    assertProfilePreserved(cooling);
}

static void bootStorageFailureStopsBeforeUnsafeCalibrationUse() {
    Preferences::reset();
    seedAllCalibrations();
    FanController fans;
    assert(fans.begin());
    CoolingController cooling(fans, Serial);
    Preferences::failNextWrite();
    assert(!cooling.begin());
    for (uint8_t ch = 0; ch < 8; ++ch)
        if (board::channelEnabled(ch)) assert(fans.getPercent(ch) == 100);
    CoolingController retry(fans, Serial);
    assert(retry.begin());
    for (uint8_t ch = 0; ch < 8; ++ch) assertCalibrationCleared(retry, ch);
}

static void resonanceBandsPersistAndDoNotLowerDuty() {
    resonance::Bands b={900,1100,1300,1400};
    assert(resonance::valid(b));
    assert(!resonance::valid({900,1100,1000,1200}));
    assert(!resonance::valid({0,500,0,0}));
    auto rpm=[](uint8_t p){return static_cast<uint16_t>(p*20U);};
    assert(resonance::avoidRpm(b,1000)==1101);
    assert(resonance::avoidDuty(b,50,rpm)==56);
    assert(resonance::avoidDuty(b,0,rpm)==0);
    assert(resonance::avoidDuty(b,100,rpm)==100);
    assert(resonance::rampDuty(b,56,54,40,rpm)==44);
    assert(resonance::rampDuty(b,40,50,60,rpm)==56);
    assert(resonance::avoidDuty({900,20000,0,0},50,rpm)==100);
    establishFrequency();
    FanController fans;assert(fans.begin());
    CoolingController cooling(fans,Serial);assert(cooling.begin());
    assert(!cooling.resonanceReady(0)); // calibration and live TACH required
    assert(cooling.setResonance(0,b));
    const auto writes=Preferences::writeCount();
    assert(cooling.setResonance(0,b));assert(Preferences::writeCount()==writes);
    Preferences::failNextWrite();
    assert(!cooling.setResonance(0,{500,600,0,0}));
    assert(cooling.resonanceBands(0).low1==900);
    CoolingController rebooted(fans,Serial);assert(rebooted.begin());
    assert(rebooted.resonanceBands(0).high2==1400);
    assert(!rebooted.resonanceReady(0));
    assert(rebooted.setFanType(0,FanController::Type::TwoPin));
    assert(!rebooted.setResonance(0,{500,600,0,0}));
    assert(rebooted.setResonance(0,{})); // clearing always allowed
}
int main() {
    resonanceBandsPersistAndDoNotLowerDuty();
    unknownFrequencyInvalidatesLegacyCalibration();
    changePersistsAndInvalidatesAllCalibrations();
    frequencyChangeHonorsImmediateSafety();
    partialInvalidationFailureKeepsOldFrequency();
    frequencyRecordFailureRestoresHardwareAndOldBootValue();
    failedStorageRollbackLocksFullSpeedUntilRepair();
    corruptRecordCannotReviveCalibration();
    bootStorageFailureStopsBeforeUnsafeCalibrationUse();
    std::cout << "PASS: PWM persistence, calibration invalidation, failure recovery and safety\n";
}
