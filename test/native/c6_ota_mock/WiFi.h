#pragma once
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#include "Arduino.h"
using String = std::string;
constexpr int WL_CONNECTED = 3;
struct IPAddress {
    uint32_t value = 0;
    operator uint32_t() const { return value; }
    String toString() const { return "127.0.0.1"; }
};
struct WiFiClient {
    int socket = -1;
    WiFiClient() = default;
    explicit WiFiClient(int fd) : socket(fd) {}
    int fd() const { return socket; }
    void stop() { if (socket >= 0) close(socket); socket = -1; }
    int read(uint8_t* out, size_t n) { return recv(socket, out, n, MSG_DONTWAIT); }
    int read() { uint8_t byte; return read(&byte, 1) == 1 ? byte : -1; }
    int available() { uint8_t byte; return recv(socket, &byte, 1, MSG_PEEK | MSG_DONTWAIT) > 0; }
    bool connected() { uint8_t byte; return recv(socket, &byte, 1, MSG_PEEK | MSG_DONTWAIT) != 0; }
};
struct FakeWifi {
    bool connected = true;
    int status() const { return connected ? WL_CONNECTED : 0; }
    IPAddress localIP() const { return {inet_addr("127.0.0.1")}; }
    IPAddress subnetMask() const { return {inet_addr("255.0.0.0")}; }
};
inline FakeWifi WiFi;
