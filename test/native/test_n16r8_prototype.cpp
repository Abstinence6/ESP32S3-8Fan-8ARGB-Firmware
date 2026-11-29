#include <cassert>
#include <iostream>
#include "Arduino.h"
#include "BoardConfig.h"
#include "PinMapSettings.h"
#include "FanController.h"
#include "ArgbController.h"

int main() {
    static_assert(board::kN16R8Prototype && board::kN16R8Safe &&
                  board::kN16R8Fan2Rerouted, "Require separate prototype build");
    static_assert(board::enabledChannelMask() == 255, "All eight channels");
    const uint8_t pwm[8] = {21,18,39,42,6,16,10,14};
    const uint8_t tach[8] = {47,11,40,2,5,15,9,13};
    const uint8_t argb[8] = {48,17,41,1,4,7,8,12};
    Preferences::reset();
    Preferences pcb;
    assert(pcb.begin("pinmap-v1", false));
    const uint8_t sentinel[] = {1,2,3,4};
    assert(pcb.putBytes("pins", sentinel, sizeof(sentinel)) == sizeof(sentinel));
    auto& settings = pinmap::settings();
    assert(settings.begin());
    assert(pinmap::validate(settings.applied()));
    for (uint8_t i=0; i<8; ++i) {
        assert(pinmap::pwmPin(i)==pwm[i]);
        assert(pinmap::tachPin(i)==tach[i]);
        assert(pinmap::argbPin(i)==argb[i]);
    }
    assert(!settings.reserveAuxPin(18));
    assert(!pinmap::allowed(46, 22));
    assert(!pinmap::allowed(35, 1));
    assert(!pinmap::allowed(36, 9));
    assert(!pinmap::allowed(37, 17));
    FanController fans;
    assert(fans.begin());
    for (uint8_t i=0; i<8; ++i) {
        assert(mock::pin[i]==pwm[i]);
        assert(mock::handlers[tach[i]]!=nullptr);
        assert(fans.getPercent(i)==100);
    }
    assert(mock::handlers[36]==nullptr);
    assert(fans.canControl(1, 55)==board::kDcSupplyPwmValidated);
    ArgbController rgb;
    assert(rgb.begin());
    for(uint8_t i=0;i<8;++i)assert(rgb.pixelCount(i)>0);
    assert(settings.factory(100));
    uint8_t original[sizeof(sentinel)]={};
    assert(pcb.getBytes("pins",original,sizeof(original))==sizeof(original));
    for(size_t i=0;i<sizeof(original);++i)assert(original[i]==sentinel[i]);
    std::cout << "PASS: isolated N16R8 prototype GPIO18/11/17 + ARGB7 GPIO8, DC guard\n";
}
