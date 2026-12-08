#include <cassert>
#include <string>
#include "Arduino.h"
#include "ArgbController.h"
#include "Preferences.h"
#include "seed_light_c6_pins.h"
#ifdef FANARGB_TEST_C6_RGB_SOCKET
#include <arpa/inet.h>
#include <unistd.h>
#include "C6DirectRgb.h"
#include "C6Network.h"

// Replace only the station integration; use real direct RGB sockets and leases.
namespace lightnet {
void begin() {}
bool console(const char*, char*&, Stream&) { return false; }
void suspend(ArgbController& leds) { lightrgb::stop(leds); }
bool ownsDirectRgb(uint8_t ch) { return lightrgb::owns(ch); }
void usbFrameAccepted(uint8_t ch) { lightrgb::takeUsb(ch); }
void poll(ArgbController& leds) {
    lightrgb::poll(leds, millis(), inet_addr("127.0.0.1"), inet_addr("255.255.255.0"));
}
}
#endif

void setup();
void loop();

static std::string send(const std::string& cmd) {
    Serial.out.clear();
    Serial.send(cmd + "\n");
    loop();
    return Serial.out;
}
static void contains(const std::string& s, const std::string& field) {
    if (s.find(field) == std::string::npos) {
        fprintf(stderr, "missing [%s] in [%s]\n", field.c_str(), s.c_str());
        std::abort();
    }
}

static void renderFrame() {
    for (unsigned i = 0; i < 8; ++i) {
        mock::currentMs += 6;
        loop();
    }
}

#ifdef FANARGB_TEST_C6_RGB_SOCKET
static void checkSharedSession() {
    sockaddr_in local{}, target{};
    local.sin_family = target.sin_family = AF_INET;
    local.sin_addr.s_addr = inet_addr("127.0.0.2");
    target.sin_addr.s_addr = inet_addr("127.0.0.1");
    target.sin_port = htons(FANARGB_TEST_C6_DDP_PORT);
    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    assert(fd >= 0 && bind(fd, reinterpret_cast<sockaddr*>(&local), sizeof(local)) == 0);
    const auto sendDdp = [&](uint8_t ch, uint8_t sequence) {
        const uint8_t frame[] = {0x41, sequence, 1, ch, 0, 0, 0, 0, 0, 3, 33, 66, 99};
        assert(sendto(fd, frame, sizeof(frame), 0, reinterpret_cast<sockaddr*>(&target), sizeof(target)) == sizeof(frame));
    };
    assert(lightrgb::listening());
    sendDdp(2, 1);
    sendDdp(3, 1);
    renderFrame();
    assert(lightrgb::owns(1) && lightrgb::owns(2));
    assert(send("PING") == "PONG 5\n");
    renderFrame();
    assert(lightrgb::owns(1) && lightrgb::owns(2));
    assert(Adafruit_NeoPixel::shown(19)[0] == 0x214263);
    assert(Adafruit_NeoPixel::shown(20)[0] == 0x214263);

    // One USB pixel, CRC-16/CCITT over channel, length and RGB.
    std::string usb = {char(0xA5), char(0x5A), 2, 1, 0, 12, 34, 56};
    uint16_t crc = 0xffff;
    for (size_t i = 2; i < usb.size(); ++i) {
        crc ^= uint16_t(uint8_t(usb[i])) << 8;
        for (unsigned b = 0; b < 8; ++b) crc = (crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0);
    }
    usb += char(crc);
    usb += char(crc >> 8);
    Serial.send(usb);
    sendDdp(2, 2);
    renderFrame();
    assert(!lightrgb::owns(1) && lightrgb::owns(2));
    assert(Adafruit_NeoPixel::shown(19)[0] == 0x0c2238);
#if ARDUINO_USB_CDC_ON_BOOT
    Serial.simulateBusReset();
#else
    assert(send("PING") == "PONG 5\n");
#endif
    renderFrame();
    assert(Adafruit_NeoPixel::shown(19)[0] == 0);
    assert(lightrgb::owns(2) && Adafruit_NeoPixel::shown(20)[0] == 0x214263);
    close(fd);
}
#endif

