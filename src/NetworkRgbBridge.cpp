#include "NetworkRgbBridge.h"
#include "ConfigWire.h"
#include "LanDiscovery.h"
#if defined(ARDUINO_ARCH_ESP32)
#include <esp_system.h>
#endif
#include <stdio.h>
#include <string.h>
#include <initializer_list>

namespace {
constexpr size_t kSettingsSize = 33 + 65;
#if defined(ARDUINO_ARCH_ESP32)
bool radioHasIp() {
    // Arduino 2.0.17 AUTH_EXPIRE can leave WL_CONNECTED cached while it
    // clears STA_HAS_IP_BIT. Do not treat the cached enum alone as a link.
    return WiFi.status() == WL_CONNECTED && (WiFi.getStatusBits() & STA_HAS_IP_BIT) &&
        static_cast<uint32_t>(WiFi.localIP()) != 0;
}
#endif
uint16_t be16(const uint8_t* b) {
    return static_cast<uint16_t>(static_cast<uint16_t>(b[0]) << 8U | b[1]);
}
}

bool NetworkRgbBridge::sacnFrame(const uint8_t* packet, size_t bytes, uint8_t& ch,
                                  const uint8_t*& rgb, uint16_t& pixels) {
    if (!packet || bytes < 129 || bytes > 638 ||
        packet[0] != 0 || packet[1] != 16 ||
        memcmp(packet + 4, "ASC-E1.17\0\0\0", 12) != 0 ||
        packet[18] != 0 || packet[19] != 0 || packet[20] != 0 || packet[21] != 4 ||
        packet[40] != 0 || packet[41] != 0 || packet[42] != 0 || packet[43] != 2 ||
        packet[117] != 2 || packet[118] != 0xA1 ||
        packet[119] != 0 || packet[120] != 0 || packet[121] != 0 || packet[122] != 1 ||
        (packet[112] & 0xC0) != 0 || packet[125] != 0) return false;
    for (const size_t pos : {16U, 38U, 115U}) {
        if (be16(packet + pos) != static_cast<uint16_t>(0x7000U | (bytes - pos))) return false;
    }
    const uint16_t u = be16(packet + 113);
    const uint16_t slots = be16(packet + 123);
    if (u < 1 || u > board::kChannelCount || slots < 4 || slots > 513 ||
        125U + slots != bytes) return false;
    ch = static_cast<uint8_t>(u);
    rgb = packet + 126;
    pixels = static_cast<uint16_t>((bytes - 126) / 3U);
    return pixels > 0 && pixels <= board::kMaxArgbPixelsPerFrame;
}

bool NetworkRgbBridge::ddpFrame(const uint8_t* packet, size_t bytes, uint8_t& ch,
                                 const uint8_t*& rgb, uint16_t& pixels) {
    if (!packet || bytes < 13 || bytes > 522 || (packet[0] & 0xC0) != 0x40 ||
        packet[2] != 1 || packet[3] < 1 || packet[3] > board::kChannelCount ||
        packet[4] || packet[5] || packet[6] || packet[7]) return false;
    const uint16_t length = be16(packet + 8);
    if (length < 3 || length > board::kMaxArgbPixelsPerFrame * 3U ||
        length % 3U || length + 10U != bytes) return false;
    ch = packet[3];
    rgb = packet + 10;
    pixels = length / 3;
    return true;
}

