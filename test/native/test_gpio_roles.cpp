#include <cassert>
#include <iostream>
#include "Arduino.h"
#include "PinMapSettings.h"
#include "FanController.h"
#include "ArgbController.h"
#include "CoolingController.h"
#include "PcPowerController.h"
#include "HardwareTemperature.h"

int main() {
    auto& map = pinmap::settings();
    assert(map.begin());
    const uint8_t pwr = map.applied().pwm[7], sense = map.applied().tach[7];
    const uint8_t sensor = map.applied().argb[5];
    assert(map.start(1));
    assert(map.set(0, 7, 0, 1));
    assert(map.set(1, 7, 0, 1));
    assert(map.set(2, 5, 0, 1));
    assert(map.setPcPins(pwr, sense, 1));
    assert(map.commit(1));
    assert(pinmap::fanMask() == 255 && pinmap::argbMask() == 255);
    assert(!map.auxPinFree(sensor)); // old map remains active until reboot
    assert(map.begin());
    assert(pinmap::fanMask() == 127 && pinmap::argbMask() == 223);
    FanController fans;
    ArgbController leds;
    CoolingController cooling(fans);
    assert(fans.begin());
    assert(leds.begin());
    assert(cooling.begin());
    assert(mock::pin[7] == 0 && mock::handlers[sense] == nullptr);
    assert(!fans.setPercent(7,100));
    assert(fans.getPercent(5) == 100);
    assert(leds.pixelCount(5) == 0);
    assert(leds.pixelCount(7) != 0);
    assert(!leds.setSolid(5,1,2,3));
    PcPowerController pc;
    assert(pc.begin(map.applied().pcPower,map.applied().pcSense));
    assert(mock::digitalLevels[pwr] == HIGH);
    HardwareTemperature hw;
    assert(hw.begin());
    assert(hw.dsPinAvailable(sensor));
    assert(hw.ntcPinAvailable(sensor));
    assert(!hw.dsPinAvailable(pwr));
    assert(!hw.ntcPinAvailable(sense));
    assert(hw.setDsPin(sensor));
    assert(!hw.ntcPinAvailable(sensor));
    assert(map.start(2));
    assert(map.set(2,5,sensor,2));
    assert(!map.commit(2)); // sensor reservation survives map edit
    map.cancel();
    std::cout << "PASS: released GPIO are not initialized by FAN or ARGB; auxiliary roles are exclusive\n";
}
