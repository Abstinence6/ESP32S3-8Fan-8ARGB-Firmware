#include <Arduino.h>
#ifdef FANARGB_LIGHT_C3
#include <DallasTemperature.h>
#include <OneWire.h>
#include <math.h>
#endif
#include <ctype.h>
#include <stdio.h>
#include "ArgbController.h"
#include "LightArgbReadback.h"
#include "LightPins.h"
#include "MetadataWire.h"

#ifdef FANARGB_LIGHT_C6
#include "C6Network.h"
#include "C6Ota.h"
#include "C6PinConfig.h"
#include "C6LightingWire.h"
#include "C6SceneWire.h"
#include "UsbRgbRx.h"
#if FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
#include "C6StatusLed.h"
#endif
#ifdef ARDUINO_ARCH_ESP32
#include <esp_app_desc.h>
#include <esp_mac.h>
#endif
#if ARDUINO_USB_CDC_ON_BOOT
#include <atomic>
#endif
#define LIGHT_WIRE_TARGET "ESP32C6_LIGHT"
#else
#define LIGHT_WIRE_TARGET "ESP32C3_LIGHT"
#endif

namespace {
#if defined(FANARGB_LIGHT_C6) && FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
C6StatusLed statusLed;
#endif
#ifdef FANARGB_LIGHT_C3
// Read-only OneWire sensor sampling, with no cooling or host telemetry feed.
class TemperatureProbes {
public:
    void begin() {
        if (lightpins::kDsPin == -1) return;
        bus_.begin(lightpins::kDsPin);
        dallas_.begin();
        dallas_.setWaitForConversion(false);
        const auto found = dallas_.getDeviceCount();
        for (uint8_t i = 0; i < found && count_ < board::kChannelCount; ++i) {
            auto& probe = probes_[count_];
            if (dallas_.getAddress(probe.rom, i) && probe.rom[0] == 0x28) ++count_;
        }
    }

    void update(uint32_t now) {
        if (!count_) return;
        if (pending_ && now - requestMs_ >= 750U) {
            pending_ = false;
            for (uint8_t i = 0; i < count_; ++i) {
                auto& probe = probes_[i];
                const float c = dallas_.getTempC(probe.rom);
                // Legacy TEMP readback is unsigned deci-C. Do not clamp negatives
                // to a believable reading or pass along the disconnected sentinel.
                probe.valid = isfinite(c) && c >= 0 && c <= 125;
                if (!probe.valid) continue;
                probe.temp = static_cast<uint16_t>(lroundf(c * 10));
                probe.sampleMs = now;
            }
        }
        if (!pending_ && (!requested_ || now - requestMs_ >= 1000U)) {
            dallas_.requestTemperatures();
            requestMs_ = now;
            pending_ = requested_ = true;
        }
    }

