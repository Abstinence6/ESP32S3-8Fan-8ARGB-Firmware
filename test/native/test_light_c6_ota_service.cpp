#include "../../src/Light/C6Ota.h"
#include "../../src/Light/C6OtaWire.h"
#include "Arduino.h"
#include "WiFi.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include <cassert>
#include <iostream>
#include "seed_light_c6_pins.h"

using namespace lightota;
#ifdef FANARGB_LIGHT_C6_DEFAULT_MAP
extern "C" int nvs_flash_init() { return ESP_OK; } // SDK entry point for the production linker wrap.
#endif
void tick(uint32_t ms = 1) { mock::currentMs += ms; poll(millis(), WiFi.connected); }
int dial(const char* source = nullptr) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    assert(fd >= 0);
    sockaddr_in address{};
    if (source) {
        address.sin_family = AF_INET; address.sin_addr.s_addr = inet_addr(source);
        assert(bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0);
    }
    address.sin_family = AF_INET; address.sin_port = htons(kPort); address.sin_addr.s_addr = WiFi.localIP();
    if (connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address))) { close(fd); return -1; }
    return fd;
}
int start(const std::string& headers, const std::string& body = "") {
    const int fd = dial(); assert(fd >= 0);
    const auto message = headers + body;
    assert(send(fd, message.data(), message.size(), 0) == ssize_t(message.size()));
    for (unsigned n = 0; n < 5; ++n) tick();
    return fd;
}
void expect(int fd, const char* fragment) {
    char buffer[256] = {};
    const int n = recv(fd, buffer, sizeof(buffer) - 1, MSG_DONTWAIT);
    assert(n > 0 && strstr(buffer, fragment));
    close(fd);
}
int main(int argc, char** argv) {
    assert(argc == 4 || argc == 5);
    seedLightC6Pins("18 -1 -1 -1 -1 -1 -1 -1");
    auto pinCommand = [](std::string line) {
        Serial.out.clear();
        char* args = nullptr;
        const char* command = strtok_r(line.data(), " ", &args);
        assert(!lightpins::console(command, args, Serial));
        return Serial.out;
    };
    assert(pinCommand("PINCFG SETROLES 18 -1 -1 -1 -1 -1 -1 -1 0 23") == "OK PINCFG_SAVED\n");
    lightpins::begin();
    const size_t nvsWrites = Preferences::writeCount();
    mock::digitalLevels[23] = HIGH;
    lightpins::pollPowerSense(millis());
    mock::currentMs += 100;
    lightpins::pollPowerSense(millis());
    const auto pins = pinCommand("PINCFG FULL?");
    assert(pins.find(" PC_CONFIGURED=0,23 PC_EFFECTIVE=0,23 PWR_LED_LEVEL=1\n") != std::string::npos);
    auto assertPinChangesBlocked = [&] {
        assert(pinCommand("PINCFG SETROLES 18 -1 -1 -1 -1 -1 -1 -1 -1 -1") == "ERR PINCFG OTA busy\n");
        assert(pinCommand("PINCFG REBOOT") == "ERR PINCFG OTA busy\n");
        assert(pinCommand("PINCFG FULL?") == pins);
        assert(Preferences::writeCount() == nvsWrites);
    };
    auto assertPinsSurviveRestart = [&] {
        lightpins::begin();
        assert(Preferences::writeCount() == nvsWrites);
        assert(pinCommand("PINCFG FULL?").find("PWR_LED_LEVEL=NA\n") != std::string::npos);
        lightpins::pollPowerSense(millis());
        mock::currentMs += 100;
        lightpins::pollPowerSense(millis());
        assert(pinCommand("PINCFG FULL?") == pins);
        assert(mock::gpioEvents.size() == 4);
        for (const auto& event : mock::gpioEvents) {
            assert(event.kind == mock::GpioEvent::Mode && event.value == INPUT);
            assert(event.pin == 0 || event.pin == 23);
        }
    };
    uint8_t key[65];
    assert(parseTrust(argv[1], key));
    auto otaStatus = [] {
        Serial.out.clear();
        status(Serial, millis());
        return Serial.out;
    };
    std::string image(1024, '\0');
    std::cin.read(image.data(), image.size()); assert(std::cin.gcount() == 1024);
    const std::string base = "POST /ota/upload HTTP/1.1\r\nContent-Length: 1024\r\nX-OTA-SHA256: ";
    const std::string headers = base + argv[2] + "\r\nX-OTA-Signature: " + argv[3] + "\r\n\r\n";
    const auto untrusted = otaStatus();
    assert(untrusted.find(" TRUSTED=0 ") != std::string::npos);
    assert(untrusted.find(" PUBLISHER=") == std::string::npos);
    assert(dial() < 0 && !arm(millis(), true));
#if defined(FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED) && ARDUINO_USB_CDC_ON_BOOT
    assert(untrusted.find(" LOCAL=1\n") != std::string::npos);
    const std::string local = std::string("POST /ota/local HTTP/1.1\r\nContent-Length: 1024\r\nX-OTA-SHA256: ") + argv[2] + "\r\n";
    if (argc == 5) {
        auto armOnce = [&] { assert(armLocal(millis(), true, "7f000002", "1024", argv[2])); };
        assert(!armLocal(millis(), false, "7f000002", "1024", argv[2]));
        assert(!armLocal(millis(), true, "7f000001", "1024", argv[2]));
        assert(!armLocal(millis(), true, "0a000002", "1024", argv[2]));
        assert(!armLocal(millis(), true, "7f000002", "1310721", argv[2]));
        armOnce();
        assert(otaStatus().find(" ARM_MODE=LOCAL\n") != std::string::npos);
        assertPinChangesBlocked();
        int refused = dial("127.0.0.3"); assert(refused >= 0);
        tick();
        char byte;
        assert(recv(refused, &byte, 1, MSG_DONTWAIT) == 0);
        close(refused);
        assert(!begins && !selections);
        auto requestLocal = [&](const std::string& message) {
            int fd = dial("127.0.0.2"); assert(fd >= 0);
            assert(send(fd, message.data(), message.size(), 0) == ssize_t(message.size()));
            for (unsigned n = 0; n < 5; ++n) tick();
            return fd;
        };
        expect(requestLocal(local + "Origin: http://elsewhere\r\n\r\n"), "400 Bad Request");
        expect(requestLocal(local + "X-OTA-Signature: bogus\r\n\r\n"), "400 Bad Request");
        expect(requestLocal(headers), "400 Bad Request");
        const std::string bad = std::string("POST /ota/local HTTP/1.1\r\nContent-Length: 1024\r\nX-OTA-SHA256: ") + std::string(64, '0') + "\r\n\r\n";
        expect(requestLocal(bad), "403 Forbidden");
        assert(!begins && !selections);
        disarmLocal();
        assert(dial() < 0);
        armOnce(); tick(kLocalWindowMs);
        assert(dial() < 0 && !begins);
        armOnce(); networkLost(); tick();
        assert(dial() < 0 && !begins);
        for (size_t offset : {kIdentityOffset, kIdentityOffset + 40, kIdentityOffset + 51, kPrefixSize}) {
            armOnce();
            auto incompatible = image;
            incompatible[offset] = offset == kIdentityOffset + 51 ? 0 : 'X';
            if (offset == kIdentityOffset + 51) memset(incompatible.data() + kIdentityOffset + 48, 0, 4);
            expect(requestLocal(local + "\r\n" + incompatible), "TARGET_OR_VERSION");
            assert(dial() < 0 && !begins && !selections);
        }
        armOnce();
        int truncated = requestLocal(local + "\r\n" + image.substr(0, kUpdatePrefixSize));
        assert(begins == 1 && !selections);
        disarmLocal(); close(truncated);
        assert(dial() < 0 && aborts == 1);
        armOnce();
        auto corrupt = image; corrupt.back() ^= 1;
        expect(requestLocal(local + "\r\n" + corrupt), "LENGTH_OR_DIGEST");
        assert(dial() < 0 && begins == 2 && aborts == 2 && !selections);
        armOnce();
        expect(requestLocal(local + "\r\n" + image), "UPDATE_ACCEPTED");
        assert(dial() < 0 && begins == 3 && ends == 1 && selections == 1 && bootSlot == &slot1);
        tick(350);
        assert(didRestart);
        assertPinsSurviveRestart();
        return 0;
    }
#else
    assert(!armLocal(millis(), true, "7f000002", "1024", argv[2]));
#endif
    setTrust(key);
    const auto trusted = otaStatus();
    assert(trusted.find(" TRUSTED=1 ") != std::string::npos);
#ifdef FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
    assert(untrusted.find(" BOARD=WAVESHARE_ESP32_C6_ZERO") != std::string::npos);
    assert(trusted.find(std::string(" BOARD=WAVESHARE_ESP32_C6_ZERO PUBLISHER=") + argv[1]) != std::string::npos);
    uint8_t off[65];
    assert(parseTrust("OFF", off));
    setTrust(off);
    assert(otaStatus() == untrusted);
    setTrust(key);
#else
    assert(trusted.find(" BOARD=") == std::string::npos && trusted.find(" PUBLISHER=") == std::string::npos);
#endif
    assert(dial() < 0 && !arm(millis(), false));
    assert(arm(millis(), true));
    assert(busy() && !writingOrRebooting());
    assert(pinCommand("PINCFG SET 19 -1 -1 -1 -1 -1 -1 -1") == "ERR PINCFG OTA busy\n");
    assertPinChangesBlocked();
    tick(kWindowMs);
    assert(dial() < 0 && !begins);
    assert(arm(millis(), true));
    networkLost(); // Same IP and associated at the next poll: epoch still revokes.
    tick();
    assert(dial() < 0 && !begins);
    assert(arm(millis(), true));
    expect(start("GET /ota/challenge HTTP/1.1\r\n\r\n"), "400 Bad Request");
    assert(!begins);
#if defined(FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED) && ARDUINO_USB_CDC_ON_BOOT
    expect(start(local + "\r\n"), "400 Bad Request"); // signed window cannot admit an unsigned request
    assert(!begins && !selections);
#endif
    expect(start(base + argv[2] + "\r\nX-OTA-Signature: " + std::string(128, '0') + "\r\n\r\n"), "403 Forbidden");
    assert(!begins && !selections);
    // A valid artifact signature alone cannot authorize corrupt/wrong-target bytes.
    std::string wrong = image; wrong[kIdentityOffset + 40] ^= 1;
    expect(start(headers, wrong), "TARGET_OR_VERSION");
    assert(dial() < 0 && !begins && !selections);
    assert(arm(millis(), true));
    wrong = image; wrong.back() ^= 1;
    expect(start(headers, wrong), "LENGTH_OR_DIGEST");
    assert(begins == 1 && aborts == 1 && !ends && !selections);
    assert(arm(millis(), true));
    int fd = start(headers, image.substr(0, kUpdatePrefixSize));
    assert(begins == 2 && written == kUpdatePrefixSize && writingOrRebooting());
    disarm(); close(fd);
    assert(!busy() && !writingOrRebooting() && dial() < 0 && aborts == 2 && !selections);
    assert(arm(millis(), true));
    expect(start(headers, image), "UPDATE_ACCEPTED");
    assert(written == image.size() && begins == 3 && ends == 1 && selections == 1 && bootSlot == &slot1);
    assert(dial() < 0 && !arm(millis(), true) && !didRestart && writingOrRebooting());
    tick(350);
    assert(didRestart);
    assertPinsSurviveRestart();
    assert(pinCommand("PINCFG?").find(" PENDING=0 ") != std::string::npos);
    assert(Serial.out.find(" EFFECTIVE=18,-1,-1,-1,-1,-1,-1,-1\n") != std::string::npos);
}
