#include "C6DirectRgb.h"
#include <cstring>

namespace lightrgb {
namespace {
uint16_t be16(const uint8_t* b) { return uint16_t(b[0]) << 8 | b[1]; }
}
Frame decode(Protocol protocol, const uint8_t* p, size_t n) {
    if (!p) return {};
    if (protocol == Protocol::Ddp) {
        if (n < 13 || n > 520 || (p[0] & 0xfe) != 0x40 || p[2] != 1 || !p[3] || p[3] > 8 ||
            p[4] || p[5] || p[6] || p[7]) return {};
        const size_t bytes = be16(p + 8);
        if (bytes % 3 || bytes + 10 != n) return {};
        return {p[3], uint16_t(bytes / 3), p + 10, nullptr, uint8_t(p[1] & 15)};
    }
    if (n < 129 || n > 638 || p[0] || p[1] != 16 ||
        memcmp(p + 4, "ASC-E1.17\0\0\0", 12) || memcmp(p + 18, "\0\0\0\4", 4) ||
        memcmp(p + 40, "\0\0\0\2", 4) || p[112] & 0xe0 || p[117] != 2 || p[118] != 0xa1 ||
        p[119] || p[120] || p[121] || p[122] != 1 || p[125]) return {};
    constexpr size_t lengths[] = {16, 38, 115};
    for (size_t pos : lengths) if (be16(p + pos) != (0x7000 | (n - pos))) return {};
    const auto channel = be16(p + 113), slots = be16(p + 123);
    if (!channel || channel > 8 || slots < 4 || slots > 513 || 125U + slots != n) return {};
    return {uint8_t(channel), uint16_t((slots - 1) / 3), p + 126, p + 22, p[111]};
}

bool Lease::accepts(const Source& source, uint8_t sequence, uint32_t now) const {
    if (!owned_ || expired(now)) return true;
    if (source.protocol != source_.protocol || source.ip != source_.ip ||
        memcmp(source.cid, source_.cid, sizeof(source.cid))) return false;
    if (source.protocol == Protocol::Ddp && (!sequence || !sequence_)) return true; // numbering optional
    if (source.protocol == Protocol::Ddp) {
        const unsigned delta = (unsigned(sequence) + 15 - sequence_) % 15;
        return delta && delta <= 7;
    }
    const uint8_t delta = sequence - sequence_;
    return delta && delta <= 127;
}
void Lease::commit(const Source& source, uint8_t sequence, uint32_t now) {
    source_ = source;
    sequence_ = sequence;
    last_ = now;
    owned_ = true;
}
}

#if defined(ARDUINO_ARCH_ESP32) || defined(FANARGB_TEST_C6_RGB_SOCKET)
#include <Arduino.h>
#ifdef ARDUINO_ARCH_ESP32
#include <lwip/sockets.h>
#else
#include <arpa/inet.h>
#include <unistd.h>
#endif
#include "ArgbController.h"
#include "C6Lan.h"

