#include <Arduino.h>
#include <cassert>
#include <cstdio>
#include <arpa/inet.h>
#include <unistd.h>
#include "ArgbController.h"
#include "C6LanService.h"
#include "C6DirectRgb.h"
#include "seed_light_c6_pins.h"

int main() {
#ifdef FANARGB_TEST_C6_RGB_SOCKET
    seedLightC6Pins("18 19 -1 -1 -1 -1 -1 -1");
#else
    seedLightC6Pins("18 -1 -1 -1 -1 -1 -1 -1");
#endif
    ArgbController leds;
    assert(leds.begin());
    const auto ip = inet_addr("127.0.0.1"), mask = inet_addr("255.255.255.0");
    auto poll = [&] {
#ifdef FANARGB_TEST_C6_RGB_SOCKET
        lightrgb::poll(leds, millis(), ip, mask);
#endif
        lightlan::poll(leds, "aabbccddeeff", millis(), ip, mask);
        leds.update(millis());
    };
    poll();
    puts("ready");
    fflush(stdout);
    for (;;) { poll(); usleep(1000); ++mock::currentMs; }
}
