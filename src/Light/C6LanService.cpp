#include "C6LanService.h"
#include <Arduino.h>
#include "C6Lan.h"
#include "C6DirectRgb.h"
#include "C6Ota.h"
#include "C6PinConfig.h"
#include "C6OtaWire.h"
#include "LightArgbReadback.h"
#include <stdio.h>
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
        return print(out, cap, "FW VERSION=13 SERIAL=8 TARGET=%s DEVICE_ID=%s LAN_API=2 ARGB_STATE=1 FANMASK=0 ARGBMASK=%u PC_POWER=0 OTA_LAN=0 LIGHT_CTL=1 FX=1 FXSAVE=1 FXGROUP=1 FXLAYOUT=%u FXMAX=%u IDENTIFY=1 LEDCAL=1 PINCFG=1 PC_GPIO=1 AUTO_FX=1 FAN_GEOMETRY=1 PC_HEARTBEAT=1 PC_TIMEOUT_MS=30000"
#if FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
                     " STATUS_GPIO=1"
#endif
                     " RELEASE=%lu\r\n",
                     lightota::kIdentity.target, link.id, mask, unsigned(argbeffects::kMaxLayout),
                     unsigned(argbeffects::kPatternCount), static_cast<unsigned long>(lightota::kIdentity.version));
    case Verb::Wifi:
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
    case Verb::PowerStatus: return print(out, cap, "PC disabled BUSY=0 PWR_LED_LEVEL=%s\r\n", lightpins::powerLedLevel());
    case Verb::PcHeartbeat:
        lights.pcHeartbeat(millis());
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
    if (lightota::busy()) return print(out, cap, "ERR LAN OTA busy\r\n");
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
        bool streamed = lights.getMode(i) == ArgbController::Mode::External;
#if defined(ARDUINO_ARCH_ESP32) || defined(FANARGB_TEST_C6_RGB_SOCKET)
        streamed = streamed || lightrgb::owns(i);
#endif
        if (streamed) return print(out, cap, "ERR LAN ARGB streamed\r\n");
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
    return changed ? print(out, cap, "%s\r\n", ack) : print(out, cap, "ERR LAN operation refused\r\n");
}
}

void poll(ArgbController& leds, const char* deviceId, uint32_t now, uint32_t local, uint32_t mask) {
    if (!deviceId || strlen(deviceId) != 12 || !local || lightota::busy()) return suspend();
    link.id = deviceId;
    // Arduino's IPv4 storage and lwIP sockaddr use the same network byte order.
    const auto* bytes = reinterpret_cast<const uint8_t*>(&local);
    snprintf(link.ip, sizeof(link.ip), "%u.%u.%u.%u", unsigned(bytes[0]), unsigned(bytes[1]), unsigned(bytes[2]), unsigned(bytes[3]));
    link.leds = &leds;
    transport.poll(now, local, mask, handle);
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
#ifdef ARDUINO_ARCH_ESP32
    discovery.configure({});
#endif
}
void status(Stream& out, bool ready, bool enabled, const char* ip) {
    out.print(F("LAN READY=")); out.print(ready ? 1 : 0);
    out.print(F(" ENABLED=")); out.print(enabled ? 1 : 0);
    out.print(F(" AUTH=0 API=2 ACTIVE=")); out.print(transport.active() ? 1 : 0);
    out.print(F(" IP=")); out.print(ip);
    out.println(F(" PORT=8766"));
}
}
