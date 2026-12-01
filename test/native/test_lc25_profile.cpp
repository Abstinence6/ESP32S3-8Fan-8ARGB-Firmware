#include <cassert>
#include <cstring>
#include <iostream>
#include <string>
#include <utility>

#include "Arduino.h"
#include "Preferences.h"
#include "PinMapSettings.h"
#include "FanController.h"
#include "ArgbController.h"
#include "CoolingController.h"
#include "HardwareTemperature.h"
#include "SerialConsole.h"

// Valid deployed PWM1 records, independently calculated for little-endian ESP32.
struct PwmRecord { uint32_t magic, version, hz, checksum; };
static const PwmRecord kLegacy1k = {0x50574d31, 1, 1000, 0xc2a64e2c};

static void seedFrequency(const char* name) {
    Preferences nvs;
    assert(nvs.begin(name, false));
    assert(nvs.putBytes("pwm-hz", &kLegacy1k, sizeof(kLegacy1k)) == sizeof(kLegacy1k));
}

static void reset() {
    Preferences::reset();
    mock::currentMs = 0;
    mock::pwmSetupFrequencyRequests.clear();
    assert(pinmap::settings().begin());
    pinmap::settings().cancel();
    assert(pinmap::settings().reserveAuxPins(0, 0));
}

static void assertOnly25kWasRequested() {
    assert(mock::pwmSetupFrequencyRequests.size() >= 8);
    for (uint32_t hz : mock::pwmSetupFrequencyRequests) assert(hz == 25000);
}

static void frequencyPolicy() {
    reset();
    FanController fans;
    assert(fans.begin());
    assert(fans.pwmFrequency() == 25000);
    assert(FanController::minPwmFrequency() == 25000);
    assert(FanController::maxPwmFrequency() == 25000);
    assert(FanController::pwmFrequencySupported(25000));
    for (uint32_t hz : {0U, 250U, 1000U, 24999U, 25001U, 50000U, UINT32_MAX}) {
        assert(!FanController::pwmFrequencySupported(hz));
        assert(!fans.setPwmFrequency(hz));
    }
    const uint8_t expectedPwm[8] = {21,17,39,42,6,16,10,14};
    const uint8_t expectedTach[8] = {47,11,40,2,5,15,9,13};
    for (uint8_t ch = 0; ch < 8; ++ch) {
        assert(mock::pin[ch] == expectedPwm[ch]);
        assert(mock::handlers[expectedTach[ch]] != nullptr);
        assert(mock::pwmFrequencyHz[ch] == 25000);
        assert(mock::duty[ch] == 255);
        assert(!fans.setPercent(ch, 50)); // New hardware has not been bench qualified.
        assert(fans.getPercent(ch) == 100);
    }
    assert(!fans.dcHardwareAvailable());
    assertOnly25kWasRequested();
}

static void storedFrequencyCannotBypassPolicy() {
    reset();
    seedFrequency("cooling-v1");
    seedFrequency("cooling-lc25-v1");
    FanController fans;
    assert(fans.begin());
    CoolingController cooling(fans, Serial);
    assert(cooling.begin());
    assert(cooling.pwmFrequency() == 25000);
    assertOnly25kWasRequested();
    Preferences nvs;
    PwmRecord stored = {};
    assert(nvs.begin("cooling-lc25-v1", false));
    assert(nvs.getBytes("pwm-hz", &stored, sizeof(stored)) == sizeof(stored));
    assert(stored.hz == 25000 && stored.checksum == 0x6ead0fa2);
    assert(nvs.begin("cooling-v1", false));
    assert(nvs.getBytes("pwm-hz", &stored, sizeof(stored)) == sizeof(stored));
    assert(std::memcmp(&stored, &kLegacy1k, sizeof(stored)) == 0);
    const size_t writes = Preferences::writeCount();
    FanController rebootFans;
    assert(rebootFans.begin());
    CoolingController reboot(rebootFans, Serial);
    assert(reboot.begin());
    assert(reboot.pwmFrequency() == 25000);
    assert(Preferences::writeCount() == writes);
    assertOnly25kWasRequested();
}

