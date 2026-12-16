#include <cassert>
#include <cstdio>
#include <set>
#include <string>
#include "Arduino.h"
#include "Adafruit_NeoPixel.h"
#include "Preferences.h"
#include "PortableMetadata.h"
#include <nvs.h>
#if FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
#include "seed_light_c6_pins.h"
#include "../../src/Light/C6StatusLed.h"
#endif

void setup();
void loop();

static std::string request(const std::string& command) {
    Serial.out.clear();
    Serial.send(command + '\n');
    mock::currentMs += 40;
    loop();
    return Serial.out;
}

static std::string status(const std::string& state, bool pending, const std::string& configured,
                          const std::string& effective) {
    return "PINCFG STATE=" + state + " PENDING=" + (pending ? '1' : '0') +
#if FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
           " ALLOWED=0,1,2,3,14,18,19,20,21,22,23 CONFIGURED=" + configured +
#else
           " ALLOWED=0,1,2,3,18,19,20,21,22,23 CONFIGURED=" + configured +
#endif
           " EFFECTIVE=" + effective + '\n';
}

int main(int argc, char** argv) {
    constexpr const char* empty = "-1,-1,-1,-1,-1,-1,-1,-1";
    constexpr const char* mapped = "0,23,-1,-1,-1,-1,-1,-1";
    if (argc == 2 && std::string(argv[1]) == "console-sync") {
        setup();
        assert(request("CONSOLE_SYNC 0123456789abcdef") == "CONSOLE_SYNC 0123456789abcdef\n");
        assert(request("CONSOLE_SYNC 0123456789abcdeg") == "ERR arguments\n");
        assert(request("CONSOLE_SYNC 0123456789abcdef extra") == "ERR arguments\n");
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "gpio14") {
        setup();
        constexpr const char* roles = "PINCFG SETROLES 0 1 2 3 19 20 21 22 18 14";
#if FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
        assert(request("PINCFG ALL?").find(" ALLOWED=0,1,2,3,14,18,19,20,21,22,23 ") != std::string::npos);
        assert(request("PINCFG ALL?").find(" STATUS_ALLOWED=0,1,2,3,8,14,18,19,20,21,22,23") != std::string::npos);
        assert(request("PINCFG SETROLES 0 1 2 3 19 20 21 14 18 14") == "ERR PINCFG reserved or duplicate GPIO\n");
        assert(request(roles) == "OK PINCFG_SAVED\n");
        assert(request("PCSTATE POLARITY low") == "OK PCSTATE_SAVED\n");
        assert(request("PINCFG REBOOT") == "OK PINCFG_REBOOT\n");
        mock::currentMs += 350;
        loop();
        setup();
        assert(request("PINCFG FULL?").find("PC_CONFIGURED=18,14 PC_EFFECTIVE=18,14") != std::string::npos);
        assert(mock::pinModes[18] == INPUT && mock::pinModes[14] == INPUT_PULLUP);
        mock::digitalLevels[14] = LOW;
        request("PCSTATE?");
        mock::currentMs += 100;
        assert(request("PCSTATE?").find("POLARITY=low STATE=on") != std::string::npos);
        assert(request("PINCFG SETALL 0 1 2 3 19 20 21 22 18 14 14") == "ERR PINCFG reserved or duplicate GPIO\n");
#else
        assert(request("PINCFG?").find(" ALLOWED=0,1,2,3,18,19,20,21,22,23 ") != std::string::npos);
        assert(request(roles) == "ERR PINCFG reserved or duplicate GPIO\n");
#endif
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "pc-roles") {
        constexpr const char* legacy = "0,1,2,3,19,20,21,22";
        setup();
        const auto full = [](bool pending, const std::string& pins, const std::string& pc,
                             const std::string& active, const char* level) {
            auto reply = status("VALID", pending, pins, pins);
            reply.pop_back();
            return reply + " PC_CONFIGURED=" + pc + " PC_EFFECTIVE=" + active + " PWR_LED_LEVEL=" + level + '\n';
        };
        const std::string legacyArgs = "0 1 2 3 19 20 21 22";
        assert(request("PINCFG SET " + legacyArgs) == "OK PINCFG_SAVED\n");
        setup(); // Existing v1 blob migrates logically, without a write.
        const auto writes = Preferences::writeCount();
        assert(request("PINCFG FULL?") == full(false, legacy, "-1,-1", "-1,-1", "NA"));
        assert(Preferences::writeCount() == writes);
        mock::gpioEvents.clear();
        assert(request("PINCFG SETROLES " + legacyArgs + " 18 18") == "ERR PINCFG reserved or duplicate GPIO\n");
        assert(request("PINCFG SETROLES " + legacyArgs + " 18 8") == "ERR PINCFG reserved or duplicate GPIO\n");
        assert(request("PINCFG SETROLES -1 1 2 3 19 20 21 22 0 23") == "ERR PINCFG live GPIO conflict\n");
        assert(request("PINCFG SETROLES " + legacyArgs + " 18 23") == "OK PINCFG_SAVED\n");
        assert(request("PINCFG FULL?") == full(true, legacy, "18,23", "-1,-1", "NA"));
        assert(request("PINCFG?") == status("VALID", false, legacy, legacy));
        assert(mock::gpioEvents.empty());
        assert(request("PINCFG REBOOT") == "OK PINCFG_REBOOT\n");
        mock::currentMs += 350;
        loop();
        assert(ESP.restartCalls == 1);
        setup();
        assert(request("PINCFG FULL?") == full(false, legacy, "18,23", "18,23", "NA"));
        assert(request("PC STATUS") == "PC disabled BUSY=0 PWR_LED_LEVEL=NA\n");
        mock::digitalLevels[23] = 1;
        assert(request("PINCFG FULL?") == full(false, legacy, "18,23", "18,23", "NA"));
        mock::currentMs += 95;
        assert(request("PINCFG FULL?") == full(false, legacy, "18,23", "18,23", "1"));
        mock::digitalLevels[23] = 0;
        assert(request("PINCFG FULL?") == full(false, legacy, "18,23", "18,23", "NA"));
        mock::currentMs += 1900;
        assert(request("PC STATUS") == "PC disabled BUSY=0 PWR_LED_LEVEL=NA\n");
        mock::currentMs += 100;
        assert(request("PC STATUS") == "PC disabled BUSY=0 PWR_LED_LEVEL=0\n");
        mock::digitalLevels[23] = 1;
        assert(request("PC STATUS") == "PC disabled BUSY=0 PWR_LED_LEVEL=NA\n");
        mock::currentMs += 100;
        assert(request("PINCFG FULL?") == full(false, legacy, "18,23", "18,23", "1"));
        assert(mock::gpioEvents.size() == 2);
        for (const auto& event : mock::gpioEvents) {
            assert(event.kind == mock::GpioEvent::Mode);
            assert((event.pin == 18 && event.value == INPUT) ||
                   (event.pin == 23 && event.value == INPUT_PULLUP));
        }
        assert(request("PINCFG SET 18 1 2 3 19 20 21 22") == "ERR PINCFG reserved or duplicate GPIO\n");
        assert(request("PINCFG SETROLES 18 1 2 3 19 20 21 22 -1 23") == "ERR PINCFG live GPIO conflict\n");
        for (const auto* cmd : {"PC ON", "PC OFF", "PC FORCE", "PC ARM", "PC STATUS extra"})
            assert(request(cmd).find("ERR PC") == 0);
        assert(mock::gpioEvents.size() == 2);
        assert(request("PINCFG SET -1 1 2 3 19 20 21 22") == "OK PINCFG_SAVED\n");
        const auto preserved = request("PINCFG FULL?");
        assert(preserved.find(" PC_CONFIGURED=18,23 PC_EFFECTIVE=18,23 PWR_LED_LEVEL=1\n") != std::string::npos);
        return 0;
    }
    if (argc == 2 && std::string(argv[1]).find("roles-") == 0) {
        const std::string scenario = argv[1];
        struct { uint32_t format; int8_t pins[10]; uint8_t reserved[2]; uint32_t crc; } record{
            0x32475036, {0, 1, 2, 3, 19, 20, 21, 22, 18, 23}, {0, 0}, 0};
        if (scenario == "roles-duplicate") record.pins[8] = 0;
        if (scenario == "roles-reserved") record.pins[9] = 8;
        record.crc = PortableMetadata::crc32(reinterpret_cast<const uint8_t*>(&record), 16);
        if (scenario == "roles-crc") record.crc ^= 1;
        Preferences nvs;
        assert(nvs.begin("light-c6-pins", false));
        assert(nvs.putBytes("map", &record, sizeof(record)) == sizeof(record));
        const size_t writes = Preferences::writeCount();
        setup();
        const auto reply = request("PINCFG FULL?");
        assert(reply.find("PINCFG STATE=INVALID PENDING=0 ") == 0);
        assert(reply.find(" PC_CONFIGURED=-1,-1 PC_EFFECTIVE=-1,-1 PWR_LED_LEVEL=NA\n") != std::string::npos);
        assert(request("LEDS") == "LEDCOUNTS 0 0 0 0 0 0 0 0\n");
        assert(Preferences::writeCount() == writes);
        for (const auto& event : mock::gpioEvents) assert(event.pin != 18 && event.pin != 23);
        return 0;
    }
    std::set<uint16_t> shown;
#if FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
    status_mock::observeRmtWrite = [](int pin, const std::vector<uint8_t>& bytes) {
        Adafruit_NeoPixel strip;
        strip.setPin(pin);
        strip.updateLength(bytes.size() / 3);
        for (size_t i = 0; i < bytes.size(); i += 3) {
            const auto red = bytes[i + (pin == 8 ? 0 : 1)];
            const auto green = bytes[i + (pin == 8 ? 1 : 0)];
            strip.setPixelColor(i / 3, strip.Color(red, green, bytes[i + 2]));
        }
        strip.show();
    };
#ifdef FANARGB_LIGHT_C6_STRIP_RMT
    if (argc == 2 && std::string(argv[1]) == "strip-rmt") {
        using namespace status_mock;
        const auto tick = [](uint32_t ms) { mock::currentMs += ms; loop(); };
        const auto drain = [&] { for (unsigned i = 0; i < 8; ++i) tick(10); };
        const auto uniform = [](size_t count, uint8_t g, uint8_t r, uint8_t b) {
            std::vector<uint8_t> bytes;
            for (size_t i = 0; i < count; ++i) bytes.insert(bytes.end(), {g, r, b});
            return bytes;
        };
        const int pins[] = {0,1,2,3,19,20,21,22};
#ifndef FANARGB_LIGHT_C6_DEFAULT_MAP
        seedLightC6Pins("0 1 2 3 19 20 21 22");
#endif
        setup();
        for (int pin : pins) assert(stripFrames[pin] == uniform(30, 0, 0, 0));
        assert(!allocated && !encoderAllocated && stripAttempts == 8);
        assert(request("ALLLED 24 48 96") == "OK\n");
        drain();
        for (int pin : pins) assert(stripFrames[pin] == uniform(30, 12, 6, 24));
        assert(request("STRIP 1 170") == "OK STRIP_SAVED\n");
        assert(request("BRIGHT 1 255") == "OK\n");
        assert(request("BRIGHT 2 255") == "OK\n");
        drain();
        assert(stripFrames[0] == uniform(170, 0, 0, 0));

        assert(request("PING") == "PONG 5\n");
        std::string rgb = "\xa5\x5a\x01\xaa";
        rgb.push_back(0);
        std::vector<uint8_t> grb;
        for (unsigned i = 0; i < 170; ++i) {
            rgb += "\x80\x12\xf0"; grb.insert(grb.end(), {0x12, 0x80, 0xf0});
        }
        uint16_t crc = 0xffff;
        for (size_t i = 2; i < rgb.size(); ++i) {
            crc ^= static_cast<uint8_t>(rgb[i]) << 8;
            for (unsigned b = 0; b < 8; ++b) crc = (crc << 1) ^ (crc & 0x8000 ? 0x1021 : 0);
        }
        rgb.push_back(crc & 255); rgb.push_back(crc >> 8);
        assert(request("ALLOFF") == "OK\n");
        drain();
        // One max-length RGB packet spans the 512-byte console loop budget.
        // The unchanged 2 A limiter uses scale 80/255 with 380 idle pixels.
        Serial.send(rgb); tick(10);
        assert(stripFrames[0] == uniform(170, 0, 0, 0));
        drain();
        for (auto& byte : grb) byte = byte * 80U / 255U;
        if (stripFrames[0] != grb) fprintf(stderr, "binary GRB: actual %u,%u,%u, expected %u,%u,%u; %s\n",
            stripFrames[0][0], stripFrames[0][1], stripFrames[0][2], grb[0], grb[1], grb[2], Serial.out.c_str());
        assert(stripFrames[0] == grb);
        assert(request("ARGBSTATUS").find("ARGBSTATUS LIMIT_MA=2000 ") == 0);
        assert(request("OFF 1") == "OK\n");
        drain();

        stripInitFailures = stripWriteFailures = stripWaitFailures = 1;
        assert(request("LED 2 255 128 42") == "OK\n");
        assert(stripFrames[1] == uniform(30, 0, 0, 0));
        const auto retryAttempts = stripAttempts;
        tick(10);
        assert(stripAttempts == retryAttempts && !allocated);
        for (unsigned i = 0; i < 3; ++i) tick(300);
        assert(stripFrames[1] == uniform(30, 128, 255, 42));
        assert(!allocated && !encoderAllocated);
        assert(request("STATUSLED?").find("STATUS_LED GPIO=8 TX=OK ") == 0);

        stripFailRelease = true;
        assert(request("LED 3 255 0 0") == "OK\n");
        assert(allocated);
        const auto total = stripAttempts + attempts;
        assert(request("LED 4 0 255 0") == "OK\n");
        tick(6000);
        assert(stripAttempts + attempts == total && stripFrames[3] == uniform(30, 0, 0, 0));
        return 0;
    }
#endif
    if (argc == 2 && std::string(argv[1]) == "default-map") {
        constexpr const char* defaults = "0,1,2,3,19,20,21,22";
        Adafruit_NeoPixel::observeShow([&](uint16_t pin) { if (pin != 8) shown.insert(pin); });
        setup();
        const auto boot = request("PINCFG?");
        if (boot != status("VALID", false, defaults, defaults)) fprintf(stderr, "%s", boot.c_str());
        assert(boot == status("VALID", false, defaults, defaults));
        assert(request("PINCFG FULL?").find(" PC_CONFIGURED=-1,-1 PC_EFFECTIVE=-1,-1 PWR_LED_LEVEL=NA\n") != std::string::npos);
        assert(Preferences::writeCount() == 0);
        assert((shown == std::set<uint16_t>{0, 1, 2, 3, 19, 20, 21, 22}));
        assert(request("LEDS") == "LEDCOUNTS 30 30 30 30 30 30 30 30\n");
        assert(request("PINCFG REBOOT") == "ERR PINCFG no pending map\n");
        const auto ota = request("OTA?");
        assert(ota.find(" MAP_HEX=ffffffffffffffff ") != std::string::npos);
        assert(ota.find(" VERSION=" + std::to_string(FANARGB_LIGHT_OTA_VERSION) + " ") != std::string::npos);
        assert(request("PINCFG SET 0 23 -1 -1 -1 -1 -1 -1") == "OK PINCFG_SAVED\n");
        assert(request("PINCFG?") == status("VALID", true, mapped, defaults));
        assert(request("PINCFG REBOOT") == "OK PINCFG_REBOOT\n");
        mock::currentMs += 350;
        loop();
        assert(ESP.restartCalls == 1);
        shown.clear();
        setup();
        assert(request("PINCFG?") == status("VALID", false, mapped, mapped));
        assert((shown == std::set<uint16_t>{0, 23}));
        assert(request("OTA?") == ota);
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "status-argb-readback") {
#if ARDUINO_USB_CDC_ON_BOOT
        Serial.txCapacity = 256;
#endif
        setup();
        assert(request("PINCFG SET 0 1 2 3 18 19 20 21") == "OK PINCFG_SAVED\n");
        setup();
        std::string expected;
        for (unsigned ch = 1; ch <= 8; ++ch) {
            const std::string channel = std::to_string(ch);
            assert(request("STRIP " + channel + " 170") == "OK STRIP_SAVED\n");
            assert(request("BRIGHT " + channel + " 255") == "OK\n");
            assert(request("LED " + channel + " 255 128 42") == "OK\n");
            if (ch == 8) assert(request("OFF 8") == "OK\n");
            expected += "ARGBZONE CH=" + channel + (ch == 8 ? " MODE=0" : " MODE=1") +
                        " BRIGHT=255 LEDS=170 GROUP=0 RGB=255,128,42\r\n";
        }
        expected += "ARGBSTATE_END\r\n";
        const auto reply = request("ARGBSTATE?");
        if (reply != expected) fprintf(stderr, "ARGBSTATE: got %zu of %zu expected bytes (terminator=%s)\n",
                                       reply.size(), expected.size(),
                                       reply.find("ARGBSTATE_END") == std::string::npos ? "missing" : "present");
        assert(reply == expected);
        assert(request("STATUSLED?").find("STATUS_LED GPIO=8 TX=OK ") == 0);
#if ARDUINO_USB_CDC_ON_BOOT
        assert(expected.size() > 256 && Serial.txCapacity > expected.size());
        const std::string queued(Serial.txCapacity - expected.size() + 1, 'x');
        Serial.out = queued;
        Serial.send("ARGBSTATE?\n");
        loop();
        assert(Serial.out == queued);
        assert(request("ARGBSTATE?") == expected);
#endif
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "status-gpio") {
        setup();
        const auto before = request("PINCFG ALL?");
        assert(before.find("STATUS_CONFIGURED=8 STATUS_EFFECTIVE=8") != std::string::npos);
        assert(request("PINCFG SETALL 0 -1 -1 -1 -1 -1 -1 -1 -1 -1 0") == "ERR PINCFG reserved or duplicate GPIO\n");
        assert(request("PINCFG SETALL -1 -1 -1 -1 -1 -1 -1 -1 18 -1 18") == "ERR PINCFG reserved or duplicate GPIO\n");
        assert(request("PINCFG SETALL -1 -1 -1 -1 -1 -1 -1 -1 -1 -1 23") == "OK PINCFG_SAVED\n");
        assert(request("PINCFG ALL?").find("STATUS_CONFIGURED=23 STATUS_EFFECTIVE=8") != std::string::npos);
        setup();
        assert(request("PINCFG ALL?").find("STATUS_CONFIGURED=23 STATUS_EFFECTIVE=23") != std::string::npos);
        assert(request("STATUSLED?").find("STATUS_LED GPIO=23 TX=") == 0);
        assert(request("PINCFG SET 23 -1 -1 -1 -1 -1 -1 -1") == "ERR PINCFG reserved or duplicate GPIO\n");
        assert(request("PINCFG SETALL 23 -1 -1 -1 -1 -1 -1 -1 -1 -1 -1") == "ERR PINCFG live GPIO conflict\n");
        assert(request("PINCFG SETALL -1 -1 -1 -1 -1 -1 -1 -1 -1 -1 -1") == "OK PINCFG_SAVED\n");
        setup();
        assert(request("STATUSLED?").find("STATUS_LED GPIO=-1 TX=DISABLED") == 0);
        assert(request("PINCFG SET 23 -1 -1 -1 -1 -1 -1 -1") == "OK PINCFG_SAVED\n");
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "status-led") {
        unsigned statusFrames = 0;
        Adafruit_NeoPixel::observeShow([&](uint16_t pin) {
            if (pin == 8) ++statusFrames;
            else shown.insert(pin);
        });
        mock::currentMs = UINT32_MAX - 249;
#ifdef FANARGB_LIGHT_C6_DEFAULT_MAP
        // Exercise the status LED's behavior with all external outputs disabled.
        seedLightC6Pins("-1 -1 -1 -1 -1 -1 -1 -1");
#endif
        setup();
        assert(request("VERSION?").find(" STATUS_LED=1 ") != std::string::npos);
        assert(request("STATUSLED?") == "STATUS_LED GPIO=8 TX=WAIT ATTEMPTS=0 OK=0 FAIL=0 LAST_FAIL_STAGE=NONE LAST_FAIL_ERR=0\n");
        assert(statusFrames == 0);
        assert(request("LEDS") == "LEDCOUNTS 0 0 0 0 0 0 0 0\n");
        assert(request("PINCFG SET 8 -1 -1 -1 -1 -1 -1 -1") == "ERR PINCFG reserved or duplicate GPIO\n");
        assert(statusFrames == 1 && Adafruit_NeoPixel::shown(8) == std::vector<uint32_t>{0x002020});
        mock::currentMs = 399; // 649 ms after boot, including rollover.
        loop();
        assert(statusFrames == 1 && shown.empty());
        mock::currentMs = 400;
        loop();
        assert(statusFrames == 2 && Adafruit_NeoPixel::shown(8) == std::vector<uint32_t>{0x101010});
        assert(request("STATUSLED?") == "STATUS_LED GPIO=8 TX=OK ATTEMPTS=2 OK=2 FAIL=0 LAST_FAIL_STAGE=NONE LAST_FAIL_ERR=0\n");
        const auto ota = request("OTA?");
        assert(ota.find(" VERSION=" + std::to_string(FANARGB_LIGHT_OTA_VERSION) +
                        " WINDOW_MS=0 SECURE=1 BOARD=WAVESHARE_ESP32_C6_ZERO\n") != std::string::npos);
        assert(ota.find(" PUBLISHER=") == std::string::npos);
        mock::currentMs += 2000;
        loop();
        assert(statusFrames == 2);
        assert(request("PINCFG SET 0 1 2 3 18 19 20 21") == "OK PINCFG_SAVED\n");
        setup(); // All eight pins take effect on restart.
        assert((shown == std::set<uint16_t>{0, 1, 2, 3, 18, 19, 20, 21}));
        shown.clear();
        for (unsigned ch = 1; ch <= 8; ++ch)
            assert(request("LED " + std::to_string(ch) + " 32 48 64") == "OK\n");
        mock::currentMs += 500;
        loop();
        assert((shown == std::set<uint16_t>{0, 1, 2, 3, 18, 19, 20, 21}));
        assert(statusFrames == 4 && !status_mock::allocated && !status_mock::encoderAllocated);
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "status-patterns") {
        std::vector<uint32_t> frames;
        Adafruit_NeoPixel::observeShow([&](uint16_t pin) {
            assert(pin == 8 && Adafruit_NeoPixel::shown(pin).size() == 1);
            frames.push_back(Adafruit_NeoPixel::shown(pin)[0]);
        });
        C6StatusLed led;
        using State = lightnet::IndicatorState;
        led.begin(0);
        const auto step = [&](uint32_t now, State state, size_t count, uint32_t color) {
            led.update(now, state);
            assert(frames.size() == count && frames.back() == color);
        };
        step(150, State::Offline, 1, 0x002020);
        step(650, State::WifiConnecting, 2, 0x201000);
        step(999, State::WifiConnecting, 2, 0x201000);
        step(1000, State::WifiConnecting, 3, 0);
        step(1849, State::WifiConnecting, 3, 0);
        step(1850, State::WifiConnecting, 4, 0x201000);
        step(2049, State::WifiOnline, 4, 0x201000);
        step(2050, State::WifiOnline, 5, 0x000020);
        step(2250, State::MqttOnline, 6, 0x002000);
        step(2450, State::OtaActive, 7, 0x200020);
        step(3150, State::OtaActive, 7, 0x200020);
        step(3350, State::WifiOnline, 8, 0x000020);
        step(3550, State::WifiConnecting, 9, 0x201000);
        step(3750, State::Offline, 10, 0x101010);
        step(8749, State::Offline, 10, 0x101010);
        step(8750, State::Offline, 11, 0x101010);
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "status-failures") {
        const auto tick = [](uint32_t now) { mock::currentMs = now; loop(); };
        status_mock::initFailures = status_mock::waitFailures = 1;
        setup();
        tick(149);
        assert(status_mock::attempts == 0);
        tick(150);
        assert(!status_mock::allocated);
        assert(request("STATUSLED?") == "STATUS_LED GPIO=8 TX=ERROR ATTEMPTS=1 OK=0 FAIL=1 LAST_FAIL_STAGE=INIT LAST_FAIL_ERR=261\n");
        assert(request("STATUSLED? extra").find("ERR ") == 0);
        tick(1149);
        assert(status_mock::attempts == 1);
        tick(1150);
        assert(!status_mock::allocated && !status_mock::encoderAllocated);
        assert(request("STATUSLED?") == "STATUS_LED GPIO=8 TX=ERROR ATTEMPTS=2 OK=0 FAIL=2 LAST_FAIL_STAGE=WAIT LAST_FAIL_ERR=263\n");
        tick(2149);
        assert(status_mock::attempts == 2);
        tick(2150);
        assert(request("STATUSLED?") == "STATUS_LED GPIO=8 TX=OK ATTEMPTS=3 OK=1 FAIL=2 LAST_FAIL_STAGE=WAIT LAST_FAIL_ERR=263\n");
        assert(Adafruit_NeoPixel::shown(8)[0] == 0x101010);
        tick(7149);
        assert(status_mock::attempts == 3);
        status_mock::failRelease = true;
        tick(7150);
        assert(request("STATUSLED?") == "STATUS_LED GPIO=8 TX=HALTED ATTEMPTS=4 OK=1 FAIL=3 LAST_FAIL_STAGE=RELEASE LAST_FAIL_ERR=259\n");
        tick(99999);
        assert(status_mock::attempts == 4);
        return 0;
    }
#endif
    Adafruit_NeoPixel::observeShow([&](uint16_t pin) { shown.insert(pin); });
    if (argc == 2) {
        // Inject NVS failures before boot, not via the production console.
        const std::string scenario = argv[1];
        if (scenario == "unavailable") Preferences::failNextOpen();
        else if (scenario == "lookup-error") nvs_mock::lookupError = ESP_FAIL;
        else if (scenario == "default-lighting-unavailable") Preferences::failOpenAfter(1);
        else {
            Preferences nvs;
            assert(nvs.begin("light-c6-pins", false));
            struct { uint32_t format; int8_t pins[8]; uint32_t crc; } record{
                0x31475036, {0, 23, -1, -1, -1, -1, -1, -1}, 0};
            if (scenario == "version") ++record.format;
            if (scenario == "duplicate") record.pins[1] = 0;
            if (scenario == "reserved") record.pins[1] = 12;
            if (scenario == "disabled") for (auto& pin : record.pins) pin = -1;
            record.crc = PortableMetadata::crc32(reinterpret_cast<const uint8_t*>(&record), 12);
            if (scenario == "crc") record.crc ^= 1;
            const size_t size = scenario == "truncated" ? 15 : sizeof(record);
            assert(nvs.putBytes("map", &record, size) == size);
            if (scenario == "lighting-unavailable") Preferences::failOpenAfter(1);
            if (scenario == "read-error") nvs_mock::readError = ESP_FAIL;
            if (scenario == "type") nvs_mock::type = NVS_TYPE_STR;
        }
        setup();
        const size_t writes = Preferences::writeCount();
        const bool unavailable = scenario == "unavailable" || scenario == "lookup-error" ||
            scenario == "read-error" || scenario == "default-lighting-unavailable";
        if (scenario == "lighting-unavailable") {
            assert(request("PINCFG?") == status("VALID", true, mapped, empty));
        } else if (scenario == "persisted-override") {
            assert(request("PINCFG?") == status("VALID", false, mapped, mapped));
            assert((shown == std::set<uint16_t>{0, 23}));
            assert(request("LEDS") == "LEDCOUNTS 30 30 0 0 0 0 0 0\n");
            assert(Preferences::writeCount() == writes);
            return 0;
        } else if (scenario == "disabled") {
            assert(request("PINCFG?") == status("VALID", false, empty, empty));
            assert(request("PINCFG REBOOT") == "ERR PINCFG no pending map\n");
        } else {
            assert(request("PINCFG?") == status(unavailable ? "UNAVAILABLE" : "INVALID", false, empty, empty));
#if FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
            const auto all = request("PINCFG ALL?");
            assert(all.find("STATUS_CONFIGURED=-1 STATUS_EFFECTIVE=-1") != std::string::npos);
            assert(request("STATUSLED?").find("STATUS_LED GPIO=-1 TX=DISABLED ") == 0);
#endif
            assert(request("PINCFG REBOOT") == "ERR PINCFG no pending map\n");
        }
        assert(request("LEDS") == "LEDCOUNTS 0 0 0 0 0 0 0 0\n");
        assert(shown.empty() && Preferences::writeCount() == writes);
        const auto reply = request("PINCFG SET 0 23 -1 -1 -1 -1 -1 -1");
        assert(reply == (unavailable ? "ERR PINCFG NVS\n" : "OK PINCFG_SAVED\n"));
        return 0;
    }
    setup();
    assert(request("VERSION?").find(" PINCFG=1 ") != std::string::npos);
    assert(request("VERSION?").find(" STATUS_LED=") == std::string::npos);
    assert(request("STATUSLED?") == "ERR unknown Light command\n");
    assert(request("VERSION?").find(" USB_MAC=02a1b203dcfe "
        "USB_ELF=000102030405060708090a0b0c0d0e0ff0f1f2f3f4f5f6f7f8f9fafbfcfdfeff ") != std::string::npos);
    assert(request("PINCFG?") == status("EMPTY", false, empty, empty));
    assert(Preferences::writeCount() == 0 && shown.empty());
    assert(request("PINCFG REBOOT") == "ERR PINCFG no pending map\n");
    for (const char* bad : {"SET 0 0 -1 -1 -1 -1 -1 -1", "SET 0 -1 -1 -1 -1 -1 -1",
                            "SET 0 -1 -1 -1 -1 -1 -1 -1 -1", "SET 256 -1 -1 -1 -1 -1 -1 -1",
                            "SET -2 -1 -1 -1 -1 -1 -1 -1", "SET +2 -1 -1 -1 -1 -1 -1 -1",
                            "SET 2\r3 -1 -1 -1 -1 -1 -1 -1", "WRITE 18 1", "REBOOT extra"})
        assert(request(std::string("PINCFG ") + bad).find("ERR ") == 0);
    for (int pin : {4,5,6,7,8,9,10,11,12,13,14,15,16,17,24,25,26,27,28,29,30,31})
        assert(request("PINCFG SET " + std::to_string(pin) + " -1 -1 -1 -1 -1 -1 -1").find("ERR PINCFG ") == 0);
    assert(Preferences::writeCount() == 0 && shown.empty());
    assert(request("PINCFG SET 0 23 -1 -1 -1 -1 -1 -1\r") == "OK PINCFG_SAVED\n");
    assert(Preferences::writeCount() == 1);
    assert(request("PINCFG?") == status("VALID", true, mapped, empty));
    Preferences::failNextWrite();
    assert(request("PINCFG SET 2 3 -1 -1 -1 -1 -1 -1") == "ERR PINCFG NVS\n");
    assert(request("PINCFG?") == status("VALID", true, mapped, empty) && Preferences::writeCount() == 1);
    assert(request("LEDS") == "LEDCOUNTS 0 0 0 0 0 0 0 0\n" && shown.empty());
    assert(request("WIFI SETHEX 54657374 -") == "OK WIFI_SET\n");
    assert(request("MQTT BROKER loopback.invalid 1883") == "OK MQTT_SAVED\n");
    assert(request("PINCFG REBOOT") == "OK PINCFG_REBOOT\n");
    assert(!ESP.restartCalls);
    mock::currentMs += 350;
    loop();
    assert(ESP.restartCalls == 1);
    setup(); // Run app setup again with the saved record, before any strip was initialized.
    assert(request("PINCFG?") == status("VALID", false, mapped, mapped));
    assert((shown == std::set<uint16_t>{0, 23}));
    assert(request("WIFI CONFIG?").find("SSID_HEX=54657374 ") != std::string::npos);
    assert(request("MQTT CONFIG?").find("HOST_HEX=6C6F6F706261636B2E696E76616C6964 ") != std::string::npos);
    assert(request("PINCFG REBOOT") == "ERR PINCFG no pending map\n");
    assert(request("PINCFG SET -1 -1 -1 -1 -1 -1 -1 -1") == "OK PINCFG_SAVED\n");
    assert(request("PINCFG?") == status("VALID", true, empty, mapped));
    assert(request("OTA?").find(" MAP_HEX=ffffffffffffffff ") != std::string::npos);
    assert(mock::gpioEvents.empty() && mock::pwmSetupCalls == 0);
}
