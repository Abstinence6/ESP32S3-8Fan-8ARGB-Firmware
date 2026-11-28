#include <cassert>
#include <iostream>
#include "Arduino.h"
#include "BoardConfig.h"
#include "FanController.h"

#ifndef EXPECT_PWM_HZ
#error "Set EXPECT_PWM_HZ to the intended 250 / 1000 Hz test frequency"
#endif

int main() {
    static_assert(board::kN16R8Safe && board::kN16R8Fan2Rerouted,
                  "Test the actual 8-channel N16R8 GPIO configuration");
    static_assert(board::kDcSupplyPwmValidated,
                  "Test with the partial-duty build used by the user");
    static_assert(board::kFanPwmFrequencyHz == EXPECT_PWM_HZ,
                  "Requested PWM frequency differs from the build frequency");
    FanController fans;
    assert(fans.begin());
    assert(board::enabledChannelMask() == 0xFF);
    for (uint8_t ch = 0; ch < 8; ++ch) {
        assert(mock::pwmFrequencyHz[ch] == EXPECT_PWM_HZ);
        assert(mock::pwmResolutionBits[ch] == 8);
        assert(mock::duty[ch] == 255); // Retain full-speed boot/failsafe
        assert(fans.getPercent(ch) == 100);
    }
    assert(fans.setPercent(0, 50));
    assert(fans.getPercent(0) == 50);
    assert(mock::duty[0] == 128);
    assert(mock::duty[1] == 255);
    assert(fans.setPercent(0, 100));
    assert(mock::duty[0] == 255);
    assert(fans.setPercent(1, 50)); // Rerouted logical FAN2 stays usable
    assert(mock::duty[1] == 128);
    std::cout << "PASS: N16R8 fan 8-bit supply PWM at "
              << EXPECT_PWM_HZ << " Hz; initial state and duty unchanged\n";
}