static void failedFrequencyRepairStaysAt25kAndFullPower() {
    reset();
    seedFrequency("cooling-lc25-v1");
    FanController fans;
    assert(fans.begin());
    Preferences::failNextWrite();
    CoolingController cooling(fans, Serial);
    assert(!cooling.begin());
    assert(fans.pwmFrequency() == 25000);
    for (uint8_t ch = 0; ch < 8; ++ch) assert(fans.getPercent(ch) == 100);
    assertOnly25kWasRequested();
    CoolingController retry(fans, Serial);
    assert(retry.begin());
    assert(retry.pwmFrequency() == 25000);
}

static void oldPinMapCannotDriveNewBoard() {
    reset();
    Preferences legacy;
    assert(legacy.begin("pinmap-proto-v2", false));
    const uint8_t unrelatedRecord[] = {1,2,3,4};
    assert(legacy.putBytes("pins", unrelatedRecord, sizeof(unrelatedRecord)) == sizeof(unrelatedRecord));
    assert(pinmap::settings().begin());
    const uint8_t expectedArgb[8] = {48,18,41,1,4,7,8,12};
    for (uint8_t ch = 0; ch < 8; ++ch) assert(pinmap::argbPin(ch) == expectedArgb[ch]);
    assert(pinmap::settings().applied().pcPower == 0);
    assert(pinmap::settings().applied().pcSense == 0);
}

static void oldSensorPinCannotDrivePcOptocoupler() {
    reset();
    Preferences legacy;
    assert(legacy.begin("ds18b20", false));
    const uint8_t oldPin = 38;
    assert(legacy.putBytes("ds-pin-r2", &oldPin, sizeof(oldPin)) == sizeof(oldPin));
    FanController fans;
    assert(fans.begin());
    CoolingController cooling(fans, Serial);
    assert(cooling.begin());
    HardwareTemperature sensors;
    assert(sensors.begin());
    assert(!sensors.ds18b20Enabled());
    assert(sensors.dsPin() == 0);
    assert(sensors.setDsPin(44)); // Actual LC25 J3 connection, U1 module pin36.
    HardwareTemperature reboot;
    assert(reboot.begin());
    assert(reboot.dsPin() == 44);
}

static void fixedPcRolesCannotBeRepurposed() {
    reset();
    auto& settings = pinmap::settings();
    const size_t writes = Preferences::writeCount();
    // Physical optocouplers remain connected even while PC control is disabled.
    for (uint8_t pin : {38, 43}) {
        for (uint8_t role : {0, 1, 2}) {
            assert(settings.start(1));
            assert(settings.set(role, 0, pin, 1));
            assert(!settings.commit(1));
            settings.cancel();
        }
    }
    for (const auto& pair : {std::pair<uint8_t, uint8_t>{38,44}, {44,43}, {43,38}}) {
        assert(settings.start(2));
        assert(settings.setPcPins(pair.first, pair.second, 2));
        assert(!settings.commit(2));
        settings.cancel();
    }
    assert(Preferences::writeCount() == writes);
    assert(settings.saved().pwm[0] == 21 && settings.saved().pcPower == 0);
    assert(settings.start(3));
    assert(settings.setPcPins(38, 43, 3));
    assert(settings.commit(3));
    assert(settings.applied().pcPower == 0); // Reboot is required.
    assert(settings.begin());
    assert(settings.applied().pcPower == 38 && settings.applied().pcSense == 43);
}

