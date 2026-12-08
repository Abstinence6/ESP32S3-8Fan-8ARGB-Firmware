#include "C6Lan.h"
#include <cassert>
#include <cstring>
#include <initializer_list>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>

using namespace lightlan;

static Request parse(const char* text) {
    return parseRequest(reinterpret_cast<const uint8_t*>(text), strlen(text));
}

#ifdef FANARGB_TEST_C6_LOOPBACK
static unsigned dispatched;
static size_t handle(Request request, char* out, size_t capacity) {
    const char* result = request.verb == Verb::Ping ? "PONG 5\r\n" : "ERR LAN route\r\n";
    assert(capacity >= strlen(result));
    ++dispatched;
    memcpy(out, result, strlen(result));
    return strlen(result);
}

static void testSocket() {
    const auto local = inet_addr("127.0.0.1"), mask = inet_addr("255.255.255.0");
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = local;
    int probe = socket(AF_INET, SOCK_STREAM, 0);
    assert(probe >= 0 && !bind(probe, reinterpret_cast<sockaddr*>(&address), sizeof(address)));
    socklen_t size = sizeof(address);
    assert(!getsockname(probe, reinterpret_cast<sockaddr*>(&address), &size));
    close(probe);
    Transport transport(ntohs(address.sin_port));
    uint32_t now = 0;
    auto poll = [&] { transport.poll(++now, local, mask, handle); };
    poll();
    assert(transport.listening());
    auto connectFrom = [&](const char* ip) {
        const int fd = socket(AF_INET, SOCK_STREAM, 0);
        assert(fd >= 0);
        sockaddr_in source{};
        source.sin_family = AF_INET;
        source.sin_addr.s_addr = inet_addr(ip);
        assert(!bind(fd, reinterpret_cast<sockaddr*>(&source), sizeof(source)));
        assert(!connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)));
        return fd;
    };
    char response[1024];
    for (const char* ip : {"127.0.1.2", "127.0.0.1"}) {
        const int rejected = connectFrom(ip);
        poll();
        assert(recv(rejected, response, sizeof(response), MSG_DONTWAIT) == 0);
        close(rejected);
    }
    int fd = connectFrom("127.0.0.2");
    const auto write = [&](const char* data, size_t len) { assert(send(fd, data, len, 0) == static_cast<ssize_t>(len)); };
    const auto read = [&](size_t len) { assert(recv(fd, response, len, MSG_WAITALL | MSG_DONTWAIT) == static_cast<ssize_t>(len)); };
    poll();
    read(sizeof(kHello) - 1);
    assert(!memcmp(response, kHello, sizeof(kHello) - 1));
    write(kHello, 2); poll(); assert(!transport.active());
    write(kHello + 2, sizeof(kHello) - 3); poll(); assert(transport.active());
    write("\0\5\0\0\0\1PING\n", 3); poll(); assert(!dispatched);
    write("\0\5\0\0\0\1PING\n" + 3, 8); poll(); poll(); poll();
    read(14);
    assert(!memcmp(response, "\0\10\0\0\0\1PONG 5\r\n", 14));
    write("\0\7\0\0\0\2PC ON\r\n", 13); poll(); poll(); poll();
    read(21);
    assert(!memcmp(response, "\0\17\0\0\0\2ERR LAN route\r\n", 21));
    write("\0\5\0\0\0\2PING\n", 11); poll(); // duplicate sequence closes before dispatch
    assert(!transport.active() && dispatched == 2);
    close(fd);
    fd = connectFrom("127.0.0.2");
    poll();
    transport.poll(now + 5000, local, mask, handle);
    assert(!transport.active());
    close(fd);
    fd = connectFrom("127.0.0.2");
    poll();
    read(sizeof(kHello) - 1);
    write(kHello, sizeof(kHello) - 1);
    poll();
    assert(transport.active());
    transport.poll(now + 20000, local, mask, handle);
    assert(!transport.active() && dispatched == 2);
    close(fd);
    transport.poll(now, 0, 0, handle);
    assert(!transport.listening());
}
#endif

