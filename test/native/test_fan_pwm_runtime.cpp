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
    for (uint32_t hz : {250U, 2000U, 777U, 1000U}) {
        assert(fans.setPwmFrequency(hz));
        assert(fans.pwmFrequency() == hz);
        assertFrequency(hz);
        assert(mock::duty == oldDuty); // Includes 0%, 100%, and sibling duties.
    }
    const size_t calls = mock::pwmSetupCalls;
    assert(fans.setPwmFrequency(1000));
    for (uint32_t invalid : {0U, 249U, 2001U, UINT32_MAX})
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
    std::cout << "PASS: global PWM runtime, shared timers, rollback, isolation and DC guard\n";
}
