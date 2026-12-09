// Real production console, real Adafruit C++ pixel packing and real esp.c.
// Only Arduino GPIO, FreeRTOS and the RMT driver boundary are stubbed.
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>
#include <Adafruit_NeoPixel.h>
#include "Arduino.h"
#include "seed_light_c6_pins.h"
#ifdef FANARGB_LIGHT_C6_STRIP_RMT
#include <driver/rmt_tx.h>
#endif

extern "C" void espInit();
void setup();
void loop();

namespace {
struct Symbol { uint32_t duration0:15, level0:1, duration1:15, level1:1; };
bool mutexHeld = false, failInit;
unsigned mutexCreated, allocAttempts, waits;
std::map<int, std::vector<uint8_t>> frames;
}

extern "C" void* xSemaphoreCreateMutex() { ++mutexCreated; return &mutexHeld; }
extern "C" int xSemaphoreTake(void* mutex, unsigned) {
    assert(mutex == &mutexHeld);
    if (mutexHeld) return 0;
    mutexHeld = true;
    return 1;
}
extern "C" void xSemaphoreGive(void* mutex) {
    assert(mutex == &mutexHeld && mutexHeld);
    mutexHeld = false;
}
extern "C" bool rmtInit(int, int mode, int blocks, uint32_t hz) {
    ++allocAttempts;
    assert(mode == 1 && blocks == 1 && hz == 10000000);
    if (failInit) { failInit = false; return false; }
    return true;
}
extern "C" bool rmtDeinit(int) { return true; }
extern "C" bool rmtWrite(int pin, Symbol* symbols, size_t count, uint32_t timeout) {
    assert(timeout == UINT32_MAX && count && count % 24 == 0);
    auto& bytes = frames[pin];
    bytes.assign(count / 8, 0);
    for (size_t i = 0; i < count; ++i) {
        const auto s = symbols[i];
        assert(s.level0 && !s.level1 && s.duration0 + s.duration1 == 12);
        assert(s.duration0 == 4 || s.duration0 == 8);
        bytes[i / 8] = (bytes[i / 8] << 1) | (s.duration0 == 8);
    }
    ++waits;
    return true;
}

static std::string request(const std::string& line) {
    Serial.out.clear();
    Serial.send(line + '\n');
    mock::currentMs += 40;
    loop();
    return Serial.out;
}

[[noreturn]] static void finishScenario() {
    // The real Arduino loop never returns into C++ static destruction. This
    // bounded harness must not destroy its GPIO log before the production
    // static NeoPixel objects call pinMode() from their destructors; LTO may
    // reorder those unrelated translation units. Scenario assertions run
    // first, including the deliberately failing legacy control.
    std::fflush(nullptr);
    std::_Exit(EXIT_SUCCESS);
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "abi") {
        // Generic C6 uses the real vendor TX path. Check valid GPIO values,
        // GRB packing and the 800 kHz bool across the typed C/C++ boundary.
        const std::vector<uint8_t> expected = {128, 255, 42, 2, 1, 3};
        for (int pin : {0, 1, 2, 3, 19, 20, 21, 22}) {
            Adafruit_NeoPixel strip(2, pin, NEO_GRB + NEO_KHZ800);
            strip.begin();
            strip.setPixelColor(0, 255, 128, 42);
            strip.setPixelColor(1, 1, 2, 3);
            strip.show();
            assert(frames[pin] == expected);
        }
        assert(mutexCreated == 1 && allocAttempts == 8 && waits == 8 && !mutexHeld);
        fprintf(stderr, "generic C6 vendor TX: 8 GPIO values, exact GRB bytes and 800 kHz symbols\n");
        finishScenario();
    }
#ifndef FANARGB_LIGHT_C6_DEFAULT_MAP
    // UART must stay unassigned on fresh NVS. Seed only this process's fixture.
    seedLightC6Pins("0 1 2 3 19 20 21 22");
#endif
#ifdef FANARGB_LIGHT_C6_STRIP_RMT
    if (argc == 2) status_mock::stripInitFailures = 1;
#else
    // Independent control: explicit init exposes the separate allocation-error leak.
    if (argc == 2) { espInit(); failInit = true; }
#endif
    setup();
    assert(request("LEDS") == "LEDCOUNTS 30 30 30 30 30 30 30 30\n");
    assert(request("BRIGHT 1 255") == "OK\n");
    assert(request("LED 1 255 128 42") == "OK\n");
    const auto budget = request("ARGBSTATUS");
    fprintf(stderr, "%s", budget.c_str());
    assert(budget == "ARGBSTATUS LIMIT_MA=2000 REQUESTED_MA=1230 LIMITED_MA=1240\n");
    fprintf(stderr, "mutex init=%u, allocations=%u, writes=%u, mutex held=%u; LED command ACKed\n",
            mutexCreated, allocAttempts, waits, mutexHeld);
    std::vector<uint8_t> expected;
    for (int i = 0; i < 30; ++i) expected.insert(expected.end(), {128, 255, 42});
#ifdef FANARGB_LIGHT_C6_STRIP_RMT
    for (int i = 0; i < 8; ++i) { mock::currentMs += 40; loop(); }
    assert(status_mock::stripFrames[0] == expected);
    for (int pin : {1, 2, 3, 19, 20, 21, 22}) {
        assert(status_mock::stripFrames[pin] == std::vector<uint8_t>(90, 0));
    }
    assert(!status_mock::allocated && !status_mock::encoderAllocated);
    assert(request("STATUSLED?").find("STATUS_LED GPIO=8 TX=OK ") == 0);
    assert(!waits && !allocAttempts && !mutexCreated);
    fprintf(stderr, "direct RMT GPIO0 sent %zu real GRB bytes; first pixel %02x %02x %02x; %u strip transactions\n",
            expected.size(), expected[0], expected[1], expected[2], status_mock::stripAttempts);
#else
    assert(frames.count(0) && "ACKed production LED command never reached the TX driver");
    assert(frames[0] == expected);
#endif
    finishScenario();
}
