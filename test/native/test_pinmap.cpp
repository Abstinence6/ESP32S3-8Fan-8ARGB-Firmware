#include <cassert>
#include <cstring>
#include <iostream>
#include "Arduino.h"
#include "Preferences.h"
#include "PinMapSettings.h"

int main() {
    pinmap::Settings cfg;
    assert(cfg.begin());
    assert(pinmap::validate(cfg.saved()));
    assert(cfg.applied().pwm[0] == board::kFanPwmPins[0]);
    assert(cfg.applied().argb[6] == board::kArgbDataPins[6]);
    // ESP32-S3 GPIO22-25 do not exist; flash, USB, strapping and
    // octal-PSRAM/flash pins are excluded from NEW assignments.
    assert(!pinmap::allowed(22, 0));
    assert(!pinmap::allowed(28, 0));
    assert(!pinmap::allowed(20, 0));
    assert(!pinmap::allowed(0, 0));
    assert(!pinmap::allowed(35, 0));
    assert(!pinmap::allowed(46, 0));
    assert(pinmap::allowed(board::kFanPwmPins[1], 1));

    assert(cfg.start(100));
    assert(!cfg.start(100));
    assert(cfg.set(0, 0, cfg.saved().tach[0], 100)); // duplicate GPIO
    assert(!cfg.commit(100)); // staged invalid config cannot alter flash
    assert(!cfg.rebootNeeded());
    cfg.cancel();

    // Move FAN1 PWM to a verified free pin, keeping the current wiring
    // untouched until next reboot.
    assert(cfg.start(200));
    assert(cfg.set(0, 0, 18, 200));
    assert(pinmap::validate(cfg.applied()));
    Preferences::failNextWrite();
    assert(!cfg.commit(200));
    assert(cfg.saved().pwm[0] == board::kFanPwmPins[0]);
    assert(cfg.commit(200));
    assert(cfg.saved().pwm[0] == 18);
    assert(cfg.applied().pwm[0] == board::kFanPwmPins[0]);
    assert(cfg.rebootNeeded());

    pinmap::Settings rebooted;
    assert(rebooted.begin());
    assert(rebooted.applied().pwm[0] == 18);
    assert(!rebooted.rebootNeeded());
    assert(rebooted.factory(300));
    assert(rebooted.saved().pwm[0] == board::kFanPwmPins[0]);
    assert(rebooted.applied().pwm[0] == 18);
    assert(rebooted.rebootNeeded());
    pinmap::Settings restored;
    assert(restored.begin());
    assert(restored.applied().pwm[0] == board::kFanPwmPins[0]);

    // Release FAN8 as a pair; leave its ARGB independent. A PC mapping
    // cannot claim an active fan/ARGB pin or an active sensor.
    assert(restored.start(400));
    assert(restored.set(0, 7, 0, 400));
    assert(!restored.commit(400)); // half-disabled FAN
    assert(restored.set(1, 7, 0, 400));
    assert(restored.setPcPins(board::kFanPwmPins[7], board::kFanTachPins[7], 400));
    assert(restored.commit(400));
    assert(restored.applied().pcPower == 0);
    assert(restored.saved().argb[7] == board::kArgbDataPins[7]);
    pinmap::Settings reassigned;
    assert(reassigned.begin());
    assert(reassigned.applied().pwm[7] == 0 && reassigned.applied().tach[7] == 0);
    assert(!reassigned.auxPinFree(board::kFanPwmPins[7]));
    assert(reassigned.start(500));
    assert(reassigned.setPcPins(board::kArgbDataPins[7], board::kFanTachPins[7], 500));
    assert(!reassigned.commit(500)); // active ARGB
    assert(reassigned.setPcPins(0, board::kFanTachPins[7], 500));
    assert(!reassigned.commit(500));
    assert(reassigned.setPcPins(35, board::kFanTachPins[7], 500));
    assert(!reassigned.commit(500)); // flash/PSRAM
    reassigned.cancel();
    assert(reassigned.factory(600));
    // CRC/size failure is not allowed to select an unverified power GPIO.
    Preferences storage;
    assert(storage.begin("pinmap-v1", false));
    const uint8_t invalid[] = {1, 2, 3, 4};
    assert(storage.putBytes("pins", invalid, sizeof(invalid)) == sizeof(invalid));
    pinmap::Settings corrupted;
    assert(!corrupted.begin()); // Corrupt saved map halts normal boot.
    assert(pinmap::validate(corrupted.applied()));
    assert(corrupted.applied().pwm[0] == board::kFanPwmPins[0]);
    std::cout << "PASS: GPIO NVS validation, rollback and reboot-only apply\n";
}
