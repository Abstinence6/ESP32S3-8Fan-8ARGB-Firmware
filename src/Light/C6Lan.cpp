#include "C6Lan.h"
#include <cstring>
#include <initializer_list>
#include <errno.h>
#include <fcntl.h>
#ifdef ARDUINO_ARCH_ESP32
#include <lwip/sockets.h>
#else
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace lightlan {
namespace {
uint32_t sequence(const uint8_t* p) {
    return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}
template<class T>
bool number(const char* word, unsigned maximum, T& out) {
    if (!word || !*word) return false;
    unsigned value = 0;
    for (; *word; ++word) {
        if (*word < '0' || *word > '9') return false;
        const unsigned digit = unsigned(*word - '0');
        if (digit > maximum || value > (maximum - digit) / 10) return false;
        value = value * 10 + digit;
    }
    out = value;
    return true;
}
bool wouldBlock() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }
}

Request parseRequest(const uint8_t* bytes, size_t size) {
    constexpr size_t maxLine = 514; // bounded secure command plus LF and NUL
    if (!bytes || size < 2 || size > maxLine || bytes[size - 1] != '\n') return {};
    --size;
    if (bytes[size - 1] == '\r') --size;
    char line[maxLine] = {};
    for (size_t i = 0; i < size; ++i) {
        if (bytes[i] < 32 || bytes[i] > 126) return {};
        line[i] = bytes[i] >= 'a' && bytes[i] <= 'z' ? bytes[i] - ('a' - 'A') : bytes[i];
    }
    struct Exact { const char* line; Verb verb; };
    for (const Exact& item : {Exact{"PING", Verb::Ping}, {"VERSION?", Verb::Version},
                              {"WIFI CONFIG?", Verb::Wifi}, {"WIFI STATUS", Verb::Wifi},
                              {"LEDS", Verb::Counts}, {"ARGBSTATE?", Verb::ArgbState},
                              {"PC STATUS", Verb::PowerStatus}, {"PCHEARTBEAT", Verb::PcHeartbeat},
                              {"PCPRESENCE?", Verb::PcPresenceRead}, {"ALLOFF", Verb::AllOff},
                              {"ARGBSTATUS", Verb::BudgetRead}, {"PINCFG FULL?", Verb::PinsRead}, {"PINCFG ALL?", Verb::PinsReadAll}}) {
        if (!strcmp(line, item.line)) return {item.verb};
    }
    char* rest = nullptr;
    const char* verb = strtok_r(line, " ", &rest);
    if (!verb) return {};
    auto next = [&] { return strtok_r(nullptr, " ", &rest); };
    Request request;
    if (!strcmp(verb, "FX") || !strcmp(verb, "FXGROUP")) {
        const bool group = !strcmp(verb, "FXGROUP");
        const char* op = next();
        if (!op || !number(next(), 8, request.channel) || !request.channel) return {};
        if (!strcmp(op, "SAVE")) {
            request.verb = group ? Verb::GroupSave : Verb::FxSave;
            if (!number(next(), 1, request.value)) return {};
        } else if (group && !strcmp(op, "START")) request.verb = Verb::GroupStart;
        else if (group && !strcmp(op, "STOP")) request.verb = Verb::GroupStop;
        else if (!strcmp(op, "SET")) {
            auto& g = request.group;
            auto& s = g.scene;
            request.verb = group ? Verb::GroupSet : Verb::FxSet;
            if (group && (!number(next(), argbeffects::kMaxLayout, g.layout) || !number(next(), 64, g.gap) ||
                          !number(next(), 10000, request.value) || !number(next(), 255, g.reverseMask))) return {};
            if (!number(next(), argbeffects::kPatternCount, s.pattern)) return {};
            for (auto& component : s.primary) if (!number(next(), 255, component)) return {};
            for (auto& component : s.secondary) if (!number(next(), 255, component)) return {};
            if (!number(next(), 10, s.speed) || !number(next(), 255, s.brightness) ||
                !number(next(), 1, s.direction) || !argbeffects::valid(s)) return {};
            if (group) {
                if (!number(next(), 8, g.count) || !g.count) return {};
                for (uint8_t i = 0; i < g.count; ++i) if (!number(next(), 8, g.channels[i])) return {};
                for (auto& angle : g.rotation) if (!number(next(), 359, angle)) return {};
                if (argbeffects::spatial(g.layout)) {
                    for (auto& xy : g.xy)
                        if (!number(next(), argbeffects::kCaseWidth - 40, xy[0]) ||
                            !number(next(), argbeffects::kCaseHeight - 40, xy[1])) return {};
                }
                if (!argbeffects::validGroup(g)) return {};
            }
        } else return {};
        return next() ? Request{} : request;
    }
    if (!strcmp(verb, "LED")) request.verb = Verb::Color;
    else if (!strcmp(verb, "ALLLED")) request.verb = Verb::AllColor;
    else if (!strcmp(verb, "OFF")) request.verb = Verb::Off;
    else if (!strcmp(verb, "RAINBOW")) request.verb = Verb::Rainbow;
    else if (!strcmp(verb, "FX?")) request.verb = Verb::FxRead;
    else if (!strcmp(verb, "FXGROUP?")) request.verb = Verb::GroupRead;
    else if (!strcmp(verb, "STRIPCFG?")) request.verb = Verb::StripRead;
    else if (!strcmp(verb, "STRIP")) request.verb = Verb::StripCount;
    else if (!strcmp(verb, "REVERSE")) request.verb = Verb::Reverse;
    else if (!strcmp(verb, "FANLED?")) request.verb = Verb::FanRead;
    else if (!strcmp(verb, "FANLED")) request.verb = Verb::FanSet;
    else if (!strcmp(verb, "BRIGHT")) request.verb = Verb::Bright;
    else if (!strcmp(verb, "IDENTIFY")) request.verb = Verb::Identify;
    else if (!strcmp(verb, "LEDCAL")) request.verb = Verb::Calibrate;
    else return {};
    if (request.verb != Verb::AllColor && (!number(next(), 8, request.channel) || !request.channel)) return {};
    if ((request.verb == Verb::Color || request.verb == Verb::AllColor) &&
        (!number(next(), 255, request.r) || !number(next(), 255, request.g) || !number(next(), 255, request.b))) return {};
    if (request.verb == Verb::StripCount && (!number(next(), 170, request.value) || !request.value)) return {};
    if (request.verb == Verb::FanSet &&
        (!number(next(),170,request.fan.ring) || !number(next(),170,request.fan.hub) ||
         !argbeffects::validFanGeometry(request.fan,request.fan.ring+request.fan.hub))) return {};
    if ((request.verb == Verb::Reverse || request.verb == Verb::Calibrate) && !number(next(), 1, request.value)) return {};
    if (request.verb == Verb::Bright && !number(next(), 255, request.value)) return {};
    return next() ? Request{} : request;
}

