#pragma once
#include <stddef.h>
#include <stdint.h>
#include "ArgbEffects.h"

namespace lightlan {
constexpr uint16_t kPort = 8766;
constexpr size_t kPayload = 2048;
constexpr char kHello[] = "FANARGB-LAN-2\n";
enum class Verb { Rejected, Ping, Version, Wifi, Counts, ArgbState, PowerStatus, PcHeartbeat, PcPresenceRead, Color, AllColor, Off, AllOff, Rainbow,
                  FxRead, FxSet, FxSave, GroupRead, GroupSet, GroupStart, GroupStop, GroupSave,
                  StripRead, StripCount, Reverse, FanRead, FanSet, Bright, BudgetRead, Identify, Calibrate, PinsRead, PinsReadAll };
struct Request {
    Verb verb = Verb::Rejected;
    uint8_t channel = 0, r = 0, g = 0, b = 0;
    uint16_t value = 0; // strip count, boolean, brightness or group fade
    argbeffects::FanGeometry fan = {};
    argbeffects::Group group = {}; // a single effect uses only group.scene
};
Request parseRequest(const uint8_t* bytes, size_t size);
bool trustedAddress(uint32_t address); // network-order IPv4
bool sameSubnetPeer(uint32_t peer, uint32_t local, uint32_t mask);

class Transport {
public:
    using Handler = size_t (*)(Request, char*, size_t);
    using RawHandler = size_t (*)(const uint8_t*, size_t, char*, size_t);
    explicit Transport(uint16_t port = kPort) : port_(port) {}
    Transport(const Transport&) = delete;
    Transport& operator=(const Transport&) = delete;
    ~Transport() { suspend(); }
    void poll(uint32_t now, uint32_t local, uint32_t mask, Handler handle);
    void pollRaw(uint32_t now, uint32_t local, uint32_t mask, RawHandler handle);
    bool connected() const { return client_ >= 0; }
    uint32_t connectionId() const { return connectionId_; }
    uint32_t peerAddress() const { return peer_; }
    void otaWindow(bool active) { otaWindow_ = active; }
    void suspend();
    bool listening() const { return listener_ >= 0; }
    bool active() const { return phase_ == Phase::Records; }
private:
    enum class Phase { Idle, Hello, Records };
    void drop();
    bool open(uint32_t local, uint32_t mask);
    void receive(uint32_t now, uint32_t local, uint32_t mask, Handler handle, RawHandler raw);
    uint16_t port_;
    int listener_ = -1, client_ = -1;
    uint32_t local_ = 0, mask_ = 0, last_ = 0, rxSeq_ = 0, txSeq_ = 0;
    uint32_t lastBind_ = 0;
    uint32_t connectionId_ = 0, peer_ = 0;
    bool otaWindow_ = false;
    bool retryBind_ = false;
    Phase phase_ = Phase::Idle;
    uint8_t rx_[6 + kPayload] = {};
    char tx_[6 + kPayload] = {};
    size_t rxSize_ = 0, rxNeed_ = 0, txAt_ = 0, txSize_ = 0;
};
}