    uint8_t count() const { return count_; }
    void printSummary(Stream& serial, uint32_t now) const {
        serial.print(F("HTEMP ENABLED=")); serial.print(lightpins::kDsPin != -1 ? 1 : 0);
        printReading(serial, probes_[0], now);
    }
    void printList(Stream& serial, uint32_t now) const {
        constexpr char hex[] = "0123456789ABCDEF";
        for (uint8_t i = 0; i < count_; ++i) {
            const auto& probe = probes_[i];
            char rom[17] = {};
            for (uint8_t b = 0; b < 8; ++b) {
                rom[2 * b] = hex[probe.rom[b] >> 4];
                rom[2 * b + 1] = hex[probe.rom[b] & 0xf];
            }
            serial.print(F("HTSENSOR ")); serial.print(i + 1);
            serial.print(F(" ROM=")); serial.print(rom);
            printReading(serial, probe, now, true);
        }
        serial.print(F("HTSENSOR_END COUNT=")); serial.println(count_);
    }

private:
    struct Probe {
        uint8_t rom[8] = {};
        uint16_t temp = 0;
        uint32_t sampleMs = 0;
        bool valid = false;
    };
    static void printReading(Stream& serial, const Probe& probe, uint32_t now,
                             bool printKind = false) {
        const bool valid = probe.valid && now - probe.sampleMs <= 3500U;
        serial.print(F(" VALID=")); serial.print(valid ? 1 : 0);
        if (printKind) serial.print(F(" KIND=DS18B20"));
        if (valid) {
            serial.print(F(" TEMP=")); serial.print(probe.temp);
            serial.print(F(" AGE_MS=")); serial.print(now - probe.sampleMs);
        }
        serial.println("");
    }
    OneWire bus_;
    DallasTemperature dallas_{&bus_};
    Probe probes_[board::kChannelCount] = {};
    uint32_t requestMs_ = 0;
    uint8_t count_ = 0;
    bool pending_ = false;
    bool requested_ = false;
};
TemperatureProbes probes;
#endif

ArgbController leds_;
PortableMetadata metadata_;
Stream& serial_ = Serial;

#ifdef FANARGB_LIGHT_C6
// Hold one complete eight-zone PC batch even while the LED driver is busy.
constexpr size_t kUsbRxSize = board::kChannelCount * (3U * board::kMaxArgbPixelsPerFrame + 7U);
lightusb::RgbRx rgbRx;
bool rgbSession = false;
bool pinRebootPending = false;
uint32_t pinRebootAt = 0;

#ifdef ARDUINO_ARCH_ESP32
template <size_t N>
void printHex(const uint8_t (&bytes)[N]) {
    constexpr char digits[] = "0123456789abcdef";
    char hex[2 * N + 1];
    for (size_t i = 0; i < N; ++i) {
        hex[2 * i] = digits[bytes[i] >> 4U];
        hex[2 * i + 1] = digits[bytes[i] & 0x0FU];
    }
    hex[2 * N] = '\0';
    serial_.print(hex);
}

void printUsbUpdateIdentity() {
    uint8_t factoryMac[6];
    // Use the six factory MAC-48 bytes exposed by the ROM, not the C6 EUI-64.
    if (esp_read_mac(factoryMac, ESP_MAC_EFUSE_FACTORY) != ESP_OK) return;
    serial_.print(F(" USB_MAC="));
    printHex(factoryMac);
    serial_.print(F(" USB_ELF="));
    printHex(esp_app_get_description()->app_elf_sha256);
}
#endif

void resetRgbSession(bool enabled) {
    rgbRx.reset();
    rgbSession = enabled;
    c6lighting::releaseInputs(leds_, false);
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        if (leds_.getMode(ch) == ArgbController::Mode::External && !lightnet::ownsDirectRgb(ch)) leds_.restoreExternal(ch);
}

#if ARDUINO_USB_CDC_ON_BOOT
std::atomic<bool> cdcReset{false};

void onCdcReset(void*, esp_event_base_t, int32_t, void*) {
    cdcReset.store(true);
}
#endif
#endif

bool parseU16(const char* token, uint16_t maximum, uint16_t& out) {
    uint32_t value = 0;
    if (!metadatawire::number(token, maximum, value)) return false;
    out = static_cast<uint16_t>(value);
    return true;
}
bool parseByte(const char* token, uint8_t maximum, uint8_t& out) {
    uint16_t value = 0;
    if (!parseU16(token, maximum, value)) return false;
    out = static_cast<uint8_t>(value);
    return true;
}

void handleLine(char* line) {
    char* save = nullptr;
    char* command = strtok_r(line, " \t", &save);
    if (!command) return;
    for (char* c = command; *c; ++c)
        *c = static_cast<char>(toupper(static_cast<unsigned char>(*c)));
    auto next = [&save]() { return strtok_r(nullptr, " \t", &save); };
    auto noMore = [&next]() { return next() == nullptr; };
    auto error = []() { serial_.println(F("ERR arguments")); };
    auto unavailable = []() { serial_.println(F("ERR ARGB unavailable channel or NVS")); };

#ifdef FANARGB_LIGHT_C6
    if (!strcmp(command,"BOOTHEALTH?")) {
        if (!noMore()) return error();
        lightota::bootStatus(serial_, millis());
        return;
    }
    if(!strcmp(command,"PCHEARTBEAT")) {
        if(!noMore()) return error();
        leds_.pcHeartbeat(millis());
        serial_.println(F("OK PCHEARTBEAT"));
        return;
    }
    if(!strcmp(command,"PCPRESENCE?")) {
        if(!noMore()) return error();
        lightargb::pcPresence(serial_,leds_,millis());
        return;
    }
    // A unique read-only boundary for the PC's exclusive USB console.
    // Unlike PING, this does not reset an RGB session or touch outputs.
    if (!strcmp(command, "CONSOLE_SYNC")) {
        const char* token = next();
        if (!token || strlen(token) != 16 || !noMore()) return error();
        for (const char* p = token; *p; ++p)
            if (!(*p >= '0' && *p <= '9') && !(*p >= 'a' && *p <= 'f')) return error();
        serial_.print(F("CONSOLE_SYNC ")); serial_.println(token);
        return;
    }
    if (!strcmp(command, "PC")) { lightpins::powerConsole(save, serial_); return; }
    if (!strcmp(command, "PINCFG?") || !strcmp(command, "PINCFG") ||
        !strcmp(command, "PCSTATE?") || !strcmp(command, "PCSTATE")) {
        if (lightpins::console(command, save, serial_)) {
            leds_.flushLastLighting();
            pinRebootAt = millis();
            pinRebootPending = true;
            lightnet::suspend(leds_);
            leds_.setLightingEnabled(false);
        }
        return;
    }
    if (lightnet::console(command, save, serial_)) return;
    if (!strcmp(command,"LEDFRAME?") || !strcmp(command,"PCPOLICY") || !strcmp(command,"PCPOLICY?") || !strcmp(command,"PCHOST") ||
        !strcmp(command,"PCHOST?") || !strcmp(command,"SPATIAL3D") || !strcmp(command,"SPATIAL3D?")) {
        const char* operation = save;
        while (operation && (*operation == ' ' || *operation == '\t')) ++operation;
        const bool snapshot = !strcmp(command,"SPATIAL3D") && operation &&
            !strncmp(operation,"SNAPSHOT",8) && (!operation[8] || operation[8] == ' ' || operation[8] == '\t');
        const bool query = command[strlen(command)-1] == '?' || snapshot;
        if (!query && (lightota::busy() || pinRebootPending || lightpins::restartPending())) {
            serial_.println(F("ERR controller busy")); return;
        }
        c6scene::run(command,serial_,leds_,next,noMore); return;
    }
    if (c6lighting::run(command, serial_, leds_, next, noMore, parseByte, parseU16, rgbSession)) return;
    if (!strcmp(command,"FANLED?") || !strcmp(command,"FANLED")) {
        uint8_t ch=0;
        if(!parseByte(next(),board::kChannelCount,ch)||!ch) return error();
        if(!strcmp(command,"FANLED?")) {
            if(!noMore()) return error();
            if(!leds_.pixelCount(ch-1)) return unavailable();
            lightargb::fanLeds(serial_,leds_,ch);
        } else {
            uint16_t ring=0,hub=0;
            if(!parseU16(next(),board::kMaxArgbPixelsPerFrame,ring) ||
               !parseU16(next(),board::kMaxArgbPixelsPerFrame,hub) || !noMore()) return error();
            if(lightpins::restartPending()) {serial_.println(F("ERR GPIO pending"));return;}
            if(!leds_.configureFanLeds(ch-1,ring,hub)) return unavailable();
            serial_.println(F("OK FANLED"));
        }
        return;
    }
#if FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
    if (!strcmp(command, "STATUSLED?")) {
        if (!noMore()) return error();
        statusLed.printStatus(serial_);
        return;
    }
#endif
#endif
    if (!strcmp(command, "PING")) {
        if (!noMore()) return error();
#ifdef FANARGB_LIGHT_C6
        // PC Light handshakes again on each open; external pixels never carry over.
        resetRgbSession(true);
#endif
        serial_.println(F("PONG 5"));
        return;
    }
    if (!strcmp(command, "VERSION?")) {
        if (!noMore()) return error();
        uint8_t mask = 0;
        for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
            if (leds_.pixelCount(ch)) mask |= 1U << ch;
        serial_.print(F("FW VERSION=13 SERIAL=8 TARGET=" LIGHT_WIRE_TARGET " ARGB_STATE=1 ARGB_RGB=1 FX=1 FXGROUP=1 FXLAYOUT="));
        serial_.print(argbeffects::kMaxLayout);
        serial_.print(F(" FXMAX=")); serial_.print(argbeffects::kPatternCount);
        serial_.print(F(" IDENTIFY=1 LEDCAL=1 META_NVS=1"));
#ifdef FANARGB_LIGHT_C3
        serial_.print(F(" DS18B20="));
        serial_.print(lightpins::kDsPin != -1 ? 1 : 0);
        serial_.print(F(" SENSORS=")); serial_.print(probes.count());
#else
        serial_.print(F(" DS18B20=0 SENSORS=0 USB_RGB=1 PINCFG=1 PC_GPIO=1 PC_PULSE=1 PC_FORCE_MS=5000 PC_STATE=1 FXSAVE=1 RGBBUDGET=1 RFX=1 AUDIO=1 CONSOLE_SYNC=1 AUTO_FX=1 FAN_GEOMETRY=1 PC_HEARTBEAT=1 PC_TIMEOUT_MS=30000"));
        serial_.print(F(" PC_POLICY=1 HOST_STATE=1 STREAM_RESTORE=1 PC_PROBE=1 LED_FRAME=1 SPATIAL3D=1 SPATIAL3D_TX=1 LAN_AUTH=1 LAN_MGMT=1 LAN_MAX=2048"));
#if FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
        serial_.print(F(" STATUS_LED=1 STATUS_GPIO=1"));
#endif
#if ARDUINO_USB_CDC_ON_BOOT
        serial_.print(F(" USB=CDC NETCFG=1 OTA=1"));
#else
        serial_.print(F(" USB=UART NETCFG=1 OTA=1"));
#endif
#ifdef ARDUINO_ARCH_ESP32
        serial_.print(F(" NET_RX=1 NET_RX_PERSIST=1 BOOT_HEALTH=1"));
        printUsbUpdateIdentity();
#endif
#endif
        serial_.print(F(" FANMASK=0 ARGBMASK=")); serial_.println(mask);
        return;
    }
    if (!strcmp(command, "META?") || !strcmp(command, "META")) {
        char reply[metadatawire::ResponseCapacity];
        metadatawire::execute(metadata_, command, save, millis(), PortableMetadata::Owner::Console, reply);
        serial_.println(reply);
        return;
    }
#ifdef FANARGB_LIGHT_C3
    if (!strcmp(command, "WIFI")) {
        const char* op = next();
        if (!op || strcmp(op, "CONFIG?") || !noMore()) return error();
        // Compatibility readback only: this target never initializes Wi-Fi.
        serial_.println(F("WIFI_CONFIG ENABLED=0 CONNECTED=0 IP=-"));
        return;
    }
#endif
    if (!strcmp(command, "HTEMP?") || !strcmp(command, "HTLIST?")) {
        if (!noMore()) return error();
#ifdef FANARGB_LIGHT_C3
        if (!strcmp(command, "HTEMP?")) probes.printSummary(serial_, millis());
        else probes.printList(serial_, millis());
#else
        if (!strcmp(command, "HTEMP?")) serial_.println(F("HTEMP ENABLED=0 VALID=0"));
        else serial_.println(F("HTSENSOR_END COUNT=0"));
#endif
        return;
    }
    if (strcmp(command, "LEDS") == 0) {
        if (!noMore()) return error();
        serial_.print(F("LEDCOUNTS"));
        for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
            serial_.print(F(" "));
            serial_.print(leds_.pixelCount(ch));
        }
        serial_.println("");
        return;
    }
    if (strcmp(command, "ARGBSTATE?") == 0) {
        if (!noMore()) return error();
        constexpr char end[] = "ARGBSTATE_END\r\n";
        constexpr size_t zoneCapacity = sizeof("ARGBZONE CH=255 MODE=255 BRIGHT=255 LEDS=65535 GROUP=255 RGB=255,255,255\r\n");
        char reply[board::kChannelCount * zoneCapacity + sizeof(end)];
        size_t size = 0;
        for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
            char rgb[sizeof(" RGB=255,255,255")] = {};
            uint8_t r = 0, g = 0, b = 0;
            if (leds_.solidColor(ch, r, g, b)) snprintf(rgb, sizeof(rgb), " RGB=%d,%d,%d", r, g, b);
            const int written = snprintf(reply + size, zoneCapacity,
                                         "ARGBZONE CH=%d MODE=%d BRIGHT=%d LEDS=%d GROUP=%d%s\r\n",
                                         ch + 1, static_cast<int>(leds_.getMode(ch)),
                                         leds_.getBrightness(ch), leds_.pixelCount(ch), leds_.groupOwner(ch), rgb);
            if (written < 0 || written >= static_cast<int>(zoneCapacity)) return;
            size += written;
        }
        memcpy(reply + size, end, sizeof(end) - 1);
        size += sizeof(end) - 1;
#if defined(FANARGB_LIGHT_C6) && ARDUINO_USB_CDC_ON_BOOT
        // Never start streaming a frame that won't fit in the current TX queue.
        if (Serial.availableForWrite() < static_cast<int>(size)) return;
#endif
        // If transport loss still causes a short write, leave an incomplete
        // response. Do not retry or flush from the main loop.
        serial_.write(reinterpret_cast<const uint8_t*>(reply), size);
        return;
    }

    if (!strcmp(command, "STRIP") || !strcmp(command,"REVERSE")) {
        uint8_t ch = 0; uint16_t val = 0;
        if (!parseByte(next(),board::kChannelCount,ch) || !ch ||
            !parseU16(next(),board::kMaxArgbPixelsPerFrame,val) || !noMore()) return error();
        bool ok = false;
        if (!strcmp(command,"STRIP") && val > 0)
            ok = leds_.configureStrip(ch-1,val,leds_.isReversed(ch-1));
        else if (!strcmp(command,"REVERSE") && val <= 1)
            ok = leds_.configureStrip(ch-1,leds_.pixelCount(ch-1),val != 0);
        if (!ok) { serial_.println(F("ERR STRIP config")); return; }
        serial_.println(F("OK STRIP_SAVED")); return;
    }

    if (!strcmp(command,"FXGROUP?")) {
        uint8_t slot=0;
        if(!parseByte(next(),8,slot)||!slot||!noMore()) return error();
        lightargb::group(serial_, leds_, slot);
        return;
    }
    if (!strcmp(command,"FXGROUP")) {
        const char* op=next();uint8_t slot=0;
        if(!op||!parseByte(next(),8,slot)||!slot) return error();
        bool ok=false;
        if(!strcmp(op,"STOP")&&noMore()) ok=leds_.stopGroup(slot);
        else if(!strcmp(op,"START")&&noMore()) ok=leds_.setGroup(slot,leds_.group(slot),0);
        else if(!strcmp(op,"SAVE")) {
            uint8_t boot=0;
            if(!parseByte(next(),1,boot)||!noMore()) return error();
            ok=leds_.saveGroup(slot,boot!=0);
        } else if(!strcmp(op,"SET")) {
            argbeffects::Group g={};uint16_t fade=0;
            if(!parseByte(next(),argbeffects::kMaxLayout,g.layout)||!parseByte(next(),64,g.gap)||
               !parseU16(next(),10000,fade)||!parseByte(next(),255,g.reverseMask)||
               !parseByte(next(),argbeffects::kPatternCount,g.scene.pattern)||
               !parseByte(next(),255,g.scene.primary[0])||!parseByte(next(),255,g.scene.primary[1])||
               !parseByte(next(),255,g.scene.primary[2])||!parseByte(next(),255,g.scene.secondary[0])||
               !parseByte(next(),255,g.scene.secondary[1])||!parseByte(next(),255,g.scene.secondary[2])||
               !parseByte(next(),10,g.scene.speed)||!parseByte(next(),255,g.scene.brightness)||
               !parseByte(next(),1,g.scene.direction)||!parseByte(next(),8,g.count)||!g.count) return error();
            for(uint8_t i=0;i<g.count;++i) if(!parseByte(next(),8,g.channels[i])) return error();
            for(uint8_t i=0;i<8;++i) if(!parseU16(next(),359,g.rotation[i])) return error();
            if(argbeffects::spatial(g.layout)) {
                for(uint8_t i=0;i<8;++i)
                    if(!parseU16(next(),argbeffects::kCaseWidth-40,g.xy[i][0])||
                       !parseU16(next(),argbeffects::kCaseHeight-40,g.xy[i][1]))return error();
            }
            if(!noMore()) return error();
            ok=leds_.setGroup(slot,g,fade);
        } else return error();
        serial_.println(ok?F("OK FXGROUP"):F("ERR FXGROUP invalid/conflict/NVS"));
        return;
    }
    if (!strcmp(command, "FX?")) {
        uint8_t channel = 0;
        if (!parseByte(next(), board::kChannelCount, channel) || !channel || !noMore())
            return error();
        lightargb::effect(serial_, leds_, channel);
        return;
    }
    if (!strcmp(command, "FX")) {
        char* op = next();
        if (!op) return error();
        for (char* p = op; *p; ++p)
            *p = static_cast<char>(toupper(static_cast<unsigned char>(*p)));
        if (!strcmp(op, "SAVE")) {
#ifdef FANARGB_LIGHT_C6
            if (char* target = next()) {
                uint8_t channel = 0, boot = 0;
                if (!parseByte(target, board::kChannelCount, channel) || !channel ||
                    !parseByte(next(), 1, boot) || !noMore()) return error();
                serial_.println(leds_.saveEffects(channel-1, boot != 0) ? F("OK FX_SAVED") : F("ERR FX NVS"));
                return;
            }
#endif
            if (!noMore() || !leds_.saveEffects()) {
                serial_.println(F("ERR FX NVS")); return;
            }
            serial_.println(F("OK FX_SAVED")); return;
        }
        uint8_t ch = 0;
        if (!parseByte(next(), board::kChannelCount, ch) || !ch) return error();
        --ch;
        bool ok = false;
        if (!strcmp(op, "START") && noMore()) ok = leds_.startEffect(ch);
        else if (!strcmp(op, "STOP") && noMore()) ok = leds_.setOff(ch);
        else if (!strcmp(op, "BOOT")) {
            uint8_t enabled = 0;
            if (!parseByte(next(), 1, enabled) || !noMore()) return error();
            ok = leds_.setEffectBoot(ch, enabled != 0);
        } else if (!strcmp(op, "SET")) {
            argbeffects::Scene cfg = {};
            if (!parseByte(next(), argbeffects::kPatternCount, cfg.pattern) || !cfg.pattern ||
                !parseByte(next(), 255, cfg.primary[0]) ||
                !parseByte(next(), 255, cfg.primary[1]) ||
                !parseByte(next(), 255, cfg.primary[2]) ||
                !parseByte(next(), 255, cfg.secondary[0]) ||
                !parseByte(next(), 255, cfg.secondary[1]) ||
                !parseByte(next(), 255, cfg.secondary[2]) ||
                !parseByte(next(), 10, cfg.speed) || !cfg.speed ||
                !parseByte(next(), 255, cfg.brightness) ||
                !parseByte(next(), 1, cfg.direction) || !noMore()) return error();
            ok = leds_.setEffect(ch, cfg);
        } else return error();
        serial_.println(ok ? F("OK FX") : F("ERR FX invalid"));
        return;
    }
    if (!strcmp(command, "STRIPCFG?")) {
        uint8_t channel = 0;
        if (!parseByte(next(), board::kChannelCount, channel) ||
            channel == 0 || !noMore()) return error();
        lightargb::strip(serial_, leds_, channel);
        return;
    }

    if (!strcmp(command,"ARGBSTATUS")) {
        if (!noMore()) return error();
        lightargb::budget(serial_, leds_);
        return;
    }

    if (strcmp(command, "LED") == 0 || strcmp(command, "ALLLED") == 0) {
        const bool all = (strcmp(command, "ALLLED") == 0);
        uint8_t ch = 0, r = 0, g = 0, b = 0;
        if ((!all && !parseByte(next(), board::kChannelCount, ch)) ||
            !parseByte(next(), 255, r) || !parseByte(next(), 255, g) ||
            !parseByte(next(), 255, b) || !noMore() || (!all && ch == 0)) return error();
        if (all) {
            for (uint8_t i = 0; i < board::kChannelCount; ++i) leds_.setSolid(i, r, g, b);
        } else {
            if (!leds_.setSolid(ch - 1, r, g, b)) return unavailable();
        }
        serial_.println(F("OK"));
        return;
    }
    if (strcmp(command, "LEDCAL") == 0) {
        uint8_t ch = 0, enabled = 0;
        if (!parseByte(next(), board::kChannelCount, ch) || !ch ||
            !parseByte(next(), 1, enabled) || !noMore()) return error();
        if (!leds_.setFirstPixelCalibration(ch-1, enabled != 0, millis())) {
            serial_.println(F("ERR LEDCAL unavailable channel or lighting disabled"));
            return;
        }
        serial_.print(F("OK LEDCAL CH=")); serial_.print(ch);
        serial_.print(F(" ON=")); serial_.println(enabled);
        return;
    }
    if (strcmp(command, "IDENTIFY") == 0) {
        uint8_t ch = 0;
        if (!parseByte(next(), board::kChannelCount, ch) || !ch || !noMore()) return error();
        if (!leds_.identify(ch-1, millis())) {
            serial_.println(F("ERR IDENTIFY unavailable channel"));
            return;
        }
        serial_.print(F("OK IDENTIFY CH=")); serial_.println(ch);
        return;
    }
    if (strcmp(command, "OFF") == 0 || strcmp(command, "RAINBOW") == 0 ||
        strcmp(command, "BRIGHT") == 0) {
        uint8_t ch = 0, value = 0;
        if (!parseByte(next(), board::kChannelCount, ch) || ch == 0) return error();
        if (strcmp(command, "BRIGHT") == 0) {
            if (!parseByte(next(), 255, value) || !noMore()) return error();
            if (!leds_.setBrightness(ch - 1, value)) return unavailable();
        } else {
            if (!noMore()) return error();
            const bool ok = strcmp(command, "OFF") == 0 ? leds_.setOff(ch - 1) : leds_.setRainbow(ch - 1);
            if (!ok) return unavailable();
        }
        serial_.println(F("OK")); return;
    }
    if (strcmp(command, "ALLOFF") == 0) {
        if (!noMore()) return error();
        for (uint8_t i = 0; i < board::kChannelCount; ++i) leds_.setOff(i);
        serial_.println(F("OK")); return;
    }
    serial_.println(F("ERR unknown Light command"));
}

