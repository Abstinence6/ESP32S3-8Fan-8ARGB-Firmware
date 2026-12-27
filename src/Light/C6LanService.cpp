#include "C6LanService.h"
#include <Arduino.h>
#include "C6Lan.h"
#include "C6LanAuth.h"
#include "C6DirectRgb.h"
#include "C6Network.h"
#include "C6LightingWire.h"
#include "C6SceneWire.h"
#include "MetadataWire.h"
#include "C6Ota.h"
#include "C6PinConfig.h"
#include "C6OtaWire.h"
#include "LightArgbReadback.h"
#include <stdio.h>
#if defined(ARDUINO_ARCH_ESP32) || defined(FANARGB_TEST_C6_IDENTITY)
#include <esp_app_desc.h>
#include <esp_mac.h>
#endif
#ifdef ARDUINO_ARCH_ESP32
#include "LanDiscoveryWorker.h"
#include <ESPmDNS.h>
#endif

namespace lightlan {
namespace {
#if defined(FANARGB_TEST_C6_LAN_PORT) && !defined(ARDUINO_ARCH_ESP32)
Transport transport(FANARGB_TEST_C6_LAN_PORT);
#else
Transport transport;
#endif
struct Link { const char* id = nullptr; char ip[16] = {}; ArgbController* leds = nullptr; } link;
SecureSession secure;
PortableMetadata* metadata;
uint32_t sessionConnection, sessionGeneration;
bool secureRequest, rebootRequested;
uint32_t rebootAt;
char innerCommand[kSecureCommand + 2], innerReply[kSecureReply];
void resetSession() {
    secure.reset();
    memset(innerCommand, 0, sizeof(innerCommand));
    memset(innerReply, 0, sizeof(innerReply));
    if (metadata) metadata->cancelOwner(PortableMetadata::Owner::Lan);
    if (link.leds) {
        c6lighting::releaseInputs(*link.leds, true);
#if defined(ARDUINO_ARCH_ESP32) || defined(FANARGB_TEST_C6_RGB_SOCKET)
        lightrgb::releaseClaim(*link.leds, sessionConnection);
#endif
    }
    lightota::disarmSecure();
    sessionConnection = 0; secureRequest = false;
}
#ifdef ARDUINO_ARCH_ESP32
landiscovery::Mailbox discovery;
TaskHandle_t discoveryTask = nullptr;
uint32_t lastDiscoveryAttempt;
bool triedDiscovery;

struct Advertiser {
    bool begin() { return mdns_init() == ESP_OK; }
    bool hostname(const char* name) { return mdns_hostname_set(name) == ESP_OK; }
    bool advertise(const landiscovery::Config& config) {
        char name[24];
        snprintf(name, sizeof(name), "fanargb-%s", config.id);
        mdns_txt_item_t text[] = {{"id", config.id}, {"api", "2"}, {"target", config.target},
                                 {"version", config.version}, {"web_port", "0"}, {"ota_port", "0"}};
        return mdns_service_add(name, "_fanargb", "_tcp", kPort, text, sizeof(text)/sizeof(text[0])) == ESP_OK;
    }
    void end() { mdns_free(); }
};
void runDiscovery(void*) {
    Advertiser adapter;
    landiscovery::Worker<Advertiser> worker(discovery, adapter);
    for (;;) {
        worker.step(millis());
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}
#endif

size_t print(char* out, size_t cap, const char* text) {
    const int n = snprintf(out, cap, "%s", text);
    return n >= 0 && size_t(n) < cap ? size_t(n) : cap + 1;
}

template<class... Args>
size_t print(char* out, size_t cap, const char* format, Args... args) {
    const int n = snprintf(out, cap, format, args...);
    return n >= 0 && size_t(n) < cap ? size_t(n) : cap + 1;
}

class Reply : public Stream {
public:
    Reply(char* out, size_t cap) : out_(out), cap_(cap) {}
    int available() override { return 0; }
    int read() override { return -1; }
#ifdef ARDUINO_ARCH_ESP32
    int peek() override { return -1; }
    size_t write(uint8_t byte) override { return write(&byte, 1); }
#else
    void emit(const std::string& text) override {
        // Host mock Print emits LF; on the ESP Print already emits CRLF.
        const std::string& bytes = text == "\n" ? "\r\n" : text;
        write(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    }
#endif
    size_t write(const uint8_t* bytes, size_t count) override {
        if (size_ > cap_ || count > cap_ - size_) { size_ = cap_ + 1; return 0; }
        memcpy(out_ + size_, bytes, count);
        size_ += count;
        return count;
    }
    size_t size() const { return size_; }
private:
    char* out_;
    size_t cap_, size_ = 0;
};

bool foreignStream(ArgbController& lights, uint8_t ch) {
    bool streamed = lights.getMode(ch) == ArgbController::Mode::External;
#if defined(ARDUINO_ARCH_ESP32) || defined(FANARGB_TEST_C6_RGB_SOCKET)
    streamed = streamed || lightrgb::owns(ch);
    if (secureRequest && (lightrgb::claimedBy(sessionConnection) & (1U << ch))) return false;
#endif
    return streamed;
}
void finishNative(ArgbController& lights, unsigned targets) {
#if defined(ARDUINO_ARCH_ESP32) || defined(FANARGB_TEST_C6_RGB_SOCKET)
    if (secureRequest) for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        if ((targets & (1U << ch)) && lights.getMode(ch) != ArgbController::Mode::External)
            lightrgb::releaseClaim(lights, sessionConnection, 1U << ch);
#else
    (void)lights; (void)targets;
#endif
}
size_t managedVersion(char* out, size_t cap, unsigned mask) {
    char mac[13] = {}, elf[65] = {};
    snprintf(mac, sizeof(mac), "%s", link.id);
    memset(elf, '0', 64);
#if defined(ARDUINO_ARCH_ESP32) || defined(FANARGB_TEST_C6_IDENTITY)
    uint8_t factory[6];
    if (esp_read_mac(factory, ESP_MAC_EFUSE_FACTORY) != ESP_OK) return print(out, cap, "ERR LAN identity\r\n");
    snprintf(mac, sizeof(mac), "%02x%02x%02x%02x%02x%02x", factory[0],factory[1],factory[2],factory[3],factory[4],factory[5]);
    const auto* hash = esp_app_get_description()->app_elf_sha256;
    for (unsigned i = 0; i < 32; ++i) snprintf(elf+2*i, 3, "%02x", hash[i]);
#endif
    return print(out, cap, "FW VERSION=13 SERIAL=8 TARGET=ESP32C6_LIGHT USB="
#if ARDUINO_USB_CDC_ON_BOOT
                 "CDC"
#else
                 "UART"
#endif
                 " USB_MAC=%s USB_ELF=%s DEVICE_ID=%s LAN_API=2 LAN_AUTH=1 LAN_PAIRED=1 LAN_MAX=2048 LAN_MGMT=1 ARGB_STATE=1 ARGB_RGB=1 FANMASK=0 ARGBMASK=%u PC_POWER=1 OTA_LAN=1 LIGHT_CTL=1 FX=1 FXSAVE=1 FXGROUP=1 FXLAYOUT=%u FXMAX=%u IDENTIFY=1 LEDCAL=1 PINCFG=1 PC_GPIO=1 PC_PULSE=1 PC_FORCE_MS=5000 PC_STATE=1 META_NVS=1 RGBBUDGET=1 RFX=1 AUDIO=1 NETCFG=1 NET_RX=1 NET_RX_PERSIST=1 OTA=1 AUTO_FX=1 FAN_GEOMETRY=1 PC_HEARTBEAT=1 PC_TIMEOUT_MS=30000 PC_POLICY=1 HOST_STATE=1 STREAM_RESTORE=1 PC_PROBE=1 LED_FRAME=1 SPATIAL3D=1 SPATIAL3D_TX=1"
#ifdef ARDUINO_ARCH_ESP32
                 " BOOT_HEALTH=1"
#endif
#if FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
                 " STATUS_LED=1 STATUS_GPIO=1"
#endif
                 " RELEASE=%lu\r\n", mac, elf, link.id, mask, unsigned(argbeffects::kMaxLayout),
                 unsigned(argbeffects::kPatternCount), static_cast<unsigned long>(lightota::kIdentity.version));
}
size_t handle(Request request, char* out, size_t cap) {
    auto& lights = *link.leds;
    const uint8_t ch = request.channel ? request.channel - 1 : 0;
    Reply reply(out, cap);
    size_t n = 0;
    unsigned mask = 0;
    switch (request.verb) {
    case Verb::Rejected: return print(out, cap, "ERR LAN route\r\n");
    case Verb::Ping: return print(out, cap, "PONG 5\r\n"); // unlike USB PING, no side effects
    case Verb::Version:
        for (uint8_t i = 0; i < board::kChannelCount; ++i)
            if (lights.pixelCount(i)) mask |= 1U << i;
        if (secureRequest) return managedVersion(out, cap, mask);
        return print(out, cap, "FW VERSION=13 SERIAL=8 TARGET=%s DEVICE_ID=%s LAN_API=2 ARGB_STATE=1 FANMASK=0 ARGBMASK=%u PC_POWER=0 OTA_LAN=0 LIGHT_CTL=1 FX=1 FXSAVE=1 FXGROUP=1 FXLAYOUT=%u FXMAX=%u IDENTIFY=1 LEDCAL=1 PINCFG=1 PC_GPIO=1 AUTO_FX=1 FAN_GEOMETRY=1 PC_HEARTBEAT=1 PC_TIMEOUT_MS=30000"
#if FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
                     " STATUS_GPIO=1"
#endif
                     " LAN_AUTH=1 LAN_PAIRED=%u LAN_MAX=2048 LAN_MGMT=1 PC_POLICY=1 HOST_STATE=1 STREAM_RESTORE=1 PC_PROBE=1 LED_FRAME=1 SPATIAL3D=1 SPATIAL3D_TX=1"
#ifdef ARDUINO_ARCH_ESP32
                     " BOOT_HEALTH=1"
#endif
                     " RELEASE=%lu\r\n",
                     lightota::kIdentity.target, link.id, mask, unsigned(argbeffects::kMaxLayout),
                     unsigned(argbeffects::kPatternCount), unsigned(authPaired()), static_cast<unsigned long>(lightota::kIdentity.version));
    case Verb::Wifi:
        if (secureRequest) { char args[] = "CONFIG?"; char* rest = args; lightnet::console("WIFI", rest, reply, true); return reply.size(); }
        return print(out, cap, "WIFI_CONFIG ENABLED=1 CONNECTED=1 IP=%s DEVICE_ID=%s\r\n", link.ip, link.id);
    case Verb::Counts:
        n = print(out, cap, "LEDCOUNTS");
        for (uint8_t i = 0; i < board::kChannelCount && n < cap; ++i)
            n += print(out + n, cap - n, " %u", unsigned(lights.pixelCount(i)));
        return n < cap ? n + print(out + n, cap - n, "\r\n") : cap + 1;
    case Verb::ArgbState:
        for (uint8_t i = 0; i < board::kChannelCount && n < cap; ++i) {
            char rgb[20] = {};
            uint8_t r, g, b;
            if (lights.solidColor(i, r, g, b)) snprintf(rgb, sizeof(rgb), " RGB=%u,%u,%u", unsigned(r), unsigned(g), unsigned(b));
            n += print(out + n, cap - n, "ARGBZONE CH=%u MODE=%u BRIGHT=%u LEDS=%u GROUP=%u%s\r\n", unsigned(i + 1),
                       unsigned(lights.getMode(i)), unsigned(lights.getBrightness(i)), unsigned(lights.pixelCount(i)),
                       unsigned(lights.groupOwner(i)), rgb);
        }
        return n < cap ? n + print(out + n, cap - n, "ARGBSTATE_END\r\n") : cap + 1;
    case Verb::PowerStatus:
        if (secureRequest) { char args[] = "STATUS"; char* rest = args; lightpins::powerConsole(rest, reply); return reply.size(); }
        return print(out, cap, "PC disabled BUSY=0 PWR_LED_LEVEL=%s\r\n", lightpins::powerLedLevel());
    case Verb::PcHeartbeat:
        if (authPaired() && !secureRequest) return print(out,cap,"ERR LAN authentication required\r\n");
        if (lightota::busy() || rebootRequested || lightpins::restartPending()) return print(out,cap,"ERR LAN busy\r\n");
        lights.pcHeartbeat(millis(),lightpresence::Signal::Lan);
        return print(out,cap,"OK PCHEARTBEAT\r\n");
    case Verb::PcPresenceRead:
        lightargb::pcPresence(reply,lights,millis());
        return reply.size();
    case Verb::FxRead: lightargb::effect(reply, lights, request.channel); return reply.size();
    case Verb::GroupRead: lightargb::group(reply, lights, request.channel); return reply.size();
    case Verb::StripRead: lightargb::strip(reply, lights, request.channel); return reply.size();
    case Verb::FanRead:
        if(!lights.pixelCount(ch)) return print(out,cap,"ERR LAN ARGB unavailable\r\n");
        lightargb::fanLeds(reply,lights,request.channel); return reply.size();
    case Verb::BudgetRead: lightargb::budget(reply, lights); return reply.size();
    case Verb::PinsRead: lightpins::readStatus(reply, true); return reply.size();
    case Verb::PinsReadAll:
#if FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
        lightpins::readStatus(reply, true, true); return reply.size();
#else
        return print(out, cap, "ERR LAN route\r\n");
#endif
    default: break;
    }
    if (authPaired() && !secureRequest) return print(out,cap,"ERR LAN authentication required\r\n");
    if (lightota::busy() || rebootRequested) return print(out, cap, "ERR LAN OTA busy\r\n");
    if (lightpins::restartPending()) return print(out, cap, "ERR LAN GPIO pending\r\n");
    unsigned targets = request.channel ? (1U << ch) : 0xffU;
    switch (request.verb) {
    case Verb::GroupSet:
    case Verb::GroupStart: {
        const auto& group = request.verb == Verb::GroupSet ? request.group : lights.group(request.channel);
        targets = lights.groupActiveMask(request.channel);
        for (uint8_t i = 0; i < group.count; ++i) {
            const auto member = group.channels[i] - 1;
            if (!lights.pixelCount(member)) return print(out, cap, "ERR LAN ARGB unavailable\r\n");
            targets |= 1U << member;
        }
        break;
    }
    case Verb::GroupStop: targets = lights.groupActiveMask(request.channel); break;
    case Verb::GroupSave: targets = 0; break; // saves the group draft, not external pixels
    default: break;
    }
    for (uint8_t i = 0; i < board::kChannelCount; ++i) {
        if (!(targets & (1U << i))) continue;
        if (foreignStream(lights, i)) return print(out, cap, "ERR LAN ARGB streamed\r\n");
    }
    const char* ack = "OK";
    bool changed = false;
    switch (request.verb) {
    case Verb::Color: changed = lights.setSolid(ch, request.r, request.g, request.b); break;
    case Verb::Off: changed = lights.setOff(ch); break;
    case Verb::Rainbow: changed = lights.setRainbow(ch); break;
    case Verb::Bright: changed = lights.setBrightness(ch, request.value); break;
    case Verb::FxSet: changed = lights.setEffect(ch, request.group.scene); ack = "OK FX"; break;
    case Verb::FxSave: changed = lights.saveEffects(ch, request.value); ack = "OK FX_SAVED"; break;
    case Verb::GroupSet:
        changed = lights.setGroup(request.channel, request.group, request.value); ack = "OK FXGROUP"; break;
    case Verb::GroupStart:
        changed = lights.setGroup(request.channel, lights.group(request.channel)); ack = "OK FXGROUP"; break;
    case Verb::GroupStop: changed = lights.stopGroup(request.channel); ack = "OK FXGROUP"; break;
    case Verb::GroupSave: changed = lights.saveGroup(request.channel, request.value); ack = "OK FXGROUP"; break;
    case Verb::StripCount:
    case Verb::Reverse:
        if (lightpins::restartPending()) return print(out, cap, "ERR LAN GPIO pending\r\n");
        changed = request.verb == Verb::StripCount ? lights.configureStrip(ch, request.value, lights.isReversed(ch)) :
                                                    lights.configureStrip(ch, lights.pixelCount(ch), request.value);
        ack = "OK STRIP_SAVED";
        break;
    case Verb::FanSet:
        if (lightpins::restartPending()) return print(out, cap, "ERR LAN GPIO pending\r\n");
        changed=lights.configureFanLeds(ch,request.fan.ring,request.fan.hub);
        ack="OK FANLED";
        break;
    case Verb::Identify:
        if (lights.identify(ch, millis())) return print(out, cap, "OK IDENTIFY CH=%u\r\n", unsigned(request.channel));
        break;
    case Verb::Calibrate:
        if (lights.setFirstPixelCalibration(ch, request.value, millis()))
            return print(out, cap, "OK LEDCAL CH=%u ON=%u\r\n", unsigned(request.channel), unsigned(request.value));
        break;
    case Verb::AllColor:
    case Verb::AllOff:
        for (uint8_t i = 0; i < board::kChannelCount; ++i) {
            const bool ok = request.verb == Verb::AllOff ? lights.setOff(i) : lights.setSolid(i, request.r, request.g, request.b);
            changed |= ok;
        }
        break;
    default: break;
    }
    if (changed) finishNative(lights, targets);
    return changed ? print(out, cap, "%s\r\n", ack) : print(out, cap, "ERR LAN operation refused\r\n");
}

enum class Managed { None, Metadata, Lighting, Scene, Pins, Network, Power, Stream, BootHealth };
Managed managed(const char* command) {
    if (!strcmp(command,"BOOTHEALTH?")) return Managed::BootHealth;
    if (!strcmp(command,"META") || !strcmp(command,"META?")) return Managed::Metadata;
    if (!strcmp(command,"RVAL") || !strcmp(command,"RFX") || !strcmp(command,"RFX?") ||
        !strcmp(command,"AUDIO") || !strcmp(command,"AUDIOCFG") || !strcmp(command,"AUDIOCFG?") ||
        !strcmp(command,"RGBBUDGET")) return Managed::Lighting;
    if (!strcmp(command,"LEDFRAME?") || !strcmp(command,"PCPOLICY") || !strcmp(command,"PCPOLICY?") || !strcmp(command,"PCHOST") ||
        !strcmp(command,"PCHOST?") || !strcmp(command,"SPATIAL3D") || !strcmp(command,"SPATIAL3D?")) return Managed::Scene;
    if (!strcmp(command,"PINCFG") || !strcmp(command,"PINCFG?") || !strcmp(command,"PCSTATE") ||
        !strcmp(command,"PCSTATE?")) return Managed::Pins;
    if (!strcmp(command,"WIFI") || !strcmp(command,"MQTT") || !strcmp(command,"LAN") || !strcmp(command,"LAN?") ||
        !strcmp(command,"RGBNET") || !strcmp(command,"RGBNET?") || !strcmp(command,"RXSTORE?") ||
        !strcmp(command,"OTA") || !strcmp(command,"OTA?")) return Managed::Network;
    if (!strcmp(command,"PC")) return Managed::Power;
    if (!strcmp(command,"RGBSTREAM") || !strcmp(command,"RGBSTREAM?")) return Managed::Stream;
    return Managed::None;
}
bool parseWord(const char* text, uint16_t maximum, uint16_t& out) {
    uint32_t value;
    if (!metadatawire::number(text, maximum, value)) return false;
    out = uint16_t(value); return true;
}
bool parseByte(const char* text, uint8_t maximum, uint8_t& out) {
    uint16_t value;
    if (!parseWord(text, maximum, value)) return false;
    out = uint8_t(value); return true;
}
size_t handleManaged(char* line, char* out, size_t cap) {
    char* rest = nullptr;
    char* command = strtok_r(line, " ", &rest);
    if (!command) return print(out, cap, "ERR LAN route\r\n");
    for (char* c = command; *c; ++c) if (*c >= 'a' && *c <= 'z') *c -= 'a'-'A';
    const auto route = managed(command);
    if (route == Managed::None) return print(out, cap, "ERR LAN route\r\n");
    // Only these bounded typed command families enter shared handlers.
    // No arbitrary USB-console forwarding is available over the network.
    char peek[kSecureCommand + 1]; snprintf(peek, sizeof(peek), "%s", rest ? rest : "");
    char* peekRest = nullptr;
    const char* operation = strtok_r(peek, " ", &peekRest);
    const bool query = command[strlen(command)-1] == '?' || (operation &&
        (!strcmp(operation,"CONFIG?") || !strcmp(operation,"STATUS") || !strcmp(operation,"FULL?") ||
         !strcmp(operation,"ALL?") || (route == Managed::Metadata && !strcmp(operation,"READ")) ||
         (!strcmp(command,"SPATIAL3D") && !strcmp(operation,"SNAPSHOT"))));
    const bool disarm = route == Managed::Network && !strcmp(command,"OTA") && operation && !strcmp(operation,"DISARM");
    if (!query && !disarm && (lightota::busy() || rebootRequested)) return print(out, cap, "ERR LAN OTA busy\r\n");
    if (!query && !disarm && route != Managed::Pins && lightpins::restartPending()) return print(out, cap, "ERR LAN GPIO pending\r\n");
    Reply reply(out, cap);
    auto next = [&] { return strtok_r(nullptr, " ", &rest); };
    auto end = [&] { return next() == nullptr; };
    auto& lights = *link.leds;
    switch (route) {
    case Managed::BootHealth:
        if (!end()) reply.println("ERR arguments");
        else lightota::bootStatus(reply, millis());
        break;
    case Managed::Metadata: {
        if (!metadata) return print(out, cap, "ERR META unavailable\r\n");
        char response[metadatawire::ResponseCapacity];
        metadatawire::execute(*metadata, command, rest, millis(), PortableMetadata::Owner::Lan, response);
        reply.println(response); break;
    }
    case Managed::Lighting: {
        uint8_t channel = 0;
        if (!query && (!strcmp(command,"RFX") || !strcmp(command,"AUDIOCFG"))) {
            const char* value = strtok_r(nullptr, " ", &peekRest);
            if (!parseByte(value, board::kChannelCount, channel) || !channel) return print(out, cap, "ERR arguments\r\n");
            if (foreignStream(lights, channel-1)) return print(out, cap, "ERR LAN ARGB streamed\r\n");
        }
        c6lighting::run(command, reply, lights, next, end, parseByte, parseWord, true, true);
        if (channel && reply.size() >= 3 && !memcmp(out,"OK ",3)) finishNative(lights, 1U << (channel-1));
        break;
    }
    case Managed::Scene:
        c6scene::run(command, reply, lights, next, end); break;
    case Managed::Pins:
        if (lightpins::console(command, rest, reply)) { rebootRequested = true; rebootAt = millis(); }
        break;
    case Managed::Network:
        if (!strcmp(command,"OTA") && operation && !strcmp(operation,"ARMSEC")) {
            next(); const char* size = next(); const char* hash = next();
            reply.println(end() && !lightpins::pcPowerStatus().busy && lightota::armSecure(millis(), true, transport.peerAddress(), size, hash) ?
                          "OK OTA_SECURE_ARMED" : "ERR OTA secure not ready");
        } else if (!strcmp(command,"OTA") && operation && !strcmp(operation,"ARMLOCAL"))
            reply.println("ERR OTA USB only");
        else if (!lightnet::console(command, rest, reply, true)) reply.println("ERR LAN route");
        break;
    case Managed::Power: {
        const char* op = next();
        if (!op || !end()) return print(out, cap, "ERR PC arguments\r\n");
        lightpower::Command desired;
        if (!strcmp(op,"ON")) desired = lightpower::Command::On;
        else if (!strcmp(op,"OFF")) desired = lightpower::Command::Off;
        else if (!strcmp(op,"FORCE")) desired = lightpower::Command::ForceOff;
        else if (!strcmp(op,"PRESS")) {
            const auto state = lightpins::pcPowerStatus().state;
            if (state == lightpower::State::Unknown) return print(out,cap,"ERR PC unavailable\r\n");
            desired = state == lightpower::State::On ? lightpower::Command::Off : lightpower::Command::On;
        } else return print(out,cap,"ERR PC arguments\r\n");
        const auto result = lightpins::requestPcPower(desired);
        if (result == lightpower::Result::Started) reply.println("OK PC_PULSE");
        else if (result == lightpower::Result::NoChange) reply.println("OK PC_NO_CHANGE");
        else if (result == lightpower::Result::Busy || result == lightpower::Result::Repeated) reply.println("ERR PC busy");
        else reply.println("ERR PC unavailable");
        break;
    }
    case Managed::Stream: {
#if defined(ARDUINO_ARCH_ESP32) || defined(FANARGB_TEST_C6_RGB_SOCKET)
        if (!strcmp(command,"RGBSTREAM?")) {
            if (!end()) return print(out,cap,"ERR RGBSTREAM arguments\r\n");
            const auto mask = lightrgb::claimedBy(sessionConnection);
            return print(out,cap,"RGBSTREAM MASK=%u OWNED=%u\r\n",unsigned(mask),unsigned(mask != 0));
        }
        const char* op = next(); uint8_t mask = 0;
        if (!op || !parseByte(next(),255,mask) || !mask || !end()) return print(out,cap,"ERR RGBSTREAM arguments\r\n");
        if (!strcmp(op,"CLAIM")) {
            if (!lightrgb::claim(lights,transport.peerAddress(),sessionConnection,mask)) return print(out,cap,"ERR RGBSTREAM busy\r\n");
        } else if (!strcmp(op,"RELEASE")) lightrgb::releaseClaim(lights,sessionConnection,mask);
        else return print(out,cap,"ERR RGBSTREAM arguments\r\n");
        reply.println("OK RGBSTREAM");
#else
        reply.println("ERR RGBSTREAM unavailable");
#endif
        break;
    }
    default: return print(out,cap,"ERR LAN route\r\n");
    }
    return reply.size();
}
size_t handleRaw(const uint8_t* bytes, size_t count, char* out, size_t cap) {
    if (sessionConnection != transport.connectionId()) {
        resetSession(); sessionConnection = transport.connectionId();
    }
    if (!secure.started()) {
        constexpr char begin[] = "LANSEC BEGIN ";
        if (count >= sizeof(begin)-1 && !memcmp(bytes,begin,sizeof(begin)-1)) {
            if (count != sizeof(begin)-1+32+1 || bytes[count-1] != '\n') return cap+1;
            char nonce[33]; memcpy(nonce,bytes+sizeof(begin)-1,32); nonce[32] = 0;
            size_t size = 0;
            return secure.start(link.id,nonce,out,cap,size) ? size : cap+1;
        }
        return handle(parseRequest(bytes,count),out,cap);
    }
    size_t countPlain = 0;
    if (!secure.decrypt(bytes,count,innerCommand,countPlain)) return cap+1;
    size_t replySize = 0;
    if (!secure.confirmed()) {
        if (strcmp(innerCommand,"LANSEC CONFIRM")) return cap+1;
        secure.confirm();
        replySize = print(innerReply,sizeof(innerReply),"OK LANSEC\r\n");
    } else {
        innerCommand[countPlain] = '\n';
        const auto request = parseRequest(reinterpret_cast<const uint8_t*>(innerCommand),countPlain+1);
        innerCommand[countPlain] = 0;
        secureRequest = true;
        replySize = request.verb == Verb::Rejected ? handleManaged(innerCommand,innerReply,sizeof(innerReply)) :
                                                    handle(request,innerReply,sizeof(innerReply));
        secureRequest = false;
    }
    size_t size = 0;
    const bool ok = replySize <= sizeof(innerReply) && secure.encrypt(innerReply,replySize,out,cap,size);
    memset(innerCommand,0,sizeof(innerCommand)); memset(innerReply,0,sizeof(innerReply));
    return ok ? size : cap+1;
}
}

void poll(ArgbController& leds, const char* deviceId, uint32_t now, uint32_t local, uint32_t mask) {
    if (!deviceId || strlen(deviceId) != 12 || !local) return suspend();
    if (sessionGeneration != authGeneration()) {
        suspend(); sessionGeneration = authGeneration();
    }
    link.id = deviceId;
    // Arduino's IPv4 storage and lwIP sockaddr use the same network byte order.
    const auto* bytes = reinterpret_cast<const uint8_t*>(&local);
    snprintf(link.ip, sizeof(link.ip), "%u.%u.%u.%u", unsigned(bytes[0]), unsigned(bytes[1]), unsigned(bytes[2]), unsigned(bytes[3]));
    link.leds = &leds;
#if defined(ARDUINO_ARCH_ESP32) || defined(FANARGB_TEST_C6_RGB_SOCKET)
    lightrgb::requireLease(leds,authPaired());
#endif
    transport.otaWindow(lightota::busy());
    transport.pollRaw(now, local, mask, handleRaw);
    if (!transport.connected()) resetSession();
#ifdef ARDUINO_ARCH_ESP32
    landiscovery::Config config;
    if (transport.listening()) {
        if (!discoveryTask && (!triedDiscovery || now - lastDiscoveryAttempt >= 5000U)) {
            triedDiscovery = true;
            lastDiscoveryAttempt = now;
            xTaskCreate(runDiscovery, "c6-mdns", 6144, nullptr, 1, &discoveryTask);
        }
        config.enabled = true;
        snprintf(config.id, sizeof(config.id), "%s", deviceId);
        snprintf(config.target, sizeof(config.target), "%s", lightota::kIdentity.target);
        snprintf(config.version, sizeof(config.version), "%u", unsigned(lightota::kIdentity.version));
    }
    discovery.configure(config);
#endif
}
void suspend() {
    transport.suspend();
    resetSession();
#ifdef ARDUINO_ARCH_ESP32
    discovery.configure({});
#endif
}
void setMetadata(PortableMetadata* value) { metadata = value; }
bool takeRebootRequest(uint32_t now) {
    if (!rebootRequested || now - rebootAt < 250U) return false;
    rebootRequested = false; return true;
}
void status(Stream& out, bool ready, bool enabled, const char* ip) {
    out.print(F("LAN READY=")); out.print(ready ? 1 : 0);
    out.print(F(" ENABLED=")); out.print(enabled ? 1 : 0);
    out.print(F(" AUTH=1 PAIRED=")); out.print(authPaired() ? 1 : 0);
    out.print(F(" API=2 ACTIVE=")); out.print(transport.active() ? 1 : 0);
    out.print(F(" IP=")); out.print(ip);
    out.println(F(" PORT=8766"));
}
}