namespace lightrgb {
namespace {
#if defined(FANARGB_TEST_C6_RGB_SOCKET) && !defined(ARDUINO_ARCH_ESP32)
constexpr uint16_t ports[] = {FANARGB_TEST_C6_SACN_PORT, FANARGB_TEST_C6_DDP_PORT};
bool trusted(uint32_t address) { return ntohl(address) >> 24 == 127; }
#else
constexpr uint16_t ports[] = {5568, 4048};
bool trusted(uint32_t address) { return lightlan::trustedAddress(address); }
#endif
int sockets[] = {-1, -1};
Lease leases[board::kChannelCount];
struct Claim { uint32_t peer = 0, connection = 0; } claims[board::kChannelCount];
bool leaseRequired;
uint32_t boundIp, boundMask, lastBind;
bool retry;

void release(ArgbController& leds, uint8_t ch) {
    if (leases[ch].owned() && leds.getMode(ch) == ArgbController::Mode::External) leds.restoreExternal(ch);
    leases[ch].clear();
}
void closeSockets() {
    for (int& fd : sockets) {
        if (fd >= 0) close(fd);
        fd = -1;
    }
}
bool open(uint32_t local, uint32_t mask) {
    for (unsigned i = 0; i < 2; ++i) {
        sockets[i] = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(ports[i]);
        address.sin_addr.s_addr = local;
        if (sockets[i] < 0 || bind(sockets[i], reinterpret_cast<sockaddr*>(&address), sizeof(address))) {
            closeSockets();
            return false;
        }
    }
    boundIp = local;
    boundMask = mask;
    return true;
}
}

bool listening() { return sockets[0] >= 0 && sockets[1] >= 0; }
bool owns(uint8_t ch) { return ch < board::kChannelCount && leases[ch].owned(); }
void takeUsb(uint8_t ch) { if (ch < board::kChannelCount) { leases[ch].clear(); claims[ch] = {}; } }
void requireLease(ArgbController& leds, bool required) {
    if (leaseRequired == required) return;
    stop(leds);
    leaseRequired = required;
}
uint8_t claimedBy(uint32_t connection) {
    uint8_t mask = 0;
    if (connection) for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        if (claims[ch].connection == connection) mask |= 1U << ch;
    return mask;
}
bool claim(ArgbController& leds, uint32_t peer, uint32_t connection, uint8_t mask) {
    if (!peer || !connection || !mask) return false;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) if (mask & (1U << ch)) {
        if (!leds.pixelCount(ch) || (claims[ch].connection && claims[ch].connection != connection) ||
            (leds.getMode(ch) == ArgbController::Mode::External && !leases[ch].owned())) return false;
    }
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) if (mask & (1U << ch)) {
        release(leds, ch);
        claims[ch] = {peer, connection};
    }
    return true;
}
void releaseClaim(ArgbController& leds, uint32_t connection, uint8_t mask) {
    if (!connection) return;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        if ((mask & (1U << ch)) && claims[ch].connection == connection) {
            release(leds, ch); claims[ch] = {};
        }
}
void stop(ArgbController& leds) {
    closeSockets();
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) { release(leds, ch); claims[ch] = {}; }
    retry = false;
}
void poll(ArgbController& leds, uint32_t now, uint32_t local, uint32_t mask) {
    if (!mask || !trusted(local)) return stop(leds);
    if (listening() && (boundIp != local || boundMask != mask)) stop(leds);
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        if (leds.getMode(ch) != ArgbController::Mode::External) leases[ch].clear();
        else if (leases[ch].expired(now)) release(leds, ch);
    }
    if (!listening()) {
        if (retry && now - lastBind < 1000U) return;
        lastBind = now;
        if ((retry = !open(local, mask))) return;
    }
    uint8_t packet[639]; // extra byte makes truncation at max invalid
    for (unsigned i = 0; i < 2; ++i) {
        const Protocol protocol = i == 0 ? Protocol::Sacn : Protocol::Ddp;
        for (unsigned n = 0; n < 4; ++n) {
            sockaddr_in peer{};
            socklen_t length = sizeof(peer);
            const int bytes = recvfrom(sockets[i], packet, sizeof(packet), MSG_DONTWAIT,
                                       reinterpret_cast<sockaddr*>(&peer), &length);
            if (bytes < 0) break;
            if (peer.sin_family != AF_INET || !trusted(peer.sin_addr.s_addr) ||
                !lightlan::sameSubnetPeer(peer.sin_addr.s_addr, local, mask)) continue;
            const Frame frame = decode(protocol, packet, bytes);
            if (!frame.channel) continue;
            const uint8_t ch = frame.channel - 1;
            if (leaseRequired && (!claims[ch].connection || claims[ch].peer != peer.sin_addr.s_addr)) continue;
            if (leds.getMode(ch) == ArgbController::Mode::External && !leases[ch].owned()) continue; // USB stream
            Source source{protocol, peer.sin_addr.s_addr, {}};
            if (frame.cid) memcpy(source.cid, frame.cid, sizeof(source.cid));
            if (!leases[ch].accepts(source, frame.sequence, now)) continue;
            const uint16_t count = leds.pixelCount(ch);
            if (leds.setPixels(ch, frame.rgb, frame.count < count ? frame.count : count)) {
                leds.cancelIdentification(ch);
                leases[ch].commit(source, frame.sequence, now);
            }
        }
    }
}
}
#endif
