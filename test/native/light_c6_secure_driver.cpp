#include <Arduino.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>
#include "ArgbController.h"
#include "PortableMetadata.h"
#include "C6LanAuth.h"
#include "C6LanService.h"
#include "C6Network.h"
#include "C6DirectRgb.h"
#include "C6LightingWire.h"
#include "seed_light_c6_pins.h"

static void keyCommand(const std::string& value) {
    std::string line = "LANAUTH " + value;
    char* args = nullptr; const char* command = strtok_r(line.data(), " ", &args);
    Serial.out.clear(); assert(lightlan::authConsole(command,args,Serial));
    assert(Serial.out.rfind("OK ",0) == 0); Serial.out.clear();
}
int main() {
    seedLightC6Pins("18 19 -1 -1 -1 -1 -1 -1");
    lightnet::begin();
    keyCommand("SET " + std::string(64,'1'));
    ArgbController leds; assert(leds.begin());
    PortableMetadata metadata; metadata.begin(); lightlan::setMetadata(&metadata);
    const auto ip = inet_addr("127.0.0.1"), mask = inet_addr("255.255.255.0");
    const auto tick = [&] {
        lightrgb::requireLease(leds,lightlan::authPaired());
        lightrgb::poll(leds,millis(),ip,mask);
        lightlan::poll(leds,"02a1b203dcfe",millis(),ip,mask);
        leds.update(millis());
    };
    fcntl(STDIN_FILENO,F_SETFL,O_NONBLOCK);
    tick(); puts("ready"); fflush(stdout);
    std::string pending;
    for (;;) {
        char c;
        while (read(STDIN_FILENO,&c,1) == 1) {
            if (c != '\n') { pending += c; continue; }
            if (pending == "ROTATE") keyCommand("SET " + std::string(64,'2'));
            else if (pending == "CLEAR") keyCommand("CLEAR");
            else if (pending == "USBINPUT") {
                assert(c6lighting::takeInputs(leds,false,millis()));
                leds.setReactiveInput(25,999,millis());
            } else if (pending == "USBPIXEL") {
                const uint8_t pixels[] = {1,2,3,4,5,6};
                assert(leds.setPixels(0,pixels,2)); lightrgb::takeUsb(0);
            } else if (pending == "ADVANCE") mock::currentMs += 3000;
            else assert(false);
            pending.clear(); tick(); puts("done"); fflush(stdout);
        }
        tick(); usleep(1000); ++mock::currentMs;
    }
}
