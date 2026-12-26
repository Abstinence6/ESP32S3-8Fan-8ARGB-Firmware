#include "C6Network.h"
#include "ReceiverSettings.h"
#include "Arduino.h"
#include "Preferences.h"
#include "ConfigWire.h"
#include "MetadataWire.h"
#include "LightPins.h"
#include "C6Ota.h"
#include "C6LanAuth.h"
#include "C6PinConfig.h"
#ifdef ARDUINO_ARCH_ESP32
#include <WiFi.h>
#include <esp_mac.h>
#include <atomic>
#include "C6Lan.h"
#include "C6LanService.h"
#include "C6DirectRgb.h"
#include "LightMqtt.h"
#include "C6PcPing.h"
#endif

namespace lightnet {
namespace {
struct Settings {
    uint32_t format = 0x43364e01;
    char ssid[33] = {}, psk[65] = {};
    char host[64] = {}, user[32] = {}, password[64] = {};
    uint16_t port = 1883;
    uint8_t mqtt = 0, discovery = 0;
    uint8_t publisher[65] = {};
};
Settings settings;
Preferences nvs;
bool ready;
#ifdef ARDUINO_ARCH_ESP32
bool saveReceiver(const char* key, bool enabled) {
    return receiver_settings::save(nvs, ready, key, enabled);
}
#endif
char base[40] = "fanargb-c6-000000000000";
#ifdef ARDUINO_ARCH_ESP32
LightMqtt mqtt;
PcPing pcPing;
bool wifiStarted;
bool wifiEventsRegistered;
uint32_t wifiAttempt;
char deviceId[13];
bool lanEnabled, rgbEnabled;
bool deferredWifiStop, deferredLanStop;
uint32_t wifiStopAt, lanStopAt;
ArgbController* outputs;
std::atomic<uint32_t> lostLink{0};
uint32_t seenLink;
void stopWifi() {
    if (outputs) suspend(*outputs);
    lightota::disarm();
    if (!wifiStarted) return;
    mqtt.updateLink(false, settings, base);
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(true, false);
    WiFi.mode(WIFI_OFF);
    wifiStarted = false;
}
bool connected() { return wifiStarted && WiFi.status() == WL_CONNECTED && uint32_t(WiFi.localIP()) != 0; }
bool stationReady() { return connected() && WiFi.isConnected(); }
bool mqttConnected() { return connected() && mqtt.connected(); }
void printIp(Stream& out) { out.print(connected() ? WiFi.localIP().toString().c_str() : "-"); }
#else
void stopWifi() { lightota::disarm(); }
bool connected() { return false; }
bool mqttConnected() { return false; }
void printIp(Stream& out) { out.print("-"); }
#endif

template<size_t N> bool terminated(const char (&text)[N]) { return memchr(text, 0, N) != nullptr; }
bool brokerHost(const char* host) {
    if (!host || !*host || strlen(host) >= sizeof(settings.host)) return false;
    for (; *host; ++host) {
        const char c = *host;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.')) return false;
    }
    return true;
}
bool wifiPassword(const char* psk) {
    const size_t n = strlen(psk);
    if (!n) return true;
    if (n < 8 || n > 64) return false;
    for (size_t i = 0; i < n; ++i) {
        if (n == 64 ? configwire::nibble(psk[i]) < 0 : (psk[i] < 32 || psk[i] > 126)) return false;
    }
    return true;
}
bool save(const Settings& candidate) {
    if (!ready || nvs.putBytes("config", &candidate, sizeof(candidate)) != sizeof(candidate)) return false;
    settings = candidate;
    return true;
}
void printWifi(Stream& out) {
    out.print(F("WIFI_CONFIG ENABLED=")); out.print(settings.ssid[0] ? 1 : 0);
    out.print(F(" CONNECTED=")); out.print(connected() ? 1 : 0);
    out.print(F(" SSID_HEX=")); configwire::printHex(out, settings.ssid);
    out.print(F(" PASSWORD_SET=")); out.print(settings.psk[0] ? 1 : 0);
    out.print(F(" IP=")); printIp(out); out.println("");
}
void printMqtt(Stream& out) {
    out.print(F("MQTT_CONFIG ENABLED=")); out.print(settings.mqtt);
    out.print(F(" CONNECTED=")); out.print(mqttConnected() ? 1 : 0);
    out.print(F(" HOST_HEX=")); configwire::printHex(out, settings.host);
    out.print(F(" PORT=")); out.print(settings.port);
    out.print(F(" USER_HEX=")); configwire::printHex(out, settings.user);
    out.print(F(" AUTH=")); out.print(settings.user[0] ? 1 : 0);
    out.print(F(" DISCOVERY=")); out.print(settings.discovery);
    out.print(F(" TOPIC=")); out.println(base);
}
}

void begin() {
    lightlan::authBegin();
    ready = nvs.begin("light-c6-net", false);
    Settings stored;
    if (ready && nvs.getBytesLength("config") == sizeof(stored) &&
        nvs.getBytes("config", &stored, sizeof(stored)) == sizeof(stored) && stored.format == settings.format &&
        terminated(stored.ssid) && terminated(stored.psk) && wifiPassword(stored.psk) &&
        terminated(stored.host) && (!stored.host[0] || brokerHost(stored.host)) &&
        terminated(stored.user) && terminated(stored.password) &&
        (stored.user[0] || !stored.password[0]) && stored.port && stored.mqtt <= 1 && stored.discovery <= 1 &&
        (!stored.mqtt || stored.host[0])) settings = stored;
    lightota::setTrust(settings.publisher);
#ifdef ARDUINO_ARCH_ESP32
    // Missing or malformed settings are fail-closed. These flags are only
    // changed by the explicit USB receiver commands.
    lanEnabled = receiver_settings::load(nvs, ready, "lan-rx");
    rgbEnabled = receiver_settings::load(nvs, ready, "rgb-rx");
    uint8_t mac[6];
    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK) {
        snprintf(base, sizeof(base), "fanargb-c6-%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        strcpy(deviceId, base + sizeof("fanargb-c6-") - 1);
    }
#endif
}

bool storageReady() { return ready; }

#if FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
IndicatorState indicatorState() {
#ifdef ARDUINO_ARCH_ESP32
    if (lightota::writingOrRebooting()) return IndicatorState::OtaActive;
    if (connected()) return mqtt.connected() ? IndicatorState::MqttOnline : IndicatorState::WifiOnline;
    if (wifiStarted) return IndicatorState::WifiConnecting;
#endif
    return IndicatorState::Offline;
}
#endif

void poll(ArgbController& leds) {
#ifdef ARDUINO_ARCH_ESP32
    outputs = &leds;
    const uint32_t now = millis();
    if (deferredWifiStop && now - wifiStopAt >= 250U) { deferredWifiStop = false; stopWifi(); }
    if (deferredLanStop && now - lanStopAt >= 250U) { deferredLanStop = false; lightlan::suspend(); }
    if (settings.ssid[0] && (!wifiStarted || (!connected() && now - wifiAttempt >= 15000U))) {
        if (!wifiStarted) {
            WiFi.persistent(false);
            WiFi.mode(WIFI_STA);
            WiFi.setAutoReconnect(false);
            if (!wifiEventsRegistered) {
                WiFi.onEvent([](arduino_event_id_t id) {
                    if (id == ARDUINO_EVENT_WIFI_STA_DISCONNECTED || id == ARDUINO_EVENT_WIFI_STA_LOST_IP) {
                        ++lostLink;
                        lightota::networkLost();
                    }
                });
                wifiEventsRegistered = true;
            }
        }
        WiFi.begin(settings.ssid, settings.psk[0] ? settings.psk : nullptr);
        wifiStarted = true;
        wifiAttempt = now;
    }
    mqtt.updateLink(connected(), settings, base);
    mqtt.poll(leds, settings.discovery, now);
    lightota::poll(now, connected());
    const uint32_t epoch = lostLink.load();
    if (seenLink != epoch) {
        seenLink = epoch;
        suspend(leds);
    }
    const bool available = stationReady() && lightlan::trustedAddress(WiFi.localIP());
    const bool probe=available&&!lightota::busy()&&lightpresence::usesPing(leds.pcPolicy().source);
    pcPing.poll(leds,now,probe?uint32_t(WiFi.localIP()):0,probe?uint32_t(WiFi.subnetMask()):0);
    lightrgb::requireLease(leds, lightlan::authPaired());
    if (rgbEnabled && available && !lightota::busy()) lightrgb::poll(leds, now, WiFi.localIP(), WiFi.subnetMask());
    else lightrgb::stop(leds);
    if ((lanEnabled || deferredLanStop) && available) lightlan::poll(leds, deviceId, now, WiFi.localIP(), WiFi.subnetMask());
    else lightlan::suspend();
#else
    (void)leds;
#endif
}

void suspend(ArgbController& leds) {
#ifdef ARDUINO_ARCH_ESP32
    pcPing.stop();
    lightlan::suspend();
    lightrgb::stop(leds);
#else
    (void)leds;
#endif
}
bool ownsDirectRgb(uint8_t ch) {
#ifdef ARDUINO_ARCH_ESP32
    return lightrgb::owns(ch);
#else
    (void)ch;
    return false;
#endif
}
void usbFrameAccepted(uint8_t ch) {
#ifdef ARDUINO_ARCH_ESP32
    lightrgb::takeUsb(ch);
#else
    (void)ch;
#endif
}

void setMetadata(PortableMetadata* value) {
#ifdef ARDUINO_ARCH_ESP32
    lightlan::setMetadata(value);
#else
    (void)value;
#endif
}
bool takeRebootRequest(uint32_t now) {
#ifdef ARDUINO_ARCH_ESP32
    return lightlan::takeRebootRequest(now);
#else
    (void)now; return false;
#endif
}

bool console(const char* command, char*& arguments, Stream& out, bool remote) {
    if (!remote && !strcmp(command,"LANAUTH") && (lightota::busy() || lightpins::restartPending())) {
        out.println(F("ERR LANAUTH busy")); return true;
    }
#ifdef ARDUINO_ARCH_ESP32
    if (!remote && !strcmp(command,"LANAUTH")) {
        const char* op = arguments ? arguments : "";
        while (*op == ' ' || *op == '\t') ++op;
        const char* end = !strncmp(op,"CLEAR",5) ? op+5 : op;
        while (*end == ' ' || *end == '\t') ++end;
        if (end != op && !*end) {
            // Both OFF writes/readbacks precede deletion of the pairing key.
            // Interrupted writes retain authentication, never downgrade access.
            lanEnabled = rgbEnabled = false;
            deferredLanStop = false;
            if (outputs) suspend(*outputs); else lightlan::suspend();
            if (!receiver_settings::disableAll(nvs,ready)) {
                out.println(F("ERR LANAUTH receiver NVS")); return true;
            }
        }
    }
#endif
    const uint32_t generation = lightlan::authGeneration();
    if (!remote && lightlan::authConsole(command, arguments, out)) {
#ifdef ARDUINO_ARCH_ESP32
        if (generation != lightlan::authGeneration()) {
            if (outputs) suspend(*outputs); else lightlan::suspend();
        }
#else
        (void)generation;
#endif
        return true;
    }
#ifndef ARDUINO_ARCH_ESP32
    (void)generation; (void)remote;
#endif
#ifdef ARDUINO_ARCH_ESP32
    if (!strcmp(command, "RXSTORE?")) {
        if (strtok_r(nullptr, " \t", &arguments)) { out.println(F("ERR RXSTORE arguments")); return true; }
        const uint8_t lan = ready ? nvs.getUChar("lan-rx", 0) : 0xff;
        const uint8_t rgb = ready ? nvs.getUChar("rgb-rx", 0) : 0xff;
        if (lan > 1 || rgb > 1) { out.println(F("ERR RXSTORE NVS")); return true; }
        out.print(F("RXSTORE LAN=")); out.print(lan); out.print(F(" RGB=")); out.println(rgb);
        return true;
    }
    const bool rgbQuery = !strcmp(command, "RGBNET?");
    if (rgbQuery || !strcmp(command, "RGBNET")) {
        const char* op = strtok_r(nullptr, " \t", &arguments);
        const bool persistent = op && !strcmp(op, "PERSIST");
        if (persistent) op = strtok_r(nullptr, " \t", &arguments);
        if (rgbQuery && !op) {
            out.print(F("RGBNET ENABLED=")); out.print(rgbEnabled ? 1 : 0);
            out.print(F(" LISTENING=")); out.print(lightrgb::listening() ? 1 : 0);
            out.println(F(" SACN=5568 DDP=4048"));
        } else if (!rgbQuery && op && (!strcmp(op, "ON") || !strcmp(op, "OFF")) &&
                   !strtok_r(nullptr, " \t", &arguments)) {
            if (!strcmp(op, "ON") && (!stationReady() || !lightlan::trustedAddress(WiFi.localIP()) || lightota::busy()))
                out.println(F("ERR RGBNET not ready"));
            else if (persistent && !saveReceiver("rgb-rx", !strcmp(op, "ON"))) out.println(F("ERR RGBNET NVS"));
            else {
                rgbEnabled = !strcmp(op, "ON");
                if (!rgbEnabled && outputs) lightrgb::stop(*outputs);
                out.println(F("OK RGBNET"));
            }
        } else out.println(F("ERR RGBNET arguments"));
        return true;
    }
    const bool lanQuery = !strcmp(command, "LAN?");
    if (lanQuery || !strcmp(command, "LAN")) {
        const char* op = strtok_r(nullptr, " \t", &arguments);
        const bool persistent = op && !strcmp(op, "PERSIST");
        if (persistent) op = strtok_r(nullptr, " \t", &arguments);
        if (lanQuery && !op) {
            lightlan::status(out, deviceId[0], lanEnabled, connected() ? WiFi.localIP().toString().c_str() : "-");
        } else if (!lanQuery && op && (!strcmp(op, "ON") || !strcmp(op, "OFF")) &&
                   !strtok_r(nullptr, " \t", &arguments)) {
            if (!strcmp(op, "ON") && (!deviceId[0] || !stationReady() ||
                                      !lightlan::trustedAddress(WiFi.localIP()) || lightota::busy()))
                out.println(F("ERR LAN not ready"));
            else if (persistent && !saveReceiver("lan-rx", !strcmp(op, "ON"))) out.println(F("ERR LAN NVS"));
            else {
                lanEnabled = !strcmp(op, "ON");
                if (lanEnabled) deferredLanStop = false;
                else if (remote) { deferredLanStop = true; lanStopAt = millis(); }
                else lightlan::suspend();
                lightlan::status(out, deviceId[0], lanEnabled, stationReady() ? WiFi.localIP().toString().c_str() : "-");
            }
        } else out.println(F("ERR LAN arguments"));
        return true;
    }
#endif
    const bool wifi = !strcmp(command, "WIFI"), mq = !strcmp(command, "MQTT");
    const bool ota = !strcmp(command, "OTA"), otaStatus = !strcmp(command, "OTA?");
    if (!wifi && !mq && !ota && !otaStatus) return false;
    auto next = [&]() { return strtok_r(nullptr, " \t", &arguments); };
    const char* op = next();
    if (otaStatus && !op) { lightota::status(out, millis()); return true; }
    if (op && !strcmp(op, "CONFIG?") && (wifi || mq) && !next()) {
        if (wifi) printWifi(out); else printMqtt(out);
        return true;
    }
    Settings candidate = settings;
    const char* reply = nullptr;
    if (wifi && op && !strcmp(op, "SETHEX")) {
        const char* ssid = next();
        const char* psk = next();
        memset(candidate.ssid, 0, sizeof(candidate.ssid));
        if (ssid && psk && !next() && configwire::decode(ssid, candidate.ssid, sizeof(candidate.ssid))) {
            if (!strcmp(psk, "KEEP")) {
                if (!strcmp(candidate.ssid, settings.ssid)) reply = "OK WIFI_SET";
            } else {
                memset(candidate.psk, 0, sizeof(candidate.psk));
                if (configwire::decode(psk, candidate.psk, sizeof(candidate.psk), true) && wifiPassword(candidate.psk))
                    reply = "OK WIFI_SET";
            }
        }
    } else if (wifi && op && !strcmp(op, "OFF") && !next()) {
        memset(candidate.ssid, 0, sizeof(candidate.ssid));
        memset(candidate.psk, 0, sizeof(candidate.psk));
        reply = "OK WIFI_OFF";
    } else if (mq && op) {
        if (!strcmp(op, "BROKER")) {
            const char* host = next();
            uint32_t port;
            if (brokerHost(host) && metadatawire::number(next(), 65535, port) && port && !next()) {
                memset(candidate.host, 0, sizeof(candidate.host));
                strcpy(candidate.host, host);
                candidate.port = static_cast<uint16_t>(port);
                reply = "OK MQTT_SAVED";
            }
        } else if (!strcmp(op, "AUTHHEX")) {
            const char* user = next();
            const char* password = next();
            memset(candidate.user, 0, sizeof(candidate.user));
            memset(candidate.password, 0, sizeof(candidate.password));
            if (user && password && !next() && configwire::decode(user, candidate.user, sizeof(candidate.user), true) &&
                configwire::decode(password, candidate.password, sizeof(candidate.password), true) &&
                (candidate.user[0] || !candidate.password[0])) reply = "OK MQTT_SAVED";
        } else if (!strcmp(op, "HA")) {
            const char* state = next();
            if (state && !next() && (!strcmp(state, "ON") || !strcmp(state, "OFF"))) {
                candidate.discovery = !strcmp(state, "ON");
                reply = "OK MQTT_SAVED";
            }
        } else if (!strcmp(op, "CLEAR") && !next()) {
            memset(candidate.host, 0, sizeof(candidate.host));
            memset(candidate.user, 0, sizeof(candidate.user));
            memset(candidate.password, 0, sizeof(candidate.password));
            candidate.port = 1883;
            candidate.mqtt = candidate.discovery = 0;
            reply = "OK MQTT_SAVED";
        } else if ((!strcmp(op, "OFF") || (!strcmp(op, "ON") && candidate.host[0])) && !next()) {
            candidate.mqtt = !strcmp(op, "ON");
            reply = "OK MQTT_SAVED";
        }
    } else if (ota && op && !strcmp(op, "TRUST")) {
        const char* value = next();
        if (value && !next() && lightota::parseTrust(value, candidate.publisher)) reply = "OK OTA_TRUST";
    } else if (ota && op && !strcmp(op, "ARM") && !next()) {
        out.println(lightota::arm(millis(), connected()) ? "OK OTA_ARMED" : "ERR OTA not ready");
        return true;
    } else if (ota && op && !strcmp(op, "ARMLOCAL")) {
        const char* peer = next();
        const char* size = next();
        const char* hash = next();
        out.println(!next() && lightota::armLocal(millis(), connected(), peer, size, hash) ?
                    "OK OTA_LOCAL_ARMED" : "ERR OTA local not ready");
        return true;
    } else if (ota && op && !strcmp(op, "DISARM") && !next()) {
        lightota::disarm();
        out.println("OK OTA_DISARMED");
        return true;
    }
    if (!reply) out.println("ERR network arguments");
    else if (!save(candidate)) out.println("ERR network NVS");
    else {
        if (wifi) {
#ifdef ARDUINO_ARCH_ESP32
            if (remote) { deferredWifiStop = true; wifiStopAt = millis(); }
            else stopWifi();
#else
            stopWifi();
#endif
        }
        if (ota) lightota::setTrust(settings.publisher);
        out.println(reply);
    }
    return true;
}
}
