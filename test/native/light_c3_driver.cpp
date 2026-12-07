#include <cassert>
#include <iostream>
#include <set>
#include "Arduino.h"
#include "Adafruit_NeoPixel.h"
#include "DallasTemperature.h"
#if defined(FANARGB_LIGHT_C6) && defined(LIGHT_FANARGB_TEST_PROVISIONED)
#include "seed_light_c6_pins.h"
#endif

void setup();
void loop();

int main(int argc, char** argv) {
#if defined(FANARGB_LIGHT_C6) && defined(LIGHT_FANARGB_TEST_PROVISIONED)
    seedLightC6Pins("18 19 -1 -1 -1 -1 -1 -1");
#endif
    if (argc == 2 && std::string(argv[1]) == "--probe") {
        mock::ds18Devices = 1;
        mock::ds18Temperature = 23.6f;
    }
    std::set<uint16_t> shown;
    Adafruit_NeoPixel::observeShow([&](uint16_t pin) { shown.insert(pin); });
    setup();
    Serial.out.clear();
    for (std::string line; std::getline(std::cin, line);) {
        if (line == "@lost" || line == "@tick") {
            if (line == "@lost") mock::ds18Temperature = -127.0f;
            for (int step = 0; step < 2; ++step) {
                mock::currentMs += 1000;
                loop();
            }
            std::cout << "HARNESS_OK\n" << std::flush;
            continue;
        }
        Serial.send(line + '\n');
        mock::currentMs += 40;
        loop();
        std::cout << Serial.out << std::flush;
        Serial.out.clear();
    }
#ifdef LIGHT_FANARGB_TEST_PROVISIONED
#ifdef FANARGB_LIGHT_C6
    assert((shown == std::set<uint16_t>{18, 19}));
#else
    assert((shown == std::set<uint16_t>{3, 4}));
#endif
#else
    assert(shown.empty());
#endif
    assert(mock::gpioEvents.empty());
    assert(mock::pwmSetupCalls == 0);
    for (auto handler : mock::handlers) assert(handler == nullptr);
}