static void storedOptocouplerConflictIsRejected() {
    reset();
    // Valid PIN1 v2 wire record with independent CRC: PWM1 reassigned to GPIO38,
    // PC disabled, all other pins at LC25 defaults. Corruption is not the reason
    // this record must be rejected.
    const uint8_t record[] = {
        0x31,0x4e,0x49,0x50,0x02,0x26,0x11,0x27,0x2a,0x06,0x10,0x0a,
        0x0e,0x2f,0x0b,0x28,0x02,0x05,0x0f,0x09,0x0d,0x30,0x12,0x29,
        0x01,0x04,0x07,0x08,0x0c,0x00,0x00,0x00,0xea,0x10,0x28,0x14
    };
    Preferences nvs;
    assert(nvs.begin("pinmap-lc25-v1", false));
    assert(nvs.putBytes("pins", record, sizeof(record)) == sizeof(record));
    assert(!pinmap::settings().begin());
    assert(pinmap::settings().applied().pwm[0] == 21);
    assert(pinmap::settings().applied().pcPower == 0);
}

static void oneWireUsesOnlyItsBoardConnector() {
    reset();
    HardwareTemperature sensors;
    assert(sensors.begin());
    const size_t writes = Preferences::writeCount();
    for (uint8_t pin : {38, 43, 33}) assert(!sensors.setDsPin(pin));
    assert(!sensors.ds18b20Enabled());
    assert(Preferences::writeCount() == writes);
    assert(sensors.setDsPin(44));
    assert(sensors.ds18b20Enabled() && sensors.dsPin() == 44);
    assert(sensors.setDsPin(0));
    assert(!sensors.ds18b20Enabled());

    Preferences nvs;
    assert(nvs.begin("sensor-lc25-v1", false));
    const uint8_t conflictingPin = 38;
    assert(nvs.putBytes("ds-pin-r2", &conflictingPin, 1) == 1);
    HardwareTemperature reboot;
    assert(!reboot.begin());
    assert(!reboot.ds18b20Enabled() && reboot.dsPin() == 0);
}

static void serialFrequencyContract() {
    reset();
    FanController fans;
    ArgbController leds;
    assert(fans.begin() && leds.begin());
    CoolingController cooling(fans, Serial);
    assert(cooling.begin());
    SerialConsole console(Serial, fans, leds, cooling);
    console.begin();
    const auto command = [&console](const std::string& value) {
        Serial.out.clear();
        Serial.send(value + "\n");
        console.poll();
        return Serial.out;
    };
    assert(command("FANPWM?") == "FANPWM HZ=25000 MIN=25000 MAX=25000 DEFAULT=25000\n");
    assert(command("VERSION?").find(" HW_PROFILE=LC25") != std::string::npos);
    const size_t writes = Preferences::writeCount();
    const size_t setups = mock::pwmSetupCalls;
    for (const char* bad : {"FANPWM 250", "FANPWM 1000", "FANPWM 24999", "FANPWM 25001"})
        assert(command(bad) == "ERR FANPWM unsupported frequency\n");
    assert(command("FANPWM 25000") == "OK FANPWM\n");
    assert(Preferences::writeCount() == writes);
    assert(mock::pwmSetupCalls == setups);
    assertOnly25kWasRequested();
}

int main(int argc, char** argv) {
    const std::string selection = argc > 1 ? argv[1] : "all";
    if (selection == "policy" || selection == "all") frequencyPolicy();
    if (selection == "restore" || selection == "all") storedFrequencyCannotBypassPolicy();
    if (selection == "failure" || selection == "all") failedFrequencyRepairStaysAt25kAndFullPower();
    if (selection == "pinmap" || selection == "all") oldPinMapCannotDriveNewBoard();
    if (selection == "sensor" || selection == "all") oldSensorPinCannotDrivePcOptocoupler();
    if (selection == "roles" || selection == "all") fixedPcRolesCannotBeRepurposed();
    if (selection == "storedroles" || selection == "all") storedOptocouplerConflictIsRejected();
    if (selection == "onewire" || selection == "all") oneWireUsesOnlyItsBoardConnector();
    if (selection == "serial" || selection == "all") serialFrequencyContract();
    std::cout << "PASS: LC25 fixed 25 kHz, NVS isolation/recovery, fixed GPIO roles, serial contract and DC guard (" << selection << ")\n";
}
