#include "NetworkRgbBridge.h"
#include <cassert>
#include <iostream>
int main() {
    Preferences::reset();
    ArgbController leds;
    assert(leds.begin());
    NetworkRgbBridge network(leds);
    assert(network.begin());
    assert(!WiFi.persistentEnabled && !WiFi.autoReconnect);
    assert(!network.configured());
    Preferences::failNextWrite();
    assert(!network.configure("workshop", "private-test-password"));
    assert(!network.configured() && WiFi.starts == 0);
    assert(network.configure("workshop", "private-test-password"));
    assert(WiFi.starts == 0); // wait for deliberately cancelled old attempt
    mock::currentMs = 250;
    network.update(250);
    assert(WiFi.starts == 1 && !network.connected());
    const size_t writes = Preferences::writeCount();
    const unsigned disconnects = WiFi.disconnects;
    assert(network.configure("workshop", "private-test-password"));
    assert(network.reconnectExisting("workshop"));
    assert(!network.reconnectExisting("other-network"));
    assert(Preferences::writeCount() == writes && WiFi.disconnects == disconnects);
    assert(WiFi.starts == 1);
    mock::currentMs = 1000;
    WiFi.emit(ARDUINO_EVENT_WIFI_STA_CONNECTED);
    network.update(998); // callback timestamp newer than main's loop snapshot
    assert(WiFi.starts == 1 && WiFi.disconnects == disconnects);
    mock::currentMs = 1500;
    WiFi.emit(ARDUINO_EVENT_WIFI_STA_GOT_IP);
    WiFiUDP::failDdp = true;
    network.update(1500);
    assert(network.connected());
    assert(WiFiUDP::bound.empty()); // release sACN when the second bind fails
    const unsigned attempts = WiFiUDP::attempts;
    mock::currentMs = 2499;
    network.update(2499);
    assert(WiFiUDP::attempts == attempts);
    mock::currentMs = 2500;
    WiFiUDP::failDdp = false;
    network.update(2500);
    assert(WiFiUDP::bound.size() == 2);
    MockSerial output;
    network.printConfig(output);
    assert(output.out.find("STATE=CONNECTED RSSI=-62 CHANNEL=6") != std::string::npos);
    assert(output.out.find("DEVICE_ID=123456789abc") != std::string::npos);
    assert(output.out.find("PASSWORD_SET=1 IP=192.168.7.10") != std::string::npos);
    assert(output.out.find("private-test-password") == std::string::npos);
    mock::currentMs = 2600;
    WiFi.emit(ARDUINO_EVENT_WIFI_STA_DISCONNECTED, 201);
    // Pinned Arduino 2.0.17 retries its FIRST disconnect independently of
    // setAutoReconnect(false), before it dispatches our callback. We must
    // cancel that attempt when entering application BACKOFF.
    WiFi.internalRetry = true;
    const unsigned beforeCancel = WiFi.disconnects;
    network.update(2600);
    assert(!WiFi.internalRetry && WiFi.disconnects == beforeCancel + 1);
    WiFi.emit(ARDUINO_EVENT_WIFI_STA_DISCONNECTED, 8); // intentional ASSOC_LEAVE
    network.update(2601);
    assert(WiFi.disconnects == beforeCancel + 1); // never a cancellation loop
    assert(!network.connected() && WiFiUDP::bound.empty());
    output.out.clear(); network.printConfig(output);
    assert(output.out.find("STATE=BACKOFF RSSI=0 CHANNEL=0 REASON=201 DROPS=1 ATTEMPTS=1") != std::string::npos);
    mock::currentMs = 3599; network.update(3599); assert(WiFi.starts == 1);
    mock::currentMs = 3600; network.update(3600); assert(WiFi.starts == 2);
    // NVS failure must not tear down a valid attempt or change active secrets.
    Preferences::failNextWrite();
    assert(!network.configure("new-network", "different-password"));
    assert(network.reconnectExisting("workshop"));
    assert(WiFi.starts == 2 && WiFi.ssid == "workshop");
    // AUTH_EXPIRE in Arduino 2.0.17 clears STA_HAS_IP_BIT but may retain
    // WL_CONNECTED. Event-overflow fallback must not falsely report ONLINE.
    mock::currentMs = 3700;
    WiFi.emit(ARDUINO_EVENT_WIFI_STA_GOT_IP);
    network.update(3700);
    assert(network.connected());
    WiFi.hasIp = false;
    WiFi.statusCode = WL_CONNECTED;
    assert(!network.connected());
    mock::currentMs = 3701;
    network.update(3701);
    assert(WiFi.disconnects == beforeCancel + 2);
    assert(network.disable());
    WiFi.emit(ARDUINO_EVENT_WIFI_STA_GOT_IP); // asynchronous event after OFF
    network.update(3601);
    assert(!network.connected() && !network.configured() && WiFiUDP::bound.empty());
    output.out.clear(); network.printConfig(output);
    assert(output.out.find("STATE=DISABLED") != std::string::npos);
    assert(output.out.find("PASSWORD_SET=0") != std::string::npos);
    std::cout << "Wi-Fi platform events, NVS and UDP lifecycle tests passed\n";
}
