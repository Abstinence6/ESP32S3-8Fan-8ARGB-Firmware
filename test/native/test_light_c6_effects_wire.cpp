#include <cassert>
#include <string>
#include <vector>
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
bool storageReady() { return true; }
bool console(const char*, char*&, Stream&, bool) { return false; }
void setMetadata(PortableMetadata*) {}
bool takeRebootRequest(uint32_t) { return false; }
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

static uint32_t presenceRemaining() {
    const auto reply=send("PCPRESENCE?");
    const auto at=reply.find(" REMAIN_MS=");
    assert(at!=std::string::npos);
    return std::stoul(reply.substr(at+11));
}

static std::string usbPixel(uint8_t channel) {
    std::string usb={char(0xa5),char(0x5a),char(channel),1,0,12,34,56};
    uint16_t crc=0xffff;
    for(size_t i=2;i<usb.size();++i) {
        crc^=uint16_t(uint8_t(usb[i]))<<8;
        for(unsigned bit=0;bit<8;++bit) crc=(crc<<1)^((crc&0x8000)?0x1021:0);
    }
    usb+=char(crc);usb+=char(crc>>8);
    return usb;
}

static void checkPresenceBootWire() {
    assert(send("PCPRESENCE?")=="PCPRESENCE STATE=UNARMED TIMEOUT_MS=30000 REMAIN_MS=0\n");
    mock::currentMs+=90000;
    contains(send("VERSION?"),"PC_HEARTBEAT=1 PC_TIMEOUT_MS=30000");
    assert(send("PCHEARTBEAT extra")=="ERR arguments\n");
    assert(send("PCPRESENCE? extra")=="ERR arguments\n");
    assert(send("PCPRESENCE?")=="PCPRESENCE STATE=UNARMED TIMEOUT_MS=30000 REMAIN_MS=0\n");
    // A CRC-valid USB frame cannot arm presence before USB PING enabled RX.
    Serial.send(usbPixel(2));loop();
    assert(send("PCPRESENCE?")=="PCPRESENCE STATE=UNARMED TIMEOUT_MS=30000 REMAIN_MS=0\n");
    assert(send("PCHEARTBEAT")=="OK PCHEARTBEAT\n");
    mock::currentMs+=29999;
    contains(send("VERSION?"),"PC_HEARTBEAT=1 PC_TIMEOUT_MS=30000");
    assert(send("PCHEARTBEAT extra")=="ERR arguments\n");
    assert(presenceRemaining()==1);
    ++mock::currentMs;
    contains(send("CONSOLE_SYNC 0123456789abcdef"),"CONSOLE_SYNC 0123456789abcdef");
    assert(send("PCPRESENCE?")=="PCPRESENCE STATE=ABSENT TIMEOUT_MS=30000 REMAIN_MS=0\n");
    // A CRC-valid USB frame cannot wake the controller before USB PING enabled RX.
    Serial.send(usbPixel(2));loop();
    assert(presenceRemaining()==0);
    assert(send("PCHEARTBEAT")=="OK PCHEARTBEAT\n");
    assert(send("PCPRESENCE?")=="PCPRESENCE STATE=ALIVE TIMEOUT_MS=30000 REMAIN_MS=30000\n");
}

static argbeffects::Group spatialGroup(uint8_t layout) {
    argbeffects::Group group{};
    group.layout = layout;
    group.gap = 17;
    group.reverseMask = 1U << 2;
    group.count = 2;
    group.channels[0] = 3;
    group.channels[1] = 2;
    group.scene = {7, {11, 22, 33}, {44, 55, 66}, 6, 93, 1};
    for (uint8_t ch = 0; ch < 8; ++ch) {
        group.rotation[ch] = ch * 41;
        group.xy[ch][0] = 70 + ch * 51;
        group.xy[ch][1] = 440 - ch * 43;
    }
    return group;
}

static void expectSpatial(const ArgbController& controller, uint8_t layout,
                          uint8_t mask = 6, uint8_t channel2Brightness = 93) {
    const auto expected = spatialGroup(layout);
    const auto& group = controller.group(1);
    assert(controller.groupActiveMask(1) == mask && !controller.groupBoot(1));
    assert(group.layout == expected.layout && group.gap == expected.gap);
    assert(group.reverseMask == (expected.reverseMask & mask));
    assert(group.count == (mask == 6 ? 2 : 1));
    assert(group.channels[0] == (mask == 6 ? 3 : 2));
    if (mask == 6) assert(group.channels[1] == 2);
    assert(group.scene.pattern == 7 && group.scene.speed == 6);
    assert(group.scene.brightness == 93 && group.scene.direction == 1);
    for (uint8_t color = 0; color < 3; ++color) {
        assert(group.scene.primary[color] == expected.scene.primary[color]);
        assert(group.scene.secondary[color] == expected.scene.secondary[color]);
    }
    for (uint8_t ch = 0; ch < 8; ++ch) {
        assert(group.rotation[ch] == expected.rotation[ch]);
        assert(group.xy[ch][0] == expected.xy[ch][0]);
        assert(group.xy[ch][1] == expected.xy[ch][1]);
    }
    assert(controller.getMode(1) == ArgbController::Mode::Effect);
    assert(controller.getBrightness(1) == channel2Brightness);
    if (mask & 4) {
        assert(controller.getMode(2) == ArgbController::Mode::Effect);
        assert(controller.getBrightness(2) == 93);
    } else {
        assert(controller.getMode(2) == ArgbController::Mode::Off);
    }
}