void pollConsole() {
#ifdef FANARGB_LIGHT_C6
    static char line[768]; // One complete atomic eight-channel XYZ command.
#else
    static char line[240]; // 96-byte hex metadata chunks plus framing.
#endif
    static size_t size = 0;
    static bool discard = false;
#ifdef FANARGB_LIGHT_C6
    static bool sawCr = false;
#if ARDUINO_USB_CDC_ON_BOOT
    auto discardCdcSession = [&]() {
        if (!cdcReset.exchange(false) && Serial.isPlugged()) return false;
        lightota::disarmLocal();
        resetRgbSession(false);
        memset(line, 0, size);
        size = 0;
        discard = false;
        sawCr = false;
        // Drain only a bounded snapshot: there may still be bytes from before reset.
        for (int pending = serial_.available(); pending > 0; --pending) serial_.read();
        return true;
    };
    if (discardCdcSession()) return;
#endif
    rgbRx.expire(millis());
#endif
    for (uint16_t budget = 512; budget && serial_.available() > 0; --budget) {
        const int c = serial_.read();
        if (c < 0) continue;
#ifdef FANARGB_LIGHT_C6
        const uint32_t now = millis();
        if (rgbRx.consume(static_cast<uint8_t>(c), size == 0 && !discard, now, rgbSession, leds_,
                          lightnet::usbFrameAccepted)) continue;
#endif
        if (c == '\r') {
#ifdef FANARGB_LIGHT_C6
            sawCr = true;
#endif
            continue;
        }
        if (c == '\n') {
            if (!discard && size) {
                line[size] = '\0';
                handleLine(line);
            }
#ifdef FANARGB_LIGHT_C6
            // Clear provisioning data from the shared RX buffer, including malformed lines.
            memset(line, 0, size);
#endif
            size = 0;
            discard = false;
#ifdef FANARGB_LIGHT_C6
            sawCr = false;
            if (pinRebootPending) return;
#endif
        } else if (!discard) {
            if (
#ifdef FANARGB_LIGHT_C6
                sawCr ||
#endif
                size == sizeof(line) - 1 || (c != '\t' && (c < 32 || c > 126))) {
                discard = true;
                serial_.println(F("ERR malformed or oversized line"));
            } else {
                line[size++] = static_cast<char>(c);
            }
        }
    }
#if defined(FANARGB_LIGHT_C6) && ARDUINO_USB_CDC_ON_BOOT
    // An event may land during a burst: clear any just-completed frame before rendering.
    if (cdcReset.load()) discardCdcSession();
#endif
}
} // namespace

