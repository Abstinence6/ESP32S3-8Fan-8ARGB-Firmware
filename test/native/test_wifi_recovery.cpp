#include "WifiRecovery.h"
#include <cassert>
#include <cstdint>
#include <iostream>

using wifi_recovery::State;
using wifi_recovery::Action;
using wifi_recovery::Recovery;
int main() {
    // A slow association must not be restarted by an arbitrary periodic timer.
    Recovery wifi;
    assert(wifi.state() == State::Disabled);
    assert(wifi.enable(100) == Action::Connect);
    assert(wifi.attempts() == 1);
    assert(wifi.poll(15099, false) == Action::None);
    assert(wifi.poll(15100, false) == Action::Disconnect);
    assert(wifi.state() == State::Backoff);
    assert(wifi.poll(16099, false) == Action::None);
    assert(wifi.poll(16100, false) == Action::Connect);
    assert(wifi.attempts() == 2);
    wifi.associated(16200);
    assert(wifi.state() == State::WaitIp);
    assert(wifi.poll(31199, false) == Action::None);
    assert(wifi.poll(31200, false) == Action::Disconnect);
    assert(wifi.backoffMs() == 2000);
    assert(wifi.poll(33200, false) == Action::Connect);
    wifi.gotIp(33300);
    assert(wifi.state() == State::Connected);
    wifi.disconnected(33400, 201);
    assert(wifi.drops() == 1 && wifi.reason() == 201);
    assert(wifi.backoffMs() == 4000); // flapping never resets retry history
    wifi.disconnected(33401, 202);
    assert(wifi.drops() == 1);       // one outage, even with repeated events
    assert(wifi.poll(37400, false) == Action::Connect);
    wifi.gotIp(37500);
    wifi.poll(67500, true);
    wifi.lostIp(67501);
    assert(wifi.drops() == 2 && wifi.state() == State::WaitIp);
    assert(wifi.poll(82501, false) == Action::Disconnect);
    assert(wifi.backoffMs() == 1000); // a stable connection resets failures
    wifi.disable();
    assert(wifi.poll(100000, true) == Action::None);
    assert(wifi.state() == State::Disabled);
    wifi.gotIp(100001);
    assert(wifi.state() == State::Disabled); // delayed event after WIFI OFF

    // Deadlines and elapsed durations survive the 32-bit millisecond wrap.
    Recovery wrap;
    const uint32_t start = UINT32_MAX - 500U;
    wrap.enable(start);
    assert(wrap.poll(start + 14999U, false) == Action::None);
    assert(wrap.poll(start + 15000U, false) == Action::Disconnect);
    assert(wrap.poll(start + 16000U, false) == Action::Connect);
    // A missed GOT_IP event is repaired by readback; a lost link leaves READY.
    assert(wrap.poll(start + 16001U, true) == Action::None);
    assert(wrap.state() == State::Connected);
    assert(wrap.poll(start + 16002U, false) == Action::Disconnect);
    assert(wrap.state() == State::Backoff && wrap.drops() == 1);
    // Repeated KEEP while an association is pending never starts it again.
    Recovery keep;
    keep.enable(0);
    assert(keep.reconnect(100) == Action::None);
    keep.associated(200);
    assert(keep.reconnect(300) == Action::None);
    keep.gotIp(400);
    assert(keep.reconnect(500) == Action::None);
    keep.disconnected(600, 202);
    assert(keep.reconnect(700) == Action::None); // retry policy remains owner
    // A replaced SSID cancels old events during a short settle interval.
    assert(keep.replace(800) == Action::Disconnect);
    keep.disconnected(801, 8);
    keep.gotIp(802);
    assert(keep.state() == State::Backoff);
    assert(keep.poll(1049, false) == Action::None);
    assert(keep.poll(1050, false) == Action::Connect);
    // Retry cap is bounded even through a long outage.
    for (unsigned i = 0; i < 20; ++i) {
        keep.disconnected(2000U + i * 100000U, 201);
        assert(keep.backoffMs() <= 30000);
        keep.poll(100000U + i * 100000U, false);
    }
    std::cout << "Wi-Fi recovery state, deadlines and wrap tests passed\n";
}
