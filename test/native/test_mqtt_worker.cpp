#include "MqttWorker.h"
#include <cassert>
#include <condition_variable>
#include <chrono>
#include <cstring>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// The fake boundary is the slow broker/socket, not the queue or recovery code.
struct Broker {
    bool up = false, succeed = true, block = false, released = false, entered = false;
    bool writesSucceed = true;
    uint32_t now = 0;
    std::mutex mutex;
    std::condition_variable cv;
    std::vector<std::string> sent, subscriptions;
    uint32_t nowMs() const { return now; }
    bool connected() const { return up; }
    void disconnect() { up = false; }
    bool connect(const mqttio::Config&) {
        std::unique_lock<std::mutex> lock(mutex);
        entered = true;
        cv.notify_all();
        if (block) cv.wait(lock, [&]{return released;});
        return up = succeed;
    }
    bool publish(const char* topic, const char* payload, bool retained) {
        assert(retained);
        if (!writesSucceed) return false;
        sent.emplace_back(std::string(topic) + "=" + payload);
        return true;
    }
    bool subscribe(const char* topic) { subscriptions.emplace_back(topic); return true; }
    bool loop() { return up; }
};
mqttio::Config configured() {
    mqttio::Config cfg{};
    cfg.enabled = true;
    cfg.port = 1883;
    std::strcpy(cfg.host, "broker.local");
    std::strcpy(cfg.base, "esp32fan/test");
    return cfg;
}
int main() {
    // A DNS/TCP stall must not stop the main side from revoking permission.
    mqttio::Mailbox box;
    Broker broker;
    broker.block = true;
    mqttio::Worker<Broker> worker(box, broker);
    auto step = [&](uint32_t now) { broker.now = now; worker.step(now); };
    auto cfg = configured();
    box.configure(cfg);
    std::thread stalled([&]{step(0);});
    { std::unique_lock<std::mutex> lock(broker.mutex);
      assert(broker.cv.wait_for(lock, std::chrono::seconds(2), [&]{return broker.entered;})); }
    unsigned safetyVisits = 0;
    for (unsigned i = 0; i < 5000; ++i) { box.flushConfiguration(); ++safetyVisits; }
    cfg.enabled = false;
    box.configure(cfg); // cannot wait for the blocked broker task
    assert(safetyVisits == 5000 && !box.connected());
    { std::lock_guard<std::mutex> lock(broker.mutex); broker.released = true; }
    broker.cv.notify_all();
    stalled.join();
    assert(broker.sent.empty()); // no online/config after an obsolete connect
    step(1);
    assert(!box.connected());

    // Fresh connection, bounded queue pressure and delivery of retained data.
    cfg.enabled = true;
    box.configure(cfg);
    broker.block = false;
    step(2);
    assert(box.connected());
    assert(broker.sent.front() == "esp32fan/test/availability=online");
    for (const std::string topic : {"fan/+/duty/set", "fan/+/rpm/set", "light/+/mode/set"}) {
        bool found = false;
        for (const auto& subscribed : broker.subscriptions)
            found |= subscribed == "esp32fan/test/" + topic;
        assert(found);
    }
    size_t accepted = 0;
    while (box.publish("esp32fan/test/fan/1/pct", "42", true, 3)) ++accepted;
    assert(accepted > 0 && accepted < 100);
    assert(box.droppedPublications() == 1);
    for (unsigned i = 0; i < 100; ++i) step(4);
    assert(broker.sent.back() == "esp32fan/test/fan/1/pct=42");

    // The main thread alone consumes commands, with generation and age guards.
    worker.receive("esp32fan/test/fan/1/set", reinterpret_cast<const uint8_t*>("42"), 2, 10, 0x30);
    mqttio::Command command{};
    assert(box.command(command, 11));
    assert(std::strcmp(command.payload, "42") == 0 && command.receivedMs == 10);
    worker.receive("esp32fan/test/fan/1/set", reinterpret_cast<const uint8_t*>("99"), 2, 12, 0x30);
    assert(!box.command(command, 1013)); // delayed temperature/control commands expire
    const uint8_t hidden[] = {'4', '2', 0, '9'};
    worker.receive("esp32fan/test/fan/1/set", hidden, sizeof(hidden), 1014, 0x30);
    assert(!box.command(command, 1014));
    for (uint8_t header : {0x31, 0x38, 0x20}) { // retained, duplicate or not a PUBLISH
        worker.receive("esp32fan/test/fan/1/duty/set", reinterpret_cast<const uint8_t*>("19"), 2, 1014, header);
        assert(!box.command(command, 1014));
    }
    worker.receive("esp32fan/test/fan/1/rpm/set", reinterpret_cast<const uint8_t*>("1200"), 4, 1015, 0x30);
    assert(box.command(command, 1015));
    worker.receive("esp32fan/test/fan/1/set", reinterpret_cast<const uint8_t*>("99"), 2, 1020, 0x30);
    box.publish("esp32fan/test/fan/1/pct", "99", true, 1020);
    cfg.port = 1884;
    box.configure(cfg);
    assert(!box.command(command, 1021)); // queued control from previous broker discarded
    const size_t before = broker.sent.size();
    step(1022);
    step(1023);
    for (size_t i = before; i < broker.sent.size(); ++i)
        assert(broker.sent[i] != "esp32fan/test/fan/1/pct=99");
    assert(box.connected());

    // Fast repeated settings changes converge to the latest one even if the
    // small configuration mailbox fills while the worker is not scheduled.
    for (unsigned i = 0; i < 20; ++i) { cfg.port = static_cast<uint16_t>(1900 + i); box.configure(cfg); }
    step(1030);
    assert(!box.connected());
    box.flushConfiguration();
    step(1031);
    assert(box.connected());

    // Failed writes drop ready state and retry later, rather than pretending
    // that queued HA discovery has reached the broker.
    assert(box.publish("esp32fan/test/fan/1/pct", "54", true, 1032));
    broker.writesSucceed = false;
    step(1032);
    assert(!box.connected());
    broker.writesSucceed = true;
    step(1033);
    assert(!box.connected());
    step(11033);
    assert(box.connected());
    // A remote disconnect followed by an immediate reconnect may leave a
    // still-fresh command from the old session in the control mailbox.
    worker.receive("esp32fan/test/fan/1/duty/set", reinterpret_cast<const uint8_t*>("41"), 2, 21032, 0x30);
    broker.up = false;
    step(21033);
    assert(box.connected());
    assert(!box.command(command, 21034)); // only 2 ms old, but different connection
    // Retained HA entity definitions must survive transport delay. Periodic
    // telemetry may expire, but silently expiring discovery loses entities.
    assert(box.publish("homeassistant/fan/test_f1/config", "entity", true, 21034, 0));
    assert(box.publish("esp32fan/test/fan/1/pct", "stale", true, 21034));
    step(24035);
    assert(broker.sent.back() == "homeassistant/fan/test_f1/config=entity");
    std::cout << "MQTT worker stall, bounded queues, stale work and reconnect tests passed\n";
}
