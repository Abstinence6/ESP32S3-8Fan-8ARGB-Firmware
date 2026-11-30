#include <cassert>
#include <iostream>
#include <string>

#include "Arduino.h"
#include "Preferences.h"
#include "FanController.h"
#include "ArgbController.h"
#include "CoolingController.h"
#include "SerialConsole.h"

int main() {
    FanController fans;
    ArgbController leds;
    assert(fans.begin());
    assert(leds.begin());
    CoolingController cooling(fans, Serial);
    assert(cooling.begin());
    SerialConsole console(Serial, fans, leds, cooling);
    console.begin();
    const auto command = [&console](const std::string& input) {
        Serial.out.clear();
        Serial.send(input + "\n");
        console.poll();
        return Serial.out;
    };
    // Metadata is chunked, checksummed and separate from cooling state.
    assert(command("VERSION?").find(" META_NVS=1") != std::string::npos);
    const size_t beforeMeta = Preferences::writeCount();
    assert(command("META?") == "META STATE 0 0\n");
    assert(command("META BEGIN 0 9 3421780262") == "META ACK 3421780262 0\n");
    assert(command("META CHUNK 3421780262 0 31323334") == "META ACK 3421780262 4\n");
    assert(command("META CHUNK 3421780262 4 3536373839") == "META ACK 3421780262 9\n");
    assert(Preferences::writeCount() == beforeMeta);
    assert(command("META COMMIT 3421780262") == "OK META_SAVED 3421780262\n");
    assert(Preferences::writeCount() == beforeMeta+1);
    assert(command("META?") == "META STATE 9 3421780262\n");
    assert(command("META READ 3421780262 0") == "META DATA 3421780262 0 313233343536373839\n");
    assert(command("META BEGIN 0 9 3421780262").find("ERR META")==0);
    assert(Preferences::writeCount() == beforeMeta+1);

    // Separate persistent reserve command, no artificial 70% lower bound.
    assert(command("VERSION?").find(" FALLBACK_CH=1") != std::string::npos);
    assert(command("FALLBACKCH 1 0") == "OK FALLBACKCH_SAVED\n");
    assert(command("FALLBACKCH 2 35") == "OK FALLBACKCH_SAVED\n");
    assert(command("CONFIG 1").find(" FALLBACK=0 ") != std::string::npos);
    assert(command("CONFIG 2").find(" FALLBACK=35 ") != std::string::npos);
    assert(command("CONFIG 3").find(" FALLBACK=100 ") != std::string::npos);
    for (const char* input : {"FALLBACKCH 0 20", "FALLBACKCH 9 20", "FALLBACKCH 1 101",
                             "FALLBACKCH 1 -1", "FALLBACKCH 1 20 extra"}) {
        assert(command(input).find("ERR ") == 0);
    }
    assert(command("CONFIG 1").find(" FALLBACK=0 ") != std::string::npos);
    const std::string defaults = std::to_string(board::kFanPwmFrequencyHz);
    const std::string limits = " MIN=153 MAX=156555 DEFAULT=" + defaults + "\n";

    // Reading the applied value must not write flash or change duty.
    size_t writes = Preferences::writeCount();
    assert(command("FANPWM?") == "FANPWM HZ=" + defaults + limits);
    assert(Preferences::writeCount() == writes);
    assert(command("VERSION?").find(" FAN_PWM_NVS=1") != std::string::npos);

    // Reject malformed input before any hardware or persistent state changes.
    for (const char* input : {"FANPWM",
                             "FANPWM -500", "FANPWM +500", "FANPWM 500.5",
                             "FANPWM 0x3e8", "FANPWM 9999999999999999999999999",
                             "FANPWM 500 extra", "FANPWM? 500"}) {
        assert(command(input).find("ERR ") == 0);
        assert(Preferences::writeCount() == writes);
        assert(command("FANPWM?") == "FANPWM HZ=" + defaults + limits);
    }

    // Impossible divider requests are rejected without touching calibration,
    // storage or outputs. There is no fan-specific 250..2000 Hz restriction.
    for (const char* input : {"FANPWM 0", "FANPWM 152", "FANPWM 156556",
                             "FANPWM 4294967295"}) {
        assert(command(input) == "ERR FANPWM unsupported frequency\n");
        assert(Preferences::writeCount() == writes);
        assert(command("FANPWM?") == "FANPWM HZ=" + defaults + limits);
    }

    // HZ reports the nominal setting; the driver reports quantized integer Hz.
    const uint32_t frequencies[][2] = {
        {153, 152}, {200, 200}, {2001, 2001},
        {25000, 25000}, {156555, 156250}, {500, 500}
    };
    for (const auto& hz : frequencies) {
        const std::string value = std::to_string(hz[0]);
        assert(command("FANPWM " + value) == "OK FANPWM\n");
        assert(command("FANPWM?") == "FANPWM HZ=" + value + limits);
        assert(command("VERSION?").find(" PWM_HZ=" + value + " ") != std::string::npos);
        for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
            if (!board::channelEnabled(ch)) continue;
            assert(mock::pwmFrequencyHz[ch] == hz[1]);
            assert(mock::duty[ch] == 255);
        }
    }

    // Reapplying the current value is idempotent and has no flash wear.
    writes = Preferences::writeCount();
    assert(command("FANPWM 500") == "OK FANPWM\n");
    assert(Preferences::writeCount() == writes);

    // An NVS failure must never acknowledge success or report the rejected value.
    Preferences::failNextWrite();
    assert(command("FANPWM 1250").find("ERR FANPWM ") == 0);
    assert(command("FANPWM?") == "FANPWM HZ=500" + limits);
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        if (board::channelEnabled(ch)) assert(mock::pwmFrequencyHz[ch] == 500);

    // Changes are refused during calibration, even over the serial protocol.
    mock::pulse(board::kFanTachPins[0], 40);
    mock::currentMs += 1000;
    fans.update(millis());
    cooling.setTemperature(0, 350, millis());
    assert(cooling.startCalibration(0, millis()));
    writes = Preferences::writeCount();
    assert(command("FANPWM 750").find("ERR FANPWM calibration busy") == 0);
    assert(Preferences::writeCount() == writes);
    assert(cooling.calibrationActive());
    assert(cooling.cancelCalibration());
    assert(command("FANPWM 1250") == "OK FANPWM\n");

    // A fresh controller instance restores the saved setting without PC input.
    FanController rebootFans;
    assert(rebootFans.begin());
    CoolingController rebootCooling(rebootFans, Serial);
    assert(rebootCooling.begin());
    SerialConsole rebootConsole(Serial, rebootFans, leds, rebootCooling);
    Serial.out.clear();
    Serial.send("FANPWM?\n");
    rebootConsole.poll();
    assert(Serial.out == "FANPWM HZ=1250" + limits);

    std::cout << "PASS: runtime fan PWM serial validation, ACK/readback and NVS restore\n";
}
