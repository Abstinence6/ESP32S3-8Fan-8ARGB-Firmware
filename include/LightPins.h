#pragma once
#include <stdint.h>
#include "BoardConfig.h"

#if defined(FANARGB_LIGHT_C3) == defined(FANARGB_LIGHT_C6)
#error "Select exactly one Light MCU target"
#endif
#if defined(ARDUINO_ARCH_ESP32) && \
    ((defined(FANARGB_LIGHT_C3) && !defined(CONFIG_IDF_TARGET_ESP32C3)) || \
     (defined(FANARGB_LIGHT_C6) && !defined(CONFIG_IDF_TARGET_ESP32C6)))
#error "Light firmware does not match the configured ESP32 chip"
#endif

// Immutable image map (the legacy physical map on C3). C6 runtime pin
// configuration never uses this image tag as a pin map.
#ifndef LIGHT_ARGB_GPIOS
#define LIGHT_ARGB_GPIOS -1,-1,-1,-1,-1,-1,-1,-1
#endif
#if defined(FANARGB_LIGHT_C6) && defined(LIGHT_DS18_GPIO)
#error "ESP32-C6 Light does not support OneWire"
#endif
#if defined(FANARGB_LIGHT_C3) && !defined(LIGHT_DS18_GPIO)
#define LIGHT_DS18_GPIO -1
#endif

namespace lightpins {
constexpr int kArgbPins[] = {LIGHT_ARGB_GPIOS};
#ifdef FANARGB_LIGHT_C3
constexpr int kDsPin = LIGHT_DS18_GPIO;
#endif
constexpr unsigned kArgbPinCount = sizeof(kArgbPins) / sizeof(kArgbPins[0]);
static_assert(kArgbPinCount == board::kChannelCount,
              "LIGHT_ARGB_GPIOS requires exactly eight channel entries (-1 disables a channel)");

constexpr bool allowed(int pin) {
#ifdef FANARGB_LIGHT_C6
    // Generic C6 DevKit header layouts: reserve USB 12/13, UART0 16/17,
    // straps 4/5/8/9/15, pad JTAG 4-7, flash 24-30 and package-specific 10/11/14.
    // Waveshare C6 Zero (both transports) exposes GPIO14 on its top-side
    // header; the board-specific status-LED build flag identifies this board.
#if FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
    if (pin == 14) return true;
#endif
    return pin == -1 || (pin >= 0 && pin <= 3) || (pin >= 18 && pin <= 23);
#else
    // Legacy C3 DevKitM-1 allowlist, not a board assignment.
    return pin == -1 || pin == 0 || pin == 1 || (pin >= 3 && pin <= 7) || pin == 10;
#endif
}
constexpr bool unique(int pin, unsigned before) {
    return pin == -1 || before == 0 ||
        (pin != kArgbPins[before - 1] && unique(pin, before - 1));
}
constexpr bool validArgb(unsigned ch = 0) {
    return ch == kArgbPinCount || (allowed(kArgbPins[ch]) &&
#ifdef FANARGB_LIGHT_C3
        (kArgbPins[ch] == -1 || kArgbPins[ch] != kDsPin) &&
#endif
        unique(kArgbPins[ch], ch) && validArgb(ch + 1));
}
#ifdef FANARGB_LIGHT_C3
static_assert(allowed(kDsPin), "Invalid or reserved Light DS18B20 GPIO");
static_assert(validArgb(), "Invalid, reserved, or duplicate Light ARGB/DS18B20 GPIO");
#else
static_assert(validArgb(), "Invalid, reserved, or duplicate Light ARGB GPIO");
#endif
#ifdef FANARGB_LIGHT_C6
bool argbEnabled(uint8_t ch);
uint8_t argbPin(uint8_t ch);
#else
inline bool argbEnabled(uint8_t ch) { return ch < kArgbPinCount && kArgbPins[ch] != -1; }
inline uint8_t argbPin(uint8_t ch) { return static_cast<uint8_t>(kArgbPins[ch]); }
#endif
} // namespace lightpins
