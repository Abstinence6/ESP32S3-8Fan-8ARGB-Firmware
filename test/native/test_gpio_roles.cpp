#include <cassert>
#include <iostream>
#include "Arduino.h"
#include "PinMapSettings.h"
#include "FanController.h"
#include "ArgbController.h"
#include "CoolingController.h"
#include "PcPowerController.h"
#include "HardwareTemperature.h"
#include "MqttBridge.h"

int main() {
    auto& map = pinmap::settings();
    assert(map.begin());
    for(uint8_t pin : {43,44}) {
        assert(pinmap::allowed(pin,0)==board::kNativeUsbUartPins);
        assert(pinmap::allowed(pin,8)==board::kNativeUsbUartPins);
        assert(pinmap::allowed(pin,16)==board::kNativeUsbUartPins);
        assert(pinmap::allowedPcPin(pin,true)==board::kNativeUsbUartPins);
    }
    assert(!pinmap::allowedPcPin(43,false));
    assert(pinmap::allowedPcPin(44,false)==board::kNativeUsbUartPins);
    if(board::kNativeUsbUartPins) {
        assert(map.start(1));
        assert(map.setPcPins(38,44,1));
        assert(map.commit(1));
        assert(!map.applied().pcPower);
        assert(map.begin());
        assert(pinmap::fanMask()==255&&pinmap::argbMask()==255);
        assert(map.applied().pcPower==38&&map.applied().pcSense==44);
        assert(map.start(1));
        assert(map.set(2,0,44,1));
        assert(!map.commit(1)); // PLED collision
        map.cancel();
        assert(map.factory(1));
        assert(map.begin());
        HardwareTemperature aux;
        assert(aux.begin());
        assert(aux.dsPinAvailable(43)&&aux.dsPinAvailable(44));
        assert(!aux.ntcPinAvailable(43)&&!aux.ntcPinAvailable(44));
        assert(aux.setDsPin(43));
        assert(map.start(1));
        assert(map.set(2,0,43,1));
        assert(!map.commit(1)); // sensor collision
        map.cancel();
        assert(aux.setDsPin(0));
    }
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
    CoolingController cooling(fans, Serial);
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
    mock::digitalLevels[sense] = LOW;
    const uint32_t now = millis();
    assert(pc.begin(map.applied().pcPower,map.applied().pcSense));
    assert(mock::digitalLevels[pwr] == HIGH);

    // Actual MQTT command routing on the reassigned PC pins, with no GUI.
    NetworkRgbBridge network(leds);
    MqttBridge mqtt(cooling, fans, leds, network, &pc);
    assert(mqtt.begin());
    const std::string topic = std::string(mqtt.baseTopic()) + "/pc/set";
    assert(!mqtt.applyCommand(topic.c_str(), "ON", now + 1999)); // not yet known off
    assert(!mqtt.applyCommand("esp32fan/other/pc/set", "ON", now + 2000));
    assert(mqtt.applyCommand(topic.c_str(), "ON", now + 2000));
    assert(pc.busy() && mock::digitalLevels[pwr] == LOW);
    assert(!mqtt.applyCommand(topic.c_str(), "ON", now + 2100));
    pc.update(now + 2300);
    assert(!pc.busy() && mock::digitalLevels[pwr] == HIGH);
    mock::digitalLevels[sense] = HIGH;
    pc.update(now + 2400);
    pc.update(now + 2500);
    assert(pc.state() == PcPowerController::State::On);
    assert(!mqtt.applyCommand(topic.c_str(), "ON", now + 3300));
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
