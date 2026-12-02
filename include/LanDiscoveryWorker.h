#pragma once
#include "TaskMailbox.h"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace landiscovery {
struct Config {
    bool enabled = false;
    char id[13] = {}, target[48] = {}, version[32] = {};
    uint16_t webPort = 0, otaPort = 0;
};
struct Configuration { Config value{}; uint32_t generation = 0; };
template<class Adapter> class Worker;
class Mailbox {
public:
    // Main task only. No SDK/mDNS call or synchronization wait is allowed here.
    void configure(const Config& config) {
        if (haveConfig_ && equal(config, pending_.value)) { flush(); return; }
        haveConfig_ = true;
        pending_.value = config;
        if (++pending_.generation == 0) ++pending_.generation;
        generation_.store(pending_.generation, std::memory_order_release);
        needsCopy_ = true;
        flush();
    }
    void flush() {
        if (needsCopy_ && queue_.push(pending_)) needsCopy_ = false;
    }
private:
    template<class Adapter> friend class Worker;
    static bool equal(const Config& a, const Config& b) {
        return a.enabled == b.enabled && a.webPort == b.webPort && a.otaPort == b.otaPort &&
            !std::strcmp(a.id,b.id) && !std::strcmp(a.target,b.target) && !std::strcmp(a.version,b.version);
    }
    taskmailbox::Queue<Configuration,4> queue_;
    Configuration pending_{};
    std::atomic<uint32_t> generation_{0};
    bool haveConfig_ = false, needsCopy_ = false;
};

// Worker task only. ESP-IDF hostname/service APIs can wait indefinitely on an
// internal semaphore. Separate ownership isolates this from cooling AND MQTT.
template<class Adapter> class Worker {
public:
    Worker(Mailbox& mailbox, Adapter& adapter) : mailbox_(mailbox), adapter_(adapter) {}
    void step(uint32_t now) {
        Configuration next;
        bool changed = false;
        for (unsigned n=0; n<4 && mailbox_.queue_.pop(next); ++n) {
            config_ = next; changed = true;
        }
        if (changed) { stop(); retryPending_ = false; }
        if (!current()) { stop(); return; }
        if (active_) return;
        if (retryPending_ && static_cast<uint32_t>(now-retryAt_) < 5000U) return;
        retryAt_ = now; retryPending_ = true;
        if (!adapter_.begin()) return;
        initialized_ = true;
        if (!current()) { stop(); return; }
        char hostname[24];
        std::snprintf(hostname, sizeof(hostname), "fanargb-%s", config_.value.id);
        if (!adapter_.hostname(hostname) || !current()) { stop(); return; }
        if (!adapter_.advertise(config_.value) || !current()) { stop(); return; }
        active_ = true;
        retryPending_ = false;
    }
private:
    bool current() const {
        return config_.value.enabled && config_.generation &&
            config_.generation == mailbox_.generation_.load(std::memory_order_acquire);
    }
    void stop() {
        if (initialized_) adapter_.end();
        initialized_ = active_ = false;
    }
    Mailbox& mailbox_;
    Adapter& adapter_;
    Configuration config_{};
    bool initialized_ = false, active_ = false, retryPending_ = false;
    uint32_t retryAt_ = 0;
};
}
