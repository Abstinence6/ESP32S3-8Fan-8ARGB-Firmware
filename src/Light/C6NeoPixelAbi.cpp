// NeoPixel 1.15.2 declares espShow with uint16_t/uint8_t in C++, but its
// ESP32 C implementation takes uint8_t/bool. Adapt explicitly so GCC LTO
// never optimizes across mismatched function types. Only the implementation
// in esp.c is renamed by scripts/c6_lto.py; the vendor sources stay intact.
#include <stdint.h>

extern "C" void fanargb_neopixel_esp_show(uint8_t pin, uint8_t* pixels,
                                        uint32_t numBytes, bool is800KHz);

extern "C" void espShow(uint16_t pin, uint8_t* pixels, uint32_t numBytes,
                        uint8_t type) {
    // Legal C6 GPIO numbers fit in uint8_t, and NeoPixel passes a bool here.
    fanargb_neopixel_esp_show(static_cast<uint8_t>(pin), pixels, numBytes, type != 0);
}