bool NetworkRgbBridge::begin() {
#if defined(ARDUINO_ARCH_ESP32)
    if (!config_.begin("rgbwifi", false)) return false;
    const uint64_t identity = ESP.getEfuseMac();
    snprintf(deviceId_, sizeof(deviceId_), "%04lx%08lx",
             static_cast<unsigned long>((identity >> 32U) & 0xFFFFU),
             static_cast<unsigned long>(identity & 0xFFFFFFFFU));
    WiFi.persistent(false);
    WiFi.setAutoReconnect(false); // recovery_ is the only reconnect owner
    WiFi.onEvent([this](WiFiEvent_t event, WiFiEventInfo_t info) { recordEvent(event, info); });
    uint8_t credentials[kSettingsSize] = {};
    if (config_.getBytesLength("network") == sizeof(credentials) &&
        config_.getBytes("network", credentials, sizeof(credentials)) == sizeof(credentials) &&
        credentials[0] != 0) {
        memcpy(ssid_, credentials, sizeof(ssid_));
        memcpy(password_, credentials + sizeof(ssid_), sizeof(password_));
        if (!memchr(ssid_, 0, sizeof(ssid_)) || !memchr(password_, 0, sizeof(password_))) return false;
        enabled_ = true;
        applyRecovery(recovery_.enable(millis()));
    }
#endif
    return true;
}
#if defined(ARDUINO_ARCH_ESP32)
void NetworkRgbBridge::recordEvent(WiFiEvent_t event, WiFiEventInfo_t info) {
    Event value{millis(), 0, 0};
    switch (event) {
    case ARDUINO_EVENT_WIFI_STA_CONNECTED: value.kind = 1; break;
    case ARDUINO_EVENT_WIFI_STA_GOT_IP: value.kind = 2; break;
    case ARDUINO_EVENT_WIFI_STA_LOST_IP: value.kind = 3; break;
    case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
        value.kind = 4; value.reason = info.wifi_sta_disconnected.reason; break;
    default: return;
    }
    if (!events_.push(value)) eventOverflow_.fetch_add(1, std::memory_order_relaxed);
}
#endif
void NetworkRgbBridge::stopReceivers() {
#if defined(ARDUINO_ARCH_ESP32)
    sacn_.stop();
    ddp_.stop();
#endif
    listening_ = false;
    receiverRetryPending_ = false;
}
void NetworkRgbBridge::applyRecovery(wifi_recovery::Action action) {
#if defined(ARDUINO_ARCH_ESP32)
    if (action == wifi_recovery::Action::Disconnect) {
        stopReceivers();
        WiFi.disconnect(false, false);
    } else if (action == wifi_recovery::Action::Connect && enabled_) {
        WiFi.mode(WIFI_STA);
        WiFi.setAutoReconnect(false);
        // begin starts association; no while(WiFi.status()) or waitForConnect.
        if (WiFi.begin(ssid_, password_) == WL_CONNECT_FAILED)
            recovery_.disconnected(millis(), 0);
    }
#else
    (void)action;
#endif
}
void NetworkRgbBridge::suspendDiscovery() {
#if FANARGB_LAN_OTA
    landiscovery::service().suspend();
#endif
}
bool NetworkRgbBridge::configure(const char* ssid, const char* password) {
    if (!ssid || !password || !ssid[0] || strlen(ssid) > 32 || strlen(password) > 64) return false;
#if defined(ARDUINO_ARCH_ESP32)
    if (enabled_ && !strcmp(ssid_, ssid) && !strcmp(password_, password))
        return true; // identical NVS settings, do not disrupt active sACN/DDP
    uint8_t credentials[kSettingsSize] = {};
    memcpy(credentials, ssid, strlen(ssid));
    memcpy(credentials + sizeof(ssid_), password, strlen(password));
    if (config_.putBytes("network", credentials, sizeof(credentials)) != sizeof(credentials)) return false;
    strncpy(ssid_, ssid, sizeof(ssid_) - 1);
    strncpy(password_, password, sizeof(password_) - 1);
    enabled_ = true;
    stopReceivers();
    applyRecovery(recovery_.replace(millis()));
    return true;
#else
    (void)ssid; (void)password; return false;
#endif
}
bool NetworkRgbBridge::reconnectExisting(const char* ssid) {
#if defined(ARDUINO_ARCH_ESP32)
    // Never keep credentials for a different network without proof that the
    // new SSID uses the old PSK.
    if (!enabled_ || !ssid || strcmp(ssid, ssid_) != 0) return false;
    applyRecovery(recovery_.reconnect(millis())); // KEEP never restarts an in-flight attempt
    return true;
#else
    (void)ssid;
    return false;
#endif
}
bool NetworkRgbBridge::disable() {
#if defined(ARDUINO_ARCH_ESP32)
    if (!enabled_) return true;
    const uint8_t empty[kSettingsSize] = {};
    if (config_.putBytes("network", empty, sizeof(empty)) != sizeof(empty)) return false;
    recovery_.disable();
    stopReceivers();
    suspendDiscovery();
    enabled_ = false;
    WiFi.disconnect(true, false);
    memset(ssid_, 0, sizeof(ssid_));
    memset(password_, 0, sizeof(password_));
    return true;
#else
    return false;
#endif
}
bool NetworkRgbBridge::connected() const {
#if defined(ARDUINO_ARCH_ESP32)
    return enabled_ && recovery_.state() == wifi_recovery::State::Connected && radioHasIp();
#else
    return false;
#endif
}
void NetworkRgbBridge::printConfig(Stream& out) const {
    out.print(F("WIFI_CONFIG ENABLED=")); out.print(enabled_ ? 1 : 0);
    out.print(F(" CONNECTED=")); out.print(connected() ? 1 : 0);
    out.print(F(" SSID_HEX="));
    configwire::printHex(out, ssid_);
    out.print(F(" PASSWORD_SET=")); out.print(password_[0] ? 1 : 0);
    out.print(F(" IP="));
#if defined(ARDUINO_ARCH_ESP32)
    if (connected()) out.print(WiFi.localIP().toString().c_str());
    else out.print(F("-"));
#else
    out.print(F("-"));
#endif
    out.print(F(" STATE=")); out.print(recovery_.name());
    out.print(F(" RSSI="));
#if defined(ARDUINO_ARCH_ESP32)
    out.print(connected() ? WiFi.RSSI() : 0);
#else
    out.print(0);
#endif
    out.print(F(" CHANNEL="));
#if defined(ARDUINO_ARCH_ESP32)
    out.print(connected() ? WiFi.channel() : 0);
#else
    out.print(0);
#endif
    out.print(F(" REASON=")); out.print(recovery_.reason());
    out.print(F(" DROPS=")); out.print(recovery_.drops());
    out.print(F(" ATTEMPTS=")); out.print(recovery_.attempts());
    out.print(F(" UPTIME_MS=")); out.print(millis());
    out.print(F(" RESET="));
#if defined(ARDUINO_ARCH_ESP32)
    out.print(static_cast<unsigned>(esp_reset_reason()));
#else
    out.print(0);
#endif
    out.print(F(" DEVICE_ID=")); out.print(deviceId_);
#if defined(ARDUINO_ARCH_ESP32)
    out.print(F(" EVENT_DROPS=")); out.print(eventOverflow_.load(std::memory_order_relaxed));
#endif
    out.println("");
}
void NetworkRgbBridge::printStatus(Stream& out) const {
    out.print(F("WIFI "));
    if (!enabled_) { out.println(F("disabled")); return; }
    out.print(connected() ? F("connected ") : F("disconnected "));
    out.print(ssid_);
#if defined(ARDUINO_ARCH_ESP32)
    if (connected()) { out.print(F(" ")); out.print(WiFi.localIP().toString().c_str()); }
#endif
    out.println("");
}
void NetworkRgbBridge::update(uint32_t nowMs) {
#if defined(ARDUINO_ARCH_ESP32)
    // Events are copied by the Wi-Fi task; all state changes happen here.
    Event event;
    for (unsigned n = 0; n < 12 && events_.pop(event); ++n) {
        switch (event.kind) {
        case 1: recovery_.associated(event.atMs); break;
        case 2: recovery_.gotIp(event.atMs); break;
        case 3: recovery_.lostIp(event.atMs); break;
        case 4: {
            const auto before = recovery_.state();
            recovery_.disconnected(event.atMs, event.reason);
            if (before != wifi_recovery::State::Disabled && before != wifi_recovery::State::Backoff &&
                recovery_.state() == wifi_recovery::State::Backoff) {
                // Arduino 2.0.17 does one unconditional first-connect retry,
                // even with automatic reconnect off. Cancel it once; the
                // resulting intentional ASSOC_LEAVE event is ignored in BACKOFF.
                applyRecovery(wifi_recovery::Action::Disconnect);
            }
            break;
        }
        }
    }
    // Callback timestamps may be newer than the caller's loop timestamp.
    applyRecovery(recovery_.poll(millis(), radioHasIp()));
#if FANARGB_LAN_OTA
    landiscovery::service().poll(connected(), deviceId_, nowMs);
#endif
    if (!connected()) {
        if (listening_) stopReceivers();
        return;
    }
    if (!listening_) {
        if (receiverRetryPending_ && static_cast<uint32_t>(nowMs - receiverRetryMs_) < 1000U) return;
        receiverRetryMs_ = nowMs;
        receiverRetryPending_ = true;
        if (!sacn_.begin(5568) || !ddp_.begin(4048)) {
            // If one bind succeeded, release it as well before retrying both.
            sacn_.stop(); ddp_.stop();
            return;
        }
        listening_ = true;
        receiverRetryPending_ = false;
    }
    for (uint8_t port = 0; port < 2; ++port) {
        WiFiUDP& udp = port == 0 ? sacn_ : ddp_;
        for (uint8_t frame = 0; frame < 4; ++frame) {
            const int bytes = udp.parsePacket();
            if (bytes <= 0) break;
            if (bytes > static_cast<int>(sizeof(buffer_))) { udp.flush(); continue; }
            if (udp.read(buffer_, bytes) != bytes) continue;
            uint8_t ch = 0; const uint8_t* rgb = nullptr; uint16_t pixels = 0;
            const bool ok = port == 0 ? sacnFrame(buffer_, bytes, ch, rgb, pixels)
                                      : ddpFrame(buffer_, bytes, ch, rgb, pixels);
            if (ok) {
                const uint16_t count = outputs_.pixelCount(ch - 1);
                if (pixels > count) pixels = count;
                if (pixels) outputs_.setPixels(ch - 1, rgb, pixels);
            }
        }
    }
#else
    (void)nowMs;
#endif
}