int main() {
    seedLightC6Pins("-1 19 20 -1 -1 -1 -1 -1");
    setup();
    contains(send("VERSION?"), " FXSAVE=1 RGBBUDGET=1 RFX=1 AUDIO=1");
    assert(send("RVAL 1 500") == "ERR input session\n");
    assert(send("AUDIO 1 2 3 4") == "ERR input session\n");
    assert(send("PING") == "PONG 5\n");
    assert(send("RGBBUDGET 99") == "ERR arguments\n");
    assert(send("RGBBUDGET 100") == "OK BUDGET_SAVED\n");
    assert(send("BRIGHT 2 255") == "OK\n");
    assert(send("LED 2 255 255 255") == "OK\n");
    renderFrame();
    const auto& pixels = Adafruit_NeoPixel::shown(19);
    assert(pixels.size() == 30 && pixels[0] > 0 && pixels[0] <= 0x060606U);
    Preferences::failNextWrite();
    assert(send("RGBBUDGET 444") == "ERR arguments\n");
    contains(send("ARGBSTATUS"), "LIMIT_MA=100 ");
    assert(send("RGBBUDGET 444") == "OK BUDGET_SAVED\n");
    contains(send("ARGBSTATUS"), "LIMIT_MA=444 ");
    assert(send("FX SET 2 2 10 20 30 0 0 0 3 128 0") == "OK FX\n");
    assert(send("FX SET 3 3 40 50 60 0 0 0 4 64 1") == "OK FX\n");
    Preferences::failNextWrite();
    assert(send("FX SAVE 2 1") == "ERR FX NVS\n");
    contains(send("FX? 2"), "BOOT=0 ACTIVE=1 GROUP=0 SAVED=0");
    assert(send("FX SAVE 2 1") == "OK FX_SAVED\n");
    contains(send("FX? 2"), "BOOT=1 ACTIVE=1 GROUP=0 SAVED=1");
    contains(send("FX? 3"), "BOOT=0 ACTIVE=1 GROUP=0 SAVED=0");
    {
        ArgbController boot;
        assert(boot.begin());
        assert(boot.powerBudget() == 444);
        assert(boot.effect(1).primary[0] == 10 && boot.effectBoot(1));
        assert(boot.getMode(1) == ArgbController::Mode::Effect);
        assert(boot.effect(2).primary[0] == argbeffects::defaults().primary[0]);
        assert(boot.getMode(2) == ArgbController::Mode::Off);
    }
    assert(send("RFX SET 2 9 0 1 0 1000 2 0 100 255 255 0 0 3 64 0") == "ERR RFX invalid\n");
    assert(send("RFX SET 2 25 0 1 0 10000000 2 0 100 255 255 0 0 3 64 0") == "OK RFX\n");
    contains(send("RFX? 2"), "ACTIVE=1 FRESH=0 VALUE=0 SAVED=0");
    assert(send("RVAL 9 900") == "ERR arguments\n");
    assert(send("RVAL 1 10000001") == "ERR arguments\n");
    assert(send("RVAL 1 900") == "OK RVAL\n");
    contains(send("RFX? 2"), "ACTIVE=1 FRESH=1 VALUE=900");
    assert(send("PING") == "PONG 5\n");
    contains(send("RFX? 2"), "ACTIVE=1 FRESH=0 VALUE=0");
    assert(send("RVAL 1 900") == "OK RVAL\n");
    renderFrame();
    assert((Adafruit_NeoPixel::shown(19)[0] & 0xFFU) > 0); // Live scene is blue at the low end.
    mock::currentMs += 7001;
    contains(send("RFX? 2"), "ACTIVE=1 FRESH=0 VALUE=0");
    renderFrame();
    const auto amber = Adafruit_NeoPixel::shown(19)[0];
    assert((amber >> 16U) > ((amber >> 8U) & 0xFFU) && (amber & 0xFFFFU) > 0 && !(amber & 0xFFU));
    assert(send("RFX SAVE 2 1") == "OK RFX_SAVED\n");
    contains(send("RFX? 2"), "BOOT=1 ACTIVE=1 FRESH=0 VALUE=0 SAVED=1");
    assert(send("AUDIOCFG SET 2 3 150 90 255 0 0 0 0 255") == "OK AUDIOCFG\n");
    contains(send("AUDIOCFG? 2"), "R1=255,0,0 R2=0,0,255");
    assert(send("AUDIO 256 50 0 80") == "ERR arguments\n");
    assert(send("AUDIO 255 50 0 80") == "OK AUDIO\n");
    contains(send("AUDIOCFG? 2"), "ACTIVE=1 FRESH=1 SAVED=0");
    mock::currentMs += 1201;
    contains(send("AUDIOCFG? 2"), "ACTIVE=1 FRESH=0 SAVED=0");
    renderFrame();
    for (auto pixel : Adafruit_NeoPixel::shown(19)) assert(pixel == 0);
    assert(send("AUDIO 255 50 0 80") == "OK AUDIO\n");
    assert(send("PING") == "PONG 5\n");
    contains(send("AUDIOCFG? 2"), "ACTIVE=1 FRESH=0 SAVED=0");
#if ARDUINO_USB_CDC_ON_BOOT
    Serial.simulateBusReset();
    loop();
    assert(send("AUDIO 1 2 3 4") == "ERR input session\n");
#endif
    assert(send("AUDIOCFG SAVE 2 1") == "OK AUDIOCFG_SAVED\n");
    {
        ArgbController boot;
        assert(boot.begin());
        assert(boot.reactiveBoot(1) && boot.reactive(1).source == 25);
        assert(boot.audioBoot(1) && boot.audio(1).gain == 150);
        assert(boot.getMode(1) == ArgbController::Mode::Audio);
        assert(!boot.audioFresh(millis()));
    }
    // The last applied scene is independent of the manual SAVE and BOOT flags.
    assert(send("FX SET 3 4 1 2 3 4 5 6 7 99 0") == "OK FX\n");
    mock::currentMs += 600;
    loop();
    {
        ArgbController boot;
        const auto writes = Preferences::writeCount();
        assert(boot.begin());
        assert(boot.getMode(2) == ArgbController::Mode::Effect);
        assert(boot.effect(2).pattern == 4 && boot.effect(2).primary[0] == 1);
        assert(boot.getBrightness(2) == 99 && !boot.effectBoot(2));
        assert(Preferences::writeCount() == writes);
        const uint8_t rgb[] = {1, 2, 3};
        assert(boot.setPixels(2, rgb, 1));
        boot.update(millis() + 4000);
        assert(Preferences::writeCount() == writes);
    }
    assert(send("OFF 3") == "OK\n");
    mock::currentMs += 600;
    loop();
    {
        ArgbController boot;
        assert(boot.begin());
        assert(boot.getMode(2) == ArgbController::Mode::Off);
    }
    assert(send("FAN 2 1") == "ERR unknown Light command\n");
    assert(send("PUMP 1 255") == "ERR unknown Light command\n");
    assert(mock::gpioEvents.empty() && mock::pwmSetupCalls == 0);
#ifdef FANARGB_TEST_C6_RGB_SOCKET
    checkSharedSession();
#endif
}
