#pragma once
#include <Arduino.h>
#include <cstdint>
#include <functional>
#include <string>

enum WiFiEvent_t { ARDUINO_EVENT_WIFI_STA_CONNECTED, ARDUINO_EVENT_WIFI_STA_GOT_IP,
    ARDUINO_EVENT_WIFI_STA_LOST_IP, ARDUINO_EVENT_WIFI_STA_DISCONNECTED };
struct WiFiEventInfo_t { struct { uint16_t reason = 0; } wifi_sta_disconnected; };
constexpr int WIFI_STA = 1, WL_DISCONNECTED = 6, WL_CONNECTED = 3,
    WL_IDLE_STATUS = 0, WL_CONNECT_FAILED = 4;
constexpr int STA_HAS_IP_BIT = 1 << 4;
struct FakeIp { operator uint32_t() const { return 0x0a07a8c0; } std::string toString() const { return "192.168.7.10"; } };
struct FakeEsp { uint64_t getEfuseMac() const { return 0x123456789abcULL; } };
inline FakeEsp ESP;
struct FakeWifi {
    bool persistentEnabled = true, autoReconnect = true;
    bool hasIp = false, internalRetry = false;
    unsigned starts = 0, disconnects = 0;
    int statusCode = WL_DISCONNECTED;
    std::string ssid, password;
    std::function<void(WiFiEvent_t,WiFiEventInfo_t)> callback;
    void persistent(bool value) { persistentEnabled = value; }
    bool setAutoReconnect(bool value) { autoReconnect = value; return true; }
    void onEvent(std::function<void(WiFiEvent_t,WiFiEventInfo_t)> value) { callback = value; }
    bool mode(int) { return true; }
    int begin(const char* s, const char* p) {
        ++starts; ssid=s; password=p; statusCode=WL_IDLE_STATUS; return statusCode;
    }
    void disconnect(bool = false, bool = false) { ++disconnects; statusCode=WL_DISCONNECTED; hasIp=false; internalRetry=false; }
    int status() const { return statusCode; }
    int getStatusBits() const { return hasIp ? STA_HAS_IP_BIT : 0; }
    int RSSI() const { return -62; }
    int channel() const { return 6; }
    FakeIp localIP() const { return {}; }
    void emit(WiFiEvent_t event, uint16_t reason = 0) {
        if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP) { statusCode = WL_CONNECTED; hasIp=true; }
        else if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED || event == ARDUINO_EVENT_WIFI_STA_LOST_IP)
            { statusCode = WL_DISCONNECTED; hasIp=false; }
        WiFiEventInfo_t info{}; info.wifi_sta_disconnected.reason = reason;
        if (callback) callback(event, info);
    }
};
inline FakeWifi WiFi;
