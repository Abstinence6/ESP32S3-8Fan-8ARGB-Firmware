// The PTY carries only serial wire bytes; stdout observes the LED hardware mock.
#include <cassert>
#include <chrono>
#include <cerrno>
#include <csignal>
#include <iomanip>
#include <iostream>
#include <poll.h>
#include <unistd.h>
#include "Arduino.h"
#include "Adafruit_NeoPixel.h"
#include "seed_light_c6_pins.h"

void setup();
void loop();

#if ARDUINO_USB_CDC_ON_BOOT
volatile std::sig_atomic_t busReset = 0;
#endif

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--finite-cdc") {
        // No host drain during one console poll: retain only the bytes accepted
        // by a finite CDC TX queue, then drain to the real PTY after loop().
        Serial.txCapacity = 256;
    }
    seedLightC6Pins("18 19 -1 -1 -1 -1 -1 -1");
#if ARDUINO_USB_CDC_ON_BOOT
    std::signal(SIGUSR1, [](int) { busReset = 1; });
#endif
    Adafruit_NeoPixel::observeShow([](uint16_t pin) {
        std::cout << pin << ' ' << std::hex << std::setfill('0');
        for (uint32_t pixel : Adafruit_NeoPixel::shown(pin)) std::cout << std::setw(6) << pixel;
        std::cout << std::dec << '\n' << std::flush;
    });
    setup();
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    for (;;) {
        pollfd input{STDIN_FILENO, POLLIN, 0};
        const int ready = poll(&input, 1, 2);
        if (ready < 0 && errno == EINTR) continue;
        assert(ready >= 0);
        if (ready) {
            char bytes[4096];
            const ssize_t size = read(input.fd, bytes, sizeof(bytes));
            if (size == 0 || (size < 0 && errno == EIO)) break;
            assert(size > 0);
            Serial.send(std::string(bytes, size));
        }
#if ARDUINO_USB_CDC_ON_BOOT
        if (busReset) {
            busReset = 0;
            Serial.simulateBusReset();
        }
#endif
        mock::currentMs = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
        loop();
        if (!Serial.out.empty()) {
            assert(write(STDIN_FILENO, Serial.out.data(), Serial.out.size()) ==
                   static_cast<ssize_t>(Serial.out.size()));
            Serial.out.clear();
        }
    }
    assert(mock::gpioEvents.empty());
    assert(mock::pwmSetupCalls == 0);
    for (auto handler : mock::handlers) assert(handler == nullptr);
}
