#include <cassert>
#include <iostream>
#include "Arduino.h"
#include "ArgbController.h"

int main() {
    ArgbController rgb;
    assert(rgb.begin());
    assert(rgb.setSolid(0, 0, 20, 160));
    rgb.update(700);
    const uint32_t normal = rgb.estimatedFullCurrent();
    rgb.setSafetyWarning(0, 2);
    rgb.update(1000);  // visible red phase
    assert(rgb.safetyWarning(0) == 2);
    assert(rgb.estimatedFullCurrent() > normal);
    rgb.update(1500);  // invisible phase
    assert(rgb.estimatedFullCurrent() == normal);
    rgb.setSafetyWarning(0, 1);
    rgb.update(2000);
    assert(rgb.estimatedFullCurrent() > normal);
    rgb.setSafetyWarning(0, 0);
    assert(rgb.estimatedFullCurrent() == normal);
    assert(rgb.getMode(0) == ArgbController::Mode::Solid);

    assert(rgb.setOff(1));
    rgb.setSafetyWarning(1, 3);
    rgb.update(2000);
    assert(rgb.estimatedFullCurrent() > normal);
    const uint8_t one[3] = {255, 255, 255};
    assert(rgb.setPixels(1, one, 1)); // OpenRGB cannot hide a safety warning
    assert(rgb.safetyWarning(1) == 3);
    assert(rgb.estimatedLimitedCurrent() <= rgb.powerBudget());
    rgb.setSafetyWarning(1, 0);
    rgb.update(2600);
    ArgbController id;
    assert(id.begin());
    assert(id.setSolid(2, 0, 40, 100));
    const uint32_t original = id.estimatedFullCurrent();
    assert(!id.identify(board::kChannelCount, 3000));
    assert(id.identify(2, 3000));
    const uint32_t lit = id.estimatedFullCurrent();
    assert(lit > original);
    assert(id.getMode(2) == ArgbController::Mode::Solid);
    id.update(3250);
    assert(id.estimatedFullCurrent() < lit);
    id.update(3500);
    assert(id.estimatedFullCurrent() == lit);
    id.update(3750);
    assert(id.estimatedFullCurrent() < lit);
    id.update(4000);
    assert(id.estimatedFullCurrent() == lit);
    id.update(4250);
    assert(id.estimatedFullCurrent() < lit);
    id.update(4500);
    assert(id.estimatedFullCurrent() == original);
    assert(id.getMode(2) == ArgbController::Mode::Solid);
    assert(id.estimatedLimitedCurrent() <= id.powerBudget());
    // Verify the actual transmitted physical pixel, including reversed strips.
    uint32_t now=5000;
    for (bool reverse : {false,true}) {
        assert(id.configureStrip(2,16,reverse));
        assert(id.setSolid(2,0,40,100));
        const auto writes=Preferences::writeCount();
        const auto before=id.estimatedFullCurrent();
        assert(id.setFirstPixelCalibration(2,true,now));
        for(uint32_t t=now;t<=now+48;t+=6)id.update(t);
        const auto& litPixels=Adafruit_NeoPixel::shown(board::kArgbDataPins[2]);
        assert(litPixels.size()==16);
        assert(litPixels[0]==0x404040);
        for(size_t i=1;i<litPixels.size();++i)assert(litPixels[i]==0);
        assert(id.getMode(2)==ArgbController::Mode::Solid);
        assert(id.setFirstPixelCalibration(1,false,now+100));
        assert(id.setFirstPixelCalibration(2,false,now+100));
        for(uint32_t t=now+100;t<=now+148;t+=6)id.update(t);
        assert(id.estimatedFullCurrent()==before);
        assert(Preferences::writeCount()==writes);
        now+=200;
    }
    const auto before=id.estimatedFullCurrent();
    assert(id.setFirstPixelCalibration(2,true,6000));
    id.update(66000);
    assert(id.getMode(2)==ArgbController::Mode::Solid);
    assert(id.estimatedFullCurrent()==before);
    assert(id.estimatedLimitedCurrent()<=id.powerBudget());
    id.setLightingEnabled(false);
    assert(!id.setFirstPixelCalibration(2,true,66001));
    std::cout << "PASS: priority safety and temporary identify/calibration preserve scenes and current budget\n";
}
