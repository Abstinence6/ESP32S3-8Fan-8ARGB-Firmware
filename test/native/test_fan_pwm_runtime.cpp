#include <cassert>
#include <iostream>
#include "Arduino.h"
#include "FanController.h"

static void assertFrequency(uint32_t hz) {
    for (uint8_t ch = 0; ch < 8; ++ch) {
        if (!board::channelEnabled(ch)) {
            assert(mock::pwmSetupCallsByChannel[ch] == 0);
            assert(mock::pin[ch] == 0);
            continue;
        }
        assert(mock::pwmFrequencyHz[ch] == hz);
        assert(mock::pwmResolutionBits[ch] == 8);
        assert(mock::pin[ch] == board::kFanPwmPins[ch]);
    }
}

int main() {
    FanController fans;
    assert(fans.begin());
    const uint8_t requested[8] = {0, 37, 83, 100, 37, 83, 0, 100};
    for (uint8_t ch = 0; ch < 8; ++ch) {
        if (!board::channelEnabled(ch)) continue;
        assert(fans.setPercent(ch, requested[ch]) ==
               (requested[ch] == 100 || board::kDcSupplyPwmValidated));
    }
    const auto oldDuty = mock::duty;
    // Independent requested/actual fixtures include low/high frequencies and
    // divider quantization. Public readback keeps the nominal selected value.
    const uint32_t frequencies[][2] = {
        {153,152}, {200,200}, {249,248}, {250,250}, {2000,2000}, {2001,2001},
        {25000,25000}, {156250,156250}, {156555,156250}, {777,777}, {1000,1000}
    };
    assert(FanController::minPwmFrequency() == 153);
    assert(FanController::maxPwmFrequency() == 156555);
    for (const auto& hz : frequencies) {
        assert(FanController::pwmFrequencySupported(hz[0]));
        assert(fans.setPwmFrequency(hz[0]));
        assert(fans.pwmFrequency() == hz[0]);
        assertFrequency(hz[1]);
        assert(mock::duty == oldDuty); // Includes 0%, 100%, and sibling duties.
    }
    const size_t calls = mock::pwmSetupCalls;
    assert(fans.setPwmFrequency(1000));
    for (uint32_t invalid : {0U, 152U, 156556U, 16777216U, UINT32_MAX})
        assert(!fans.setPwmFrequency(invalid));
    assert(mock::pwmSetupCalls == calls);
    assert(mock::duty == oldDuty);

    // A failure after earlier timers changed must restore EVERY timer and duty.
    mock::pwmSetupFailures = {mock::pwmSetupCalls + 3};
    assert(!fans.setPwmFrequency(1500));
    assert(fans.pwmFrequency() == 1000);
    assertFrequency(1000);
    assert(mock::duty == oldDuty);

    // Failed rollback must never leave a lower command active on mixed timers.
    size_t channels = 0;
    for (uint8_t ch = 0; ch < 8; ++ch) channels += board::channelEnabled(ch);
    const size_t start = mock::pwmSetupCalls;
    mock::pwmSetupFailures = {start + 3, start + channels + 1, start + channels + 2};
    assert(!fans.setPwmFrequency(1750));
    assert(fans.pwmFrequency() == 0);
    for (uint8_t ch = 0; ch < 8; ++ch) {
        if (!board::channelEnabled(ch)) continue;
        assert(fans.getPercent(ch) == 100);
        assert(!fans.canControl(ch, 50));
        assert(!fans.setPercent(ch, 0));
        assert(mock::duty[ch] == 255);
    }
    // A failed repair must not silently clear the full-speed fault latch.
    mock::pwmSetupFailures = {mock::pwmSetupCalls + 3};
    assert(!fans.setPwmFrequency(1500));
    assert(fans.pwmFrequency() == 0);
    assert(!fans.canControl(0, 50));
    // Even the old nominal frequency must repair hardware after that failure.
    mock::pwmSetupFailures.clear();
    assert(fans.setPwmFrequency(1000));
    assert(fans.pwmFrequency() == 1000);
    assertFrequency(1000);
    assert(fans.setPercent(0, 50) == board::kDcSupplyPwmValidated);
    assert(mock::duty[0] == (board::kDcSupplyPwmValidated ? 128U : 255U));
    // Limits follow the clock; no frequency cap is copied from the test range.
    mock::xtalFrequencyMhz = 20;
    assert(FanController::minPwmFrequency() == 77);
    assert(FanController::maxPwmFrequency() == 78277);
    assert(FanController::pwmFrequencySupported(77));
    assert(FanController::pwmFrequencySupported(78277));
    assert(!FanController::pwmFrequencySupported(76));
    assert(!FanController::pwmFrequencySupported(78278));
    const size_t setupsBeforeBoot = mock::pwmSetupCalls;
    const auto dutyBeforeBoot = mock::duty;
    const auto pinsBeforeBoot = mock::pin;
    mock::xtalFrequencyMhz = 0;
    FanController noClock;
    assert(!noClock.begin());
    assert(mock::pwmSetupCalls == setupsBeforeBoot);
    assert(mock::duty == dutyBeforeBoot && mock::pin == pinsBeforeBoot);
    mock::xtalFrequencyMhz = 40;
    std::cout << "PASS: global PWM runtime, shared timers, rollback, isolation and DC guard\n";
}