bool trustedAddress(uint32_t address) {
    const uint32_t ip = ntohl(address);
    return (ip >> 24) == 10 || (ip >> 20) == 0xac1 || (ip >> 16) == 0xc0a8;
}

bool sameSubnetPeer(uint32_t peer, uint32_t local, uint32_t mask) {
    const uint32_t host = ntohl(~mask);
    const uint32_t network = local & mask;
    return mask && host > 1 && !(host & (host + 1)) && peer != local && peer != network &&
           peer != (network | ~mask) && (peer & mask) == network;
}

static bool permitted(uint32_t address) {
#if defined(FANARGB_TEST_C6_LOOPBACK) && !defined(ARDUINO_ARCH_ESP32)
    return (ntohl(address) >> 24) == 127;
#else
    return trustedAddress(address);
#endif
}

bool Transport::open(uint32_t local, uint32_t mask) {
    listener_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener_ < 0) return false;
    const int reuse = 1;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port_);
    address.sin_addr.s_addr = local;
    if (setsockopt(listener_, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) ||
        bind(listener_, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) || listen(listener_, 1) ||
        fcntl(listener_, F_SETFL, O_NONBLOCK) < 0) {
        close(listener_);
        listener_ = -1;
        return false;
    }
    local_ = local;
    mask_ = mask;
    return true;
}

