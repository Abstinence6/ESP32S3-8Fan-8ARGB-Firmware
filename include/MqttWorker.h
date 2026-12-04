#pragma once
#include "TaskMailbox.h"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace mqttio {
using taskmailbox::Queue;
struct Config {
    bool enabled = false;
    uint16_t port = 0;
    char host[64] = {}, user[32] = {}, password[64] = {}, base[40] = {};
};
struct Configuration { uint32_t generation = 0; Config value{}; };
struct Publication {
    uint32_t generation = 0, createdMs = 0, lifetimeMs = 2500;
    bool retained = true;
    char topic[120] = {}, payload[1400] = {};
};
struct Command {
    uint32_t generation = 0, connection = 0, receivedMs = 0;
    char topic[120] = {}, payload[48] = {};
};
template<class Broker> class Worker;
class Mailbox {
public:
    // Main-task only. Revocation is immediate even while DNS/connect/write is
    // stalled: the worker may finish that call but cannot authorize old work.
    void configure(const Config& config) {
        if (haveDesired_ && equal(desired_.value, config)) return;
        haveDesired_ = true;
        desired_.value = config;
        if (++desired_.generation == 0) ++desired_.generation;
        generation_.store(desired_.generation, std::memory_order_release);
        connectedGeneration_.store(0, std::memory_order_release);
        pending_ = true;
        flushConfiguration();
    }
    void flushConfiguration() {
        if (pending_ && configurations_.push(desired_)) pending_ = false;
    }
    bool connected() const {
        const uint32_t generation = generation_.load(std::memory_order_acquire);
        return generation && connectedGeneration_.load(std::memory_order_acquire) == generation;
    }
    uint32_t connectionSerial() const { return connections_.load(std::memory_order_acquire); }
    bool publish(const char* topic, const char* payload, bool retained, uint32_t now, uint32_t lifetimeMs = 2500) {
        if (!connected() || !topic || !payload) return false;
        Publication packet;
        const size_t topicLen = std::strlen(topic), length = std::strlen(payload);
        if (topicLen >= sizeof(packet.topic) || length >= sizeof(packet.payload)) return false;
        packet.generation = generation_.load(std::memory_order_acquire);
        packet.createdMs = now;
        packet.lifetimeMs = lifetimeMs;
        packet.retained = retained;
        std::memcpy(packet.topic, topic, topicLen + 1);
        std::memcpy(packet.payload, payload, length + 1);
        if (outgoing_.push(packet)) return true;
        ++droppedPublications_; // only main writes or reads this counter
        return false;
    }
    bool command(Command& result, uint32_t now) {
        for (unsigned n = 0; n < 8 && incoming_.pop(result); ++n) {
            if (result.generation == generation_.load(std::memory_order_acquire) &&
                connected() && result.connection == connectionSerial() &&
                static_cast<uint32_t>(now - result.receivedMs) <= 1000U)
                return true;
        }
        return false;
    }
    uint32_t droppedPublications() const { return droppedPublications_; }
    uint32_t droppedCommands() const { return droppedCommands_.load(std::memory_order_relaxed); }
private:
    template<class Broker> friend class Worker;
    static bool equal(const Config& a, const Config& b) {
        return a.enabled == b.enabled && a.port == b.port &&
            !std::strcmp(a.host,b.host) && !std::strcmp(a.user,b.user) &&
            !std::strcmp(a.password,b.password) && !std::strcmp(a.base,b.base);
    }
    Queue<Configuration, 4> configurations_;
    Queue<Publication, 24> outgoing_;
    Queue<Command, 8> incoming_;
    Configuration desired_{};
    bool pending_ = false, haveDesired_ = false;
    std::atomic<uint32_t> generation_{0}, connectedGeneration_{0}, connections_{0};
    std::atomic<uint32_t> droppedCommands_{0};
    uint32_t droppedPublications_ = 0;
};

