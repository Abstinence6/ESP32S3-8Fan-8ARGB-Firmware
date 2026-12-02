#pragma once
#include <cstdint>
#include <map>
class WiFiUDP {
public:
    inline static std::map<uint16_t, WiFiUDP*> bound;
    inline static bool failDdp = false;
    inline static unsigned attempts = 0;
    uint8_t begin(uint16_t port) {
        ++attempts;
        if ((port == 4048 && failDdp) || bound.count(port)) return 0;
        bound[port] = this; port_ = port; return 1;
    }
    void stop() { if (port_) bound.erase(port_); port_ = 0; }
    int parsePacket() { return 0; }
    int read(uint8_t*, int) { return 0; }
    void flush() {}
private:
    uint16_t port_ = 0;
};
