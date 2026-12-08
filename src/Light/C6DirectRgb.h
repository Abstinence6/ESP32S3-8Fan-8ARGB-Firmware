#pragma once
#include <stddef.h>
#include <stdint.h>

class ArgbController;
namespace lightrgb {
enum class Protocol { Sacn, Ddp };
struct Frame {
    uint8_t channel = 0;
    uint16_t count = 0;
    const uint8_t* rgb = nullptr;
    const uint8_t* cid = nullptr;
    uint8_t sequence = 0;
};
Frame decode(Protocol protocol, const uint8_t* packet, size_t size);

struct Source { Protocol protocol; uint32_t ip; uint8_t cid[16]; };
class Lease {
public:
    bool accepts(const Source& source, uint8_t sequence, uint32_t now) const;
    void commit(const Source& source, uint8_t sequence, uint32_t now);
    bool owned() const { return owned_; }
    bool expired(uint32_t now) const { return owned_ && now - last_ >= 2500U; }
    void clear() { owned_ = false; }
private:
    Source source_{};
    uint32_t last_ = 0;
    uint8_t sequence_ = 0;
    bool owned_ = false;
};

#if defined(ARDUINO_ARCH_ESP32) || defined(FANARGB_TEST_C6_RGB_SOCKET)
void poll(ArgbController& leds, uint32_t now, uint32_t local, uint32_t mask);
void stop(ArgbController& leds);
bool listening();
bool owns(uint8_t ch);
void takeUsb(uint8_t ch);
void requireLease(ArgbController& leds, bool required);
bool claim(ArgbController& leds, uint32_t peer, uint32_t connection, uint8_t mask);
void releaseClaim(ArgbController& leds, uint32_t connection, uint8_t mask = 255);
uint8_t claimedBy(uint32_t connection);
#endif
}