// All methods in this class, including the receive callback, are worker-task
// only. The broker is the platform adapter and owns every network call.
template<class Broker> class Worker {
public:
    Worker(Mailbox& box, Broker& broker) : box_(box), broker_(broker) {}
    void receive(const char* topic, const uint8_t* bytes, unsigned length, uint32_t now, int header) {
        // A live QoS 0 PUBLISH has no flags. In particular, don't act on the
        // broker's retained replay when subscribing/reconnecting.
        if (header != 0x30 || !current() || !box_.connected() || !topic || !bytes ||
            !length || length >= sizeof(Command::payload) ||
            std::strlen(topic) >= sizeof(Command::topic) || std::memchr(bytes, 0, length)) return;
        Command command;
        command.generation = config_.generation;
        command.connection = box_.connectionSerial();
        command.receivedMs = now;
        std::strcpy(command.topic, topic);
        std::memcpy(command.payload, bytes, length);
        if (!box_.incoming_.push(command)) box_.droppedCommands_.fetch_add(1, std::memory_order_relaxed);
    }
    void step(uint32_t now) {
        Configuration next;
        bool changed = false;
        // Drain a bounded configuration burst, keeping the newest copied state.
        for (unsigned n = 0; n < 4 && box_.configurations_.pop(next); ++n) {
            config_ = next;
            changed = true;
        }
        if (changed) {
            box_.connectedGeneration_.store(0, std::memory_order_release);
            broker_.disconnect();
            retryPending_ = false;
        }
        if (!current()) {
            if (broker_.connected()) broker_.disconnect();
            box_.connectedGeneration_.store(0, std::memory_order_release);
            return;
        }
        if (!broker_.connected()) {
            box_.connectedGeneration_.store(0, std::memory_order_release);
            if (retryPending_ && static_cast<uint32_t>(now - retryAt_) < 10000U) return;
            retryPending_ = true;
            const bool ok = broker_.connect(config_.value);
            retryAt_ = broker_.nowMs();
            if (!ok || !current()) { fail(); return; }
            char topic[120];
            std::snprintf(topic, sizeof(topic), "%s/availability", config_.value.base);
            if (!broker_.publish(topic, "online", true) || !current()) { fail(); return; }
            for (const char* suffix : {
                    "fan/+/set", "fan/+/power/set", "fan/+/mode/set", "fan/+/duty/set", "fan/+/rpm/set",
                    "fan/+/temp/set", "fan/+/temp2/set", "light/+/set", "light/+/mode/set",
                    "light/+/rgb/set", "light/+/effect/set", "light/+/brightness/set",
                    "group/+/set", "group/+/effect/set", "group/+/brightness/set", "group/+/speed/set",
                    "all/argb/set", "all/fans/set", "reactive/+/set", "pc/set", "profile/set", "audio/set"}) {
                if (!current()) { fail(); return; }
                std::snprintf(topic, sizeof(topic), "%s/%s", config_.value.base, suffix);
                if (!broker_.subscribe(topic)) { fail(); return; }
            }
            if (!current()) { fail(); return; }
            box_.connections_.fetch_add(1, std::memory_order_release);
            box_.connectedGeneration_.store(config_.generation, std::memory_order_release);
        }
        if (!broker_.loop() || !current()) { fail(); return; }
        Publication packet;
        for (unsigned n = 0; n < 4 && box_.outgoing_.pop(packet); ++n) {
            if (!current()) { fail(); return; }
            if (packet.generation != config_.generation ||
                (packet.lifetimeMs && static_cast<uint32_t>(broker_.nowMs() - packet.createdMs) > packet.lifetimeMs)) continue;
            if (!broker_.publish(packet.topic, packet.payload, packet.retained)) { fail(); return; }
        }
    }
private:
    bool current() const {
        return config_.value.enabled && config_.generation &&
            config_.generation == box_.generation_.load(std::memory_order_acquire);
    }
    void fail() {
        box_.connectedGeneration_.store(0, std::memory_order_release);
        broker_.disconnect();
        retryAt_ = broker_.nowMs();
        retryPending_ = true;
    }
    Mailbox& box_;
    Broker& broker_;
    Configuration config_{};
    uint32_t retryAt_ = 0;
    bool retryPending_ = false;
};
}