int main() {
    assert(parse("VERSION?\n").verb == Verb::Version);
    assert(parse("PCHEARTBEAT\n").verb==Verb::PcHeartbeat);
    assert(parse("PCPRESENCE?\n").verb==Verb::PcPresenceRead);
    assert(parse("PCHEARTBEAT extra\n").verb==Verb::Rejected);
    assert(parse("PCPRESENCE? extra\n").verb==Verb::Rejected);
    assert(parse("PC STATUS\n").verb == Verb::PowerStatus);
    auto color = parse("LED 8 255 0 17\n");
    assert(color.verb == Verb::Color && color.channel == 8 && color.r == 255 && color.g == 0 && color.b == 17);
    const auto fan=parse("FANLED 8 128 42\n");
    assert(fan.verb==Verb::FanSet && fan.channel==8 && fan.fan.ring==128 && fan.fan.hub==42);
    assert(parse("FANLED? 1\n").verb==Verb::FanRead);
    for(const char* text : {"FANLED 1 0 170\n","FANLED 1 170 0\n","FANLED 1 1 0\n"})
        assert(parse(text).verb==Verb::FanSet);
    for(const char* text : {"FANLED? 0\n","FANLED? 9\n","FANLED? 1 extra\n","FANLED 1 0 0\n",
                           "FANLED 1 170 1\n","FANLED 1 -1 31\n","FANLED 1 1\n","FANLED 1 1 1 extra\n"})
        assert(parse(text).verb==Verb::Rejected);
    for (auto good : {"FX? 1\n", "FX SAVE 1 1\n", "FX SET 8 1 255 1 15 2 30 40 10 255 1\n",
                      "FXGROUP SET 1 11 64 10000 0 1 255 2 3 4 5 6 10 255 1 2 8 1 359 0 1 2 3 4 5 6 515 453 40 40 40 40 40 40 40 40 40 40 40 40 40 40\n",
                      "FXGROUP SAVE 1 0\n", "FXGROUP STOP 8\n", "FXGROUP START 2\n", "FXGROUP? 8\n",
                      "PINCFG FULL?\n", "STRIP 1 170\n", "STRIPCFG? 1\n", "REVERSE 2 1\n", "ARGBSTATUS\n",
                      "BRIGHT 8 255\n", "IDENTIFY 1\n", "LEDCAL 1 0\n"})
        assert(parse(good).verb != Verb::Rejected);
    for (auto bad : {"LED 0 1 2 3\n", "LED 1 256 2 3\n", "LED 1 1 2 3 EXTRA\n", "PC FORCE\n", "PC ON\n",
                     "PC OFF\n", "OTA ARM\n", "OTA?\n", "PINCFG REBOOT\n", "PINCFG SET 18 -1 -1 -1 -1 -1 -1 -1\n",
                     "WIFI SETHEX 00 -\n", "MQTT CONFIG?\n", "LAN ON\n", "RGBNET ON\n", "STRIP 1 171\n", "STRIP 1 0\n",
                     "FX SAVE\n", "FX STOP 1\n", "FXGROUP SET 1 0 0 0 0 1 1 1 1 1 1 1 1 1 0 2 1 1 0 0 0 0 0 0 0 0\n",
                     "FAN 1 50\n", "PUMP?\n", "META?\n", "RVAL 1 1\n", "AUDIO 1 1 1 1\n", "PING\nLEDS\n"})
        assert(parse(bad).verb == Verb::Rejected);
    const uint8_t embedded[] = {'P','I','N','G',0,'\n'};
    assert(parseRequest(embedded, sizeof(embedded)).verb == Verb::Rejected);
    assert(trustedAddress(inet_addr("192.168.0.4")) && trustedAddress(inet_addr("172.31.1.4")));
    assert(trustedAddress(inet_addr("10.1.2.3")) && !trustedAddress(inet_addr("172.32.1.4")));
    assert(!trustedAddress(inet_addr("127.0.0.1")) && !trustedAddress(inet_addr("8.8.8.8")));
#ifdef FANARGB_TEST_C6_LOOPBACK
    testSocket();
#endif
}
