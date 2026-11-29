#include <cassert>
#include <cstring>
#include <iostream>
#include "HardwareTemperature.h"
#include "PinMapSettings.h"

int main() {
    Preferences::reset();
    assert(pinmap::settings().begin());
    FanController fans;
    assert(fans.begin());
    CoolingController cooling(fans, Serial);
    assert(cooling.begin());
    HardwareTemperature hw;
    assert(hw.begin());
    assert(!hw.enabled());
    NtcConfig config;
    uint16_t temp = 0;
    assert(config.temperature(1650, temp) && temp == 250);
    assert(config.temperature(872, temp) && temp > 490 && temp < 510);
    assert(!config.temperature(0, temp));
    assert(!config.temperature(3300, temp));
    assert(!config.temperature(3100, temp));
    config.pin = 3;
    assert(!hw.setNtcConfig(config));
    config.pin = board::kFanPwmPins[4]; // occupied ADC-capable GPIO6
    assert(!hw.setNtcConfig(config));
    config.pin = 18;
    assert(hw.setNtcConfig(config));
    assert(hw.enabled() && hw.sensorCount() == 1);
    assert(pinmap::settings().reservedAuxPin() == 18);
    assert(!hw.setDsPin(18)); // NTC owns this pin
    assert(!hw.setDsPin(3));  // strapping
    assert(!hw.setDsPin(14)); // PWM8
    assert(!hw.setDsPin(19)); // native USB
    assert(!hw.setDsPin(36)); // memory bus
    assert(hw.dsPinAvailable(38));
    assert(hw.setDsPin(38));
    assert(hw.ds18b20Enabled() && hw.dsPin() == 38);
    assert(pinmap::settings().reservedDsPin() == 38);
    assert(!hw.dsPinAvailable(18));
    assert(pinmap::settings().start(0));
    assert(pinmap::settings().set(0, 0, 38, 0));
    assert(!pinmap::settings().commit(0));
    pinmap::settings().cancel();
    assert(pinmap::settings().start(0));
    assert(pinmap::settings().set(0, 0, 18, 0));
    assert(!pinmap::settings().commit(0));
    pinmap::settings().cancel();
    assert(hw.setAddress(0, "FE4E544300000001"));
    assert(hw.setMode(0, HardwareTemperature::Mode::Local));
    assert(!hw.acceptsPc(0));
    mock::analogMillivolts[18] = 1650;
    mock::currentMs = 5000;
    hw.update(mock::currentMs, cooling);
    assert(cooling.temperature(0) == 250);
    assert(std::strcmp(cooling.temperatureSourceName(0), "ntc") == 0);
    char id[17] = {};
    bool valid = false;
    uint32_t age = 0;
    assert(hw.sensorInfo(0, id, temp, valid, age, mock::currentMs));
    assert(valid && temp == 250 && std::strcmp(id, "FE4E544300000001") == 0);
    mock::analogMillivolts[18] = 0;
    mock::currentMs += 11000;
    hw.update(mock::currentMs, cooling);
    cooling.update(mock::currentMs);
    assert(!cooling.temperatureFresh(0, mock::currentMs));
    assert(fans.getPercent(0) == 100);
    assert(hw.sensorInfo(0, id, temp, valid, age, mock::currentMs) && !valid);

    HardwareTemperature reboot;
    assert(reboot.begin());
    assert(reboot.ntcConfig().pin == 18);
    assert(reboot.dsPin() == 38);
    assert(pinmap::settings().reservedDsPin() == 38);
    Preferences::failNextWrite();
    assert(!reboot.setDsPin(0));
    assert(reboot.dsPin() == 38);
    assert(pinmap::settings().reservedDsPin() == 38);
    assert(reboot.mode(0) == HardwareTemperature::Mode::Local);
    Preferences::failNextWrite();
    config.pin = 0;
    assert(!reboot.setNtcConfig(config));
    assert(pinmap::settings().reservedAuxPin() == 18);
    assert(reboot.ntcConfig().pin == 18);
    assert(reboot.setNtcConfig(config));
    assert(pinmap::settings().reservedAuxPin() == 0);
    assert(reboot.ds18b20Enabled());
    assert(reboot.setDsPin(0));
    assert(pinmap::settings().reservedDsPin() == 0);
    assert(!reboot.enabled());
    std::cout << "PASS: NTC conversion, mapping, GPIO reservation, NVS and stale safety\n";
}