static void checkAutomaticSpatialState() {
    // Exercise the actual wire grammar for every spatial layout. No manual
    // FXGROUP SAVE or BOOT opt-in is needed for automatic restoration.
    for (uint8_t layout = 11; layout <= argbeffects::kLastSpatial2D; ++layout) {
        const auto expected = spatialGroup(layout);
        std::string command = "FXGROUP SET 1 " + std::to_string(layout) +
            " 17 0 4 7 11 22 33 44 55 66 6 93 1 2 3 2";
        for (auto rotation : expected.rotation) command += " " + std::to_string(rotation);
        for (const auto& xy : expected.xy)
            command += " " + std::to_string(xy[0]) + " " + std::to_string(xy[1]);
        const auto writes = Preferences::writeCount();
        assert(send(command) == "OK FXGROUP\n");
        assert(Preferences::writeCount() == writes);
        mock::currentMs += 600;
        loop();
        assert(Preferences::writeCount() == writes + 1);
        ArgbController boot;
        assert(boot.begin());
        expectSpatial(boot, layout);
        boot.update(millis() + 600);
        assert(Preferences::writeCount() == writes + 1);
        // Applying the same scene again must not consume another flash write.
        assert(send(command) == "OK FXGROUP\n");
        mock::currentMs += 600;
        loop();
        assert(Preferences::writeCount() == writes + 1);
    }

    // An explicit per-channel brightness override is part of the last scene,
    // including when that channel is a member of a spatial group.
    assert(send("BRIGHT 2 77") == "OK\n");
    mock::currentMs += 600;
    loop();
    {
        ArgbController boot;
        const auto writes = Preferences::writeCount();
        assert(boot.begin());
        expectSpatial(boot, 24, 6, 77);
        auto overlay = argbeffects::defaults();
        overlay.pattern = 5;
        overlay.brightness = 12;
        assert(boot.setGameScene(1, overlay, millis()));
        boot.update(millis() + 600);
        const uint8_t rgb[] = {1, 2, 3};
        assert(boot.setPixels(1, rgb, 1) && boot.setPixels(2, rgb, 1));
        boot.update(millis() + 4000);
        expectSpatial(boot, 24, 6, 77);
        assert(Preferences::writeCount() == writes);
        ArgbController restored;
        assert(restored.begin());
        expectSpatial(restored, 24, 6, 77);
        assert(Preferences::writeCount() == writes);
    }

    // A deliberately stopped member stays off; the remaining member retains
    // its physical coordinates and rotation when the group is restored.
    assert(send("OFF 3") == "OK\n");
    mock::currentMs += 600;
    loop();
    {
        ArgbController partial;
        assert(partial.begin());
        expectSpatial(partial, 24, 2, 77);
        const uint8_t rgb[] = {1, 2, 3};
        assert(partial.setPixels(1, rgb, 1));
        assert(partial.stopGroup(1));
        assert(partial.flushLastLighting());
        ArgbController stopped;
        assert(stopped.begin());
        assert(stopped.groupActiveMask(1) == 0);
        assert(stopped.getMode(1) == ArgbController::Mode::Off);
        assert(stopped.getMode(2) == ArgbController::Mode::Off);

        // A failed flash commit retains the previous valid state and retries.
        assert(stopped.setGroup(1, spatialGroup(11)));
        const auto writes = Preferences::writeCount();
        Preferences::failNextWrite();
        assert(!stopped.flushLastLighting());
        assert(Preferences::writeCount() == writes);
        ArgbController beforeRetry;
        assert(beforeRetry.begin());
        assert(beforeRetry.getMode(1) == ArgbController::Mode::Off);
        assert(beforeRetry.getMode(2) == ArgbController::Mode::Off);
        assert(stopped.flushLastLighting());
        ArgbController afterRetry;
        assert(afterRetry.begin());
        expectSpatial(afterRetry, 11);
        assert(Preferences::writeCount() == writes + 1);
    }

    // Invalid automatic data must not partially apply a group or overwrite
    // the legacy manual scene/BOOT records, which remain the fallback.
    Preferences storage;
    assert(storage.begin("argb-c6-light", false));
    std::vector<uint8_t> damaged(storage.getBytesLength("last-lighting"));
    assert(damaged.size() > 4);
    assert(storage.getBytes("last-lighting", damaged.data(), damaged.size()) == damaged.size());
    damaged[damaged.size() - 1] ^= 0x80;
    assert(storage.putBytes("last-lighting", damaged.data(), damaged.size()) == damaged.size());
    const auto writes = Preferences::writeCount();
    ArgbController fallback;
    assert(fallback.begin());
    assert(fallback.groupActiveMask(1) == 0);
    assert(fallback.getMode(1) == ArgbController::Mode::Audio && fallback.audioBoot(1));
    assert(fallback.getMode(2) == ArgbController::Mode::Off);
    fallback.update(millis() + 600);
    assert(Preferences::writeCount() == writes);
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
    mock::currentMs+=30000;
    assert(send("PING")=="PONG 5\n");
    assert(presenceRemaining()==0); // A generic handshake is not PC presence.
    assert(lightrgb::listening());
    sendDdp(2, 1);
    sendDdp(3, 1);
    renderFrame();
    contains(send("PCPRESENCE?"),"STATE=ALIVE");
    assert(lightrgb::owns(1) && lightrgb::owns(2));
    const auto beforeRejected=presenceRemaining();
    mock::currentMs+=100;
    sendDdp(2,1); // duplicate sequence
    sendDdp(1,1); // unassigned channel
    loop();
    assert(presenceRemaining()==beforeRejected-100);
    assert(send("PING") == "PONG 5\n");
    renderFrame();
    assert(lightrgb::owns(1) && lightrgb::owns(2));
    assert(Adafruit_NeoPixel::shown(19)[0] == 0x214263);
    assert(Adafruit_NeoPixel::shown(20)[0] == 0x214263);

    const auto usb=usbPixel(2);
    auto invalid=usb;
    invalid.back()^=1;
    const auto beforeCorrupt=presenceRemaining();
    mock::currentMs+=100;
    Serial.send(invalid);loop();
    assert(presenceRemaining()==beforeCorrupt-100);
    Serial.send(usb);
    sendDdp(2, 2);
    renderFrame();
    assert(presenceRemaining()>beforeCorrupt-100); // only the accepted USB frame renewed it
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
    checkPresenceBootWire();
    contains(send("VERSION?"), " FXSAVE=1 RGBBUDGET=1 RFX=1 AUDIO=1");
    contains(send("VERSION?"), " AUTO_FX=1");
    contains(send("VERSION?"), " FAN_GEOMETRY=1");
    assert(send("FANLED? 2")=="FANLED CH=2 RING=30 HUB=0 LEDS=30\n");
    for(const char* invalid : {"FANLED? 0", "FANLED? 9", "FANLED? 1", "FANLED? 2 extra",
                              "FANLED 2 0 0", "FANLED 2 20 9", "FANLED 2 170 1", "FANLED 2 -1 31",
                              "FANLED 2 20 10 extra", "FANLED 1 20 10"})
        assert(send(invalid).find("ERR ")==0);
    assert(send("FANLED 2 20 10")=="OK FANLED\n");
    assert(send("FANLED? 2")=="FANLED CH=2 RING=20 HUB=10 LEDS=30\n");
    Preferences::failNextWrite();
    assert(send("FANLED 2 18 12").find("ERR ")==0);
    assert(send("FANLED? 2")=="FANLED CH=2 RING=20 HUB=10 LEDS=30\n");
    assert(send("REVERSE 2 1")=="OK STRIP_SAVED\n");
    assert(send("FANLED? 2")=="FANLED CH=2 RING=20 HUB=10 LEDS=30\n");
    assert(send("STRIP 2 31")=="OK STRIP_SAVED\n");
    assert(send("FANLED? 2")=="FANLED CH=2 RING=31 HUB=0 LEDS=31\n");
    assert(send("STRIP 2 30")=="OK STRIP_SAVED\n");
    assert(send("REVERSE 2 0")=="OK STRIP_SAVED\n");
    assert(send("FANLED? 2")=="FANLED CH=2 RING=30 HUB=0 LEDS=30\n");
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
    checkAutomaticSpatialState();
    assert(send("PINCFG SET -1 19 21 -1 -1 -1 -1 -1")=="OK PINCFG_SAVED\n");
    assert(send("FANLED 2 20 10")=="ERR GPIO pending\n");
    contains(send("FANLED? 2"),"FANLED CH=2 ");
}
