#pragma once
#include <stdint.h>
#include <cmath>

// One NTC in the lower leg of a regulated-voltage divider.
// All parameters are integers so the NVS representation is stable.
struct NtcConfig {
    uint32_t pin = 0; // disabled
    uint32_t r25 = 10000;
    uint32_t beta = 3950;
    uint32_t pull = 10000;
    uint32_t supplyMv = 3300;

    bool valid() const {
        return pin <= 18 && pin != 3 &&
               r25 >= 100 && r25 <= 1000000 &&
               beta >= 1000 && beta <= 10000 &&
               pull >= 100 && pull <= 1000000 &&
               supplyMv >= 1800 && supplyMv <= 3300;
    }

    bool temperature(uint32_t mv, uint16_t& deciC) const {
        // Reject open/short, ADC failure, and values outside the calibrated
        // ESP32-S3 range. Never substitute a fictitious cold reading.
        if (!valid() || mv < 70 || mv > 2900 || mv + 70 >= supplyMv)
            return false;
        const double resistance = static_cast<double>(pull) * mv / (supplyMv - mv);
        const double kelvin = 1.0 / (1.0 / 298.15 + std::log(resistance / r25) / beta);
        const double celsius = kelvin - 273.15;
        if (!std::isfinite(celsius) || celsius < 0.0 || celsius > 125.0)
            return false;
        deciC = static_cast<uint16_t>(celsius * 10.0 + 0.5);
        return true;
    }
};
