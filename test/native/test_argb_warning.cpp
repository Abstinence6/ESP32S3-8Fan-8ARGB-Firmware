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
    std::cout << "PASS: priority safety and temporary identify preserve scenes and current budget\n";
}