void setup() {
#ifdef FANARGB_LIGHT_C6
    lightota::bootBegin(millis());
    Serial.setRxBufferSize(kUsbRxSize);
#if ARDUINO_USB_CDC_ON_BOOT
    // HWCDC's default 256-byte TX queue is smaller than one ARGBSTATE frame.
    Serial.setTxBufferSize(1024);
#endif
#else
    Serial.setRxBufferSize(512);
#endif
    Serial.begin(921600);
#if defined(FANARGB_LIGHT_C6) && ARDUINO_USB_CDC_ON_BOOT
    Serial.onEvent(ARDUINO_HW_CDC_BUS_RESET_EVENT, onCdcReset);
#endif
#ifdef FANARGB_LIGHT_C6
    pinRebootPending = false;
    lightpins::begin();
    const bool lightingReady = leds_.begin();
    if (!lightingReady) lightpins::disableOutputs();
#if FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
    statusLed.begin(millis(), lightpins::statusLedPin());
#endif
#else
    leds_.begin();
#endif
    metadata_.begin();
#ifdef FANARGB_LIGHT_C3
    probes.begin();
#else
    lightnet::begin();
    lightnet::setMetadata(&metadata_);
    lightota::bootReady(lightingReady && metadata_.ready() && lightpins::storageReady() && lightnet::storageReady());
#endif
}

void loop() {
#ifdef FANARGB_LIGHT_C6
    lightpins::pollPowerSense(millis());
    if (pinRebootPending) {
        if (millis() - pinRebootAt >= 350U) ESP.restart();
        leds_.update(millis()); // Black out all previously assigned strips before reboot.
        delay(1);
        return;
    }
#endif
    pollConsole();
#ifdef FANARGB_LIGHT_C3
    probes.update(millis());
#else
    if (!pinRebootPending) lightnet::poll(leds_);
    if (!pinRebootPending && lightnet::takeRebootRequest(millis())) {
        leds_.flushLastLighting(); pinRebootAt = millis(); pinRebootPending = true;
        lightnet::suspend(leds_); leds_.setLightingEnabled(false);
    }
#endif
    leds_.update(millis()); // must not predate an external frame applied by network polling
#if defined(FANARGB_LIGHT_C6) && FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
    if (!pinRebootPending) statusLed.update(millis(), lightnet::indicatorState());
#endif
#ifdef FANARGB_LIGHT_C6
    if (!pinRebootPending) lightota::bootPoll(millis());
#endif
    delay(1);
}
