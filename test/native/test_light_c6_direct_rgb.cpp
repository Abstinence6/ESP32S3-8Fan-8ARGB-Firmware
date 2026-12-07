#include "C6DirectRgb.h"
#include <cassert>
#include <cstring>
#include <initializer_list>
#ifdef FANARGB_TEST_C6_RGB_SOCKET
#include <arpa/inet.h>
#include <unistd.h>
#include "ArgbController.h"
#include "seed_light_c6_pins.h"
#endif

using namespace lightrgb;
#ifdef FANARGB_TEST_C6_RGB_SOCKET
static void testSocket(const uint8_t* packet, size_t size) {
    seedLightC6Pins("18 -1 -1 -1 -1 -1 -1 23");
    ArgbController leds;
    assert(leds.begin());
    const auto local = inet_addr("127.0.0.1"), mask = inet_addr("255.255.255.0");
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(FANARGB_TEST_C6_DDP_PORT);
    dst.sin_addr.s_addr = local;
    const auto open = [](const char* ip) {
        sockaddr_in src{};
        src.sin_family = AF_INET;
        src.sin_addr.s_addr = inet_addr(ip);
        int fd = socket(AF_INET, SOCK_DGRAM, 0);
        assert(fd >= 0 && !bind(fd, reinterpret_cast<sockaddr*>(&src), sizeof(src)));
        return fd;
    };
    const int owner = open("127.0.0.2"), other = open("127.0.0.3"), outside = open("127.0.1.2");
    const auto send = [&](int fd) {
        assert(sendto(fd, packet, size, 0, reinterpret_cast<sockaddr*>(&dst), sizeof(dst)) == ssize_t(size));
    };
    const auto poll = [&] { lightrgb::poll(leds, millis(), local, mask); };
    const auto mode = [&] { return leds.getMode(7); };
    assert(!listening());
    poll();
    assert(listening());
    send(outside); poll();
    assert(mode() == ArgbController::Mode::Off && !owns(7));
    const auto render = [&] { for (unsigned i = 0; i < 2; ++i) { mock::currentMs += 6; leds.update(millis()); } };
    assert(leds.setFirstPixelCalibration(7, true, millis()));
    render();
    assert(Adafruit_NeoPixel::shown(23)[0] == 0x404040);
    send(owner); poll();
    assert(mode() == ArgbController::Mode::External && owns(7));
    const auto leasedAt = millis();
    render();
    // A valid stream must preempt a calibration overlay started before its lease.
    assert(Adafruit_NeoPixel::shown(23)[0] == 0x12abff);
    mock::currentMs = leasedAt + 2499;
    send(other); poll(); // cannot renew original lease
    send(owner); poll(); // duplicate sequence cannot renew either
    ++mock::currentMs; poll();
    assert(mode() == ArgbController::Mode::Off && !owns(7));
    send(other); poll();
    assert(owns(7));
    // Match USB's successful frame then ownership callback order.
    assert(leds.setPixels(7, packet + 10, 1));
    takeUsb(7);
    send(other); poll();
    assert(!owns(7));
    stop(leds);
    assert(!listening() && mode() == ArgbController::Mode::External);
    leds.setOff(7);
    poll(); send(other); poll();
    assert(owns(7));
    lightrgb::poll(leds, millis(), 0, 0);
    assert(!listening() && !owns(7) && mode() == ArgbController::Mode::Off);
    close(owner); close(other); close(outside);
}
#endif

int main() {
    const uint8_t ddp[] = {0x41, 0x02, 1, 8, 0, 0, 0, 0, 0, 3, 0x12, 0xab, 0xff};
    auto frame = decode(Protocol::Ddp, ddp, sizeof(ddp));
    assert(frame.channel == 8 && frame.count == 1 && frame.rgb[1] == 0xab);
    assert(!decode(Protocol::Ddp, ddp, sizeof(ddp) - 1).count);
    uint8_t invalid[sizeof(ddp)];
    memcpy(invalid, ddp, sizeof(ddp)); invalid[7] = 1;
    assert(!decode(Protocol::Ddp, invalid, sizeof(invalid)).count);
    uint8_t sacn[129] = {};
    sacn[1] = 16; memcpy(sacn + 4, "ASC-E1.17\0\0\0", 12);
    for (unsigned p : {16U, 38U, 115U}) { sacn[p] = 0x70; sacn[p+1] = sizeof(sacn) - p; }
    sacn[21] = 4; sacn[43] = 2;
    sacn[22] = 3; // CID
    sacn[111] = 255; sacn[114] = 1;
    sacn[117] = 2; sacn[118] = 0xa1; sacn[122] = 1; sacn[124] = 4;
    frame = decode(Protocol::Sacn, sacn, sizeof(sacn));
    assert(frame.channel == 1 && frame.count == 1 && frame.sequence == 255 && frame.cid[0] == 3);
    sacn[112] = 0x80;
    assert(!decode(Protocol::Sacn, sacn, sizeof(sacn)).count);

    Lease lease;
    Source a{Protocol::Sacn, 1, {3}}, b{Protocol::Sacn, 1, {4}}, c{Protocol::Ddp, 1, {}};
    assert(lease.accepts(a, 255, UINT32_MAX - 1));
    lease.commit(a, 255, UINT32_MAX - 1);
    assert(!lease.accepts(a, 255, 0));
    assert(lease.accepts(a, 0, 0));
    assert(!lease.accepts(b, 0, 0) && !lease.accepts(c, 0, 0));
    lease.commit(a, 0, 0);
    assert(!lease.accepts(a, 240, 1));
    assert(!lease.expired(2499) && lease.expired(2500));
    assert(lease.accepts(c, 0, 2500));
    lease.clear();
    assert(!lease.owned() && lease.accepts(b, 250, 0));
#ifdef FANARGB_TEST_C6_RGB_SOCKET
    testSocket(ddp, sizeof(ddp));
#endif
}
