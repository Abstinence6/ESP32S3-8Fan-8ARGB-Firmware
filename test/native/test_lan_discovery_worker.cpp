#include "LanDiscoveryWorker.h"
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <iostream>
#include <mutex>
#include <thread>

struct Advertiser {
    bool blockHostname = false, entered = false, released = false;
    bool initialized = false, advertised = false, succeeds = true;
    unsigned additions = 0;
    landiscovery::Config visible{};
    std::mutex mutex;
    std::condition_variable cv;
    bool begin() { initialized = true; return true; }
    bool hostname(const char*) {
        std::unique_lock<std::mutex> lock(mutex);
        entered = true; cv.notify_all();
        if (blockHostname) cv.wait(lock, [&]{return released;});
        return true;
    }
    bool advertise(const landiscovery::Config& config) {
        if (!succeeds) return false;
        advertised = true; visible = config; ++additions; return true;
    }
    void end() { initialized = false; advertised = false; }
};
int main() {
    landiscovery::Mailbox mailbox;
    Advertiser advertiser;
    landiscovery::Worker<Advertiser> worker(mailbox, advertiser);
    landiscovery::Config config{};
    config.enabled = true;
    std::strcpy(config.id, "123456789abc");
    std::strcpy(config.target, "FANARGB-OTA-V1:N16R8-PROTO2-DC");
    std::strcpy(config.version, "development");
    config.webPort = 8080;
    mailbox.configure(config);
    advertiser.blockHostname = true;
    std::thread blocked([&]{worker.step(0);});
    { std::unique_lock<std::mutex> lock(advertiser.mutex);
      assert(advertiser.cv.wait_for(lock,std::chrono::seconds(2),[&]{return advertiser.entered;})); }
    // A stalled mDNS semaphore cannot delay disabling LAN/entering OTA in the
    // control task. Revocation prevents service creation when it returns.
    config.enabled = false;
    mailbox.configure(config);
    for (unsigned i = 0; i < 5000; ++i) mailbox.flush();
    { std::lock_guard<std::mutex> lock(advertiser.mutex); advertiser.released = true; }
    advertiser.cv.notify_all();
    blocked.join();
    assert(!advertiser.initialized && !advertiser.advertised && advertiser.additions == 0);
    worker.step(1);
    assert(!advertiser.advertised);

    config.enabled = true;
    config.otaPort = 8765;
    mailbox.configure(config);
    advertiser.blockHostname = false;
    worker.step(2);
    assert(advertiser.advertised);
    assert(std::strcmp(advertiser.visible.id, "123456789abc") == 0);
    assert(advertiser.visible.webPort == 8080 && advertiser.visible.otaPort == 8765);
    config.webPort = 0;
    mailbox.configure(config);
    worker.step(3);
    assert(advertiser.visible.webPort == 0); // advertise optional service OFF
    config.enabled = false;
    mailbox.configure(config);
    worker.step(4);
    assert(!advertiser.advertised && !advertiser.initialized);

    // A pending newest state survives saturation and wins over stale queued
    // advertisements when the worker resumes after a blocked SDK call.
    config.enabled = true;
    for (unsigned i = 0; i < 20; ++i) { config.webPort = static_cast<uint16_t>(8000 + i); mailbox.configure(config); }
    worker.step(5);
    assert(!advertiser.advertised);
    mailbox.flush();
    worker.step(6);
    assert(advertiser.visible.webPort == 8019);
    // Failed add-service calls release initialized mDNS resources and retry
    // at a bounded interval, without any work in the controller task.
    config.otaPort = 0; mailbox.configure(config);
    advertiser.succeeds = false;
    worker.step(7);
    assert(!advertiser.initialized && !advertiser.advertised);
    advertiser.succeeds = true;
    worker.step(5006);
    assert(!advertiser.advertised);
    worker.step(5007);
    assert(advertiser.advertised);
    std::cout << "mDNS worker semaphore stall, revocation and mailbox tests passed\n";
}