void Transport::drop() {
    if (client_ >= 0) close(client_);
    client_ = -1;
    peer_ = 0;
    phase_ = Phase::Idle;
    rxSeq_ = txSeq_ = 0;
    rxSize_ = rxNeed_ = txAt_ = txSize_ = 0;
}

void Transport::suspend() {
    drop();
    if (listener_ >= 0) close(listener_);
    listener_ = -1;
    retryBind_ = false;
}

void Transport::poll(uint32_t now, uint32_t local, uint32_t mask, Handler handle) {
    receive(now, local, mask, handle, nullptr);
}
void Transport::pollRaw(uint32_t now, uint32_t local, uint32_t mask, RawHandler handle) {
    receive(now, local, mask, nullptr, handle);
}
void Transport::receive(uint32_t now, uint32_t local, uint32_t mask, Handler handle, RawHandler raw) {
    if (!permitted(local) || !mask) return suspend();
    if (listening() && (local != local_ || mask != mask_)) suspend();
    if (!listening()) {
        if (retryBind_ && now - lastBind_ < 1000U) return;
        lastBind_ = now;
        retryBind_ = !open(local, mask);
        if (retryBind_) return;
    }
    if (phase_ == Phase::Idle) {
        sockaddr_in peer{};
        socklen_t length = sizeof(peer);
        client_ = accept(listener_, reinterpret_cast<sockaddr*>(&peer), &length);
        if (client_ < 0) return;
        if (peer.sin_family != AF_INET || !permitted(peer.sin_addr.s_addr) ||
            !sameSubnetPeer(peer.sin_addr.s_addr, local, mask)) return drop();
        phase_ = Phase::Hello;
        peer_ = peer.sin_addr.s_addr;
        if (!++connectionId_) ++connectionId_;
        last_ = now;
        txSize_ = rxNeed_ = sizeof(kHello) - 1;
        memcpy(tx_, kHello, txSize_);
    }
    if (now - last_ >= (active() ? (otaWindow_ ? 60000U : 20000U) : 5000U)) return drop();
    if (txAt_ < txSize_) {
#ifdef MSG_NOSIGNAL
        constexpr int flags = MSG_DONTWAIT | MSG_NOSIGNAL;
#else
        constexpr int flags = MSG_DONTWAIT;
#endif
        const int sent = send(client_, tx_ + txAt_, txSize_ - txAt_, flags);
        if (sent <= 0) { if (sent && wouldBlock()) return; return drop(); }
        txAt_ += sent;
        if (txAt_ != txSize_) return;
    }
    const int got = recv(client_, rx_ + rxSize_, rxNeed_ - rxSize_, MSG_DONTWAIT);
    if (got <= 0) { if (got && wouldBlock()) return; return drop(); }
    rxSize_ += got;
    if (rxSize_ != rxNeed_) return;
    if (!active()) {
        if (memcmp(rx_, kHello, rxNeed_)) return drop();
        phase_ = Phase::Records;
    } else if (rxNeed_ == 6) {
        const unsigned length = unsigned(rx_[0]) << 8 | rx_[1];
        if (!length || length > kPayload || rxSeq_ == UINT32_MAX || sequence(rx_ + 2) != rxSeq_ + 1) return drop();
        rxNeed_ += length;
        return;
    } else {
        ++rxSeq_;
        const size_t size = raw ? raw(rx_ + 6, rxSize_ - 6, tx_ + 6, kPayload) :
                                 handle(parseRequest(rx_ + 6, rxSize_ - 6), tx_ + 6, kPayload);
        if (size > kPayload || txSeq_ == UINT32_MAX) return drop();
        if (size) {
            ++txSeq_;
            tx_[0] = size >> 8; tx_[1] = size;
            for (unsigned i = 0; i < 4; ++i) tx_[2 + i] = txSeq_ >> (24 - 8 * i);
            txAt_ = 0;
            txSize_ = 6 + size;
        }
    }
    last_ = now;
    rxSize_ = 0;
    rxNeed_ = 6;
}
}
