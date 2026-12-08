#pragma once
#include "LightMqttWire.h"
#include "TaskMailbox.h"
#include <Arduino.h>
#include <atomic>
#include <mqtt_client.h>

namespace lightnet {
class LightMqtt {
public:
    template<class Settings> void updateLink(bool link, const Settings& settings, const char* base) {
        const bool enabled = link && settings.mqtt;
        if (desired_.enabled != enabled || (enabled && (desired_.port != settings.port ||
            strcmp(desired_.host, settings.host) || strcmp(desired_.user, settings.user) ||
            strcmp(desired_.password, settings.password)))) {
            desired_ = Config{};
            desired_.enabled = enabled;
            if (enabled) {
                desired_.port = settings.port;
                strcpy(desired_.host, settings.host);
                strcpy(desired_.user, settings.user);
                strcpy(desired_.password, settings.password);
                strcpy(desired_.base, base);
            }
            desired_.generation = generation_.fetch_add(1, std::memory_order_acq_rel) + 1;
            pending_ = true;
        }
        if (enabled && !task_ && (!tried_ || millis() - attempt_ >= 5000U)) {
            tried_ = true; attempt_ = millis();
            xTaskCreate(run, "light-broker", 6144, this, 1, &task_);
        }
        if (task_ && pending_ && configs_.push(desired_)) pending_ = false;
    }
    bool connected() const {
        return desired_.enabled && activeGeneration_.load() == desired_.generation && session_.load() != 0;
    }
    void poll(ArgbController& leds, bool discovery, uint32_t now);
private:
    struct Config {
        uint32_t generation = 0;
        bool enabled = false;
        uint16_t port = 0;
        char host[64] = {}, user[32] = {}, password[64] = {}, base[40] = {};
    };
    struct Snapshot {
        uint32_t generation = 0, session = 0, when = 0;
        bool discovery = false;
        LightState zones[board::kChannelCount];
        GroupState groups[board::kChannelCount];
        lightpower::Status pc;
        lightpresence::Policy policy;
        lightpresence::State presence=lightpresence::State::Unarmed;
        lightpresence::HostState host=lightpresence::HostState::Unknown;
        uint16_t budget=0,dimensions[3]={};
        bool master=true,standby=false,output=true;
    };
    static_assert(sizeof(Snapshot)<=2048,"Bounded MQTT snapshot");
    static void run(void* arg);
    static void event(void* arg, esp_event_base_t base, int32_t id, void* raw);
    void step();
    void shutdown();
    bool publish(const char* topic, const char* text) const;
    bool current(const Snapshot& value) const;
    bool publish(const Snapshot& value, const char* topic, const char* text) const;
    bool publishState(const Snapshot& value);
    bool publishDiscovery(const Snapshot& value, uint8_t channel, bool enabled) const;
    bool publishPower(const Snapshot& value, bool first) const;
    bool publishRich(const Snapshot& value,bool first) const;

    taskmailbox::Queue<Config, 3> configs_;
    taskmailbox::Queue<LightCommand, 8> commands_;
    taskmailbox::Queue<Snapshot, 2> snapshots_;
    Config desired_{}, running_{};
    Snapshot last_{},working_{};
    TaskHandle_t task_ = nullptr;
    esp_mqtt_client_handle_t client_ = nullptr;
    std::atomic<uint32_t> generation_{0}, activeGeneration_{0}, session_{0}, serial_{0};
    bool pending_ = false, tried_ = false, retry_ = false, sent_ = false;
    uint32_t attempt_ = 0, attemptedAt_ = 0, snapshotAt_ = 0, snapshotSession_ = 0;
};
}
