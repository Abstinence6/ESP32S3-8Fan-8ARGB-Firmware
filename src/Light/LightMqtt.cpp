#include "LightMqtt.h"
#include "LightPins.h"

namespace lightnet {
namespace {
void zoneTopic(char (&topic)[90], const char* base, unsigned channel, const char* suffix) {
    snprintf(topic, sizeof(topic), "%s/light/%u/%s", base, channel, suffix);
}
bool sameState(const LightState& a, const LightState& b) {
    return a.available == b.available && a.on == b.on && a.r == b.r && a.g == b.g && a.b == b.b &&
           a.brightness == b.brightness;
}
}

void LightMqtt::poll(ArgbController& leds, bool discovery, uint32_t now) {
    if (!connected()) return;
    const auto session = session_.load();
    LightCommand command;
    for (unsigned n = 0; n < 8 && commands_.pop(command); ++n) {
        if (connected() && freshCommand(command, session_.load(), millis())) applyCommand(leds, command);
    }
    if (session == snapshotSession_ && now - snapshotAt_ < 200U) return;
    Snapshot snapshot;
    snapshot.generation = desired_.generation;
    snapshot.session = session;
    snapshot.discovery = discovery;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) snapshot.zones[ch] = readLight(leds, ch);
    if (snapshots_.push(snapshot)) { snapshotAt_ = now; snapshotSession_ = session; }
}
void LightMqtt::run(void* arg) {
    auto& self = *static_cast<LightMqtt*>(arg);
    for (;;) { self.step(); vTaskDelay(pdMS_TO_TICKS(20)); }
}
void LightMqtt::shutdown() {
    const auto oldSession = session_.exchange(0);
    activeGeneration_.store(0);
    sent_ = false;
    if (!client_) return;
    if (oldSession) {
        char topic[70];
        snprintf(topic, sizeof(topic), "%s/availability", running_.base);
        publish(topic, "offline"); // graceful disable; unplanned loss uses LWT
    }
    esp_mqtt_client_stop(client_);
    esp_mqtt_client_destroy(client_);
    // Stop has joined the ESP-MQTT task; its callbacks can no longer update session.
    session_.store(0);
    activeGeneration_.store(0);
    client_ = nullptr;
}
void LightMqtt::step() {
    Config next;
    if (configs_.pop(next)) {
        for (unsigned i = 0; i < 2; ++i) { Config newer; if (configs_.pop(newer)) next = newer; }
        shutdown();
        running_ = next;
        retry_ = false;
    }
    if (!running_.enabled || generation_.load() != running_.generation) {
        if (client_) shutdown();
        return;
    }
    if (!client_) {
        const uint32_t now = millis();
        if (retry_ && now - attemptedAt_ < 10000U) return;
        attemptedAt_ = now;
        retry_ = true;
        esp_mqtt_client_config_t cfg{};
        cfg.broker.address.hostname = running_.host;
        cfg.broker.address.port = running_.port;
        cfg.broker.address.transport = MQTT_TRANSPORT_OVER_TCP;
        cfg.credentials.client_id = running_.base;
        if (running_.user[0]) {
            cfg.credentials.username = running_.user;
            cfg.credentials.authentication.password = running_.password;
        }
        char will[70];
        snprintf(will, sizeof(will), "%s/availability", running_.base);
        cfg.session.last_will.topic = will;
        cfg.session.last_will.msg = "offline";
        cfg.session.last_will.retain = 1;
        cfg.session.protocol_ver = MQTT_PROTOCOL_V_3_1_1;
        cfg.session.keepalive = 15;
        cfg.network.timeout_ms = 1000;
        cfg.network.reconnect_timeout_ms = 10000;
        cfg.buffer.size = 1024;
        client_ = esp_mqtt_client_init(&cfg);
        if (client_ && (esp_mqtt_client_register_event(client_, MQTT_EVENT_ANY, event, this) != ESP_OK ||
                        esp_mqtt_client_start(client_) != ESP_OK)) shutdown();
        return;
    }
    Snapshot snap;
    if (!snapshots_.pop(snap) || snap.generation != generation_.load() || snap.session != session_.load() || !snap.session) return;
    if (publishState(snap)) { last_ = snap; sent_ = true; }
}
void LightMqtt::event(void* arg, esp_event_base_t, int32_t id, void* raw) {
    auto& self = *static_cast<LightMqtt*>(arg);
    auto* event = static_cast<esp_mqtt_event_handle_t>(raw);
    if (id == MQTT_EVENT_DISCONNECTED) { self.session_.store(0); self.activeGeneration_.store(0); return; }
    const auto& cfg = self.running_;
    if (cfg.generation != self.generation_.load()) return;
    if (id == MQTT_EVENT_CONNECTED) {
        char topic[90];
        bool ok = true;
        for (uint8_t ch = 0; ch < board::kChannelCount && ok; ++ch) {
            if (!lightpins::argbEnabled(ch)) continue;
            for (const char* suffix : {"set", "rgb/set", "brightness/set"}) {
                zoneTopic(topic, cfg.base, ch + 1, suffix);
                if (esp_mqtt_client_subscribe(event->client, topic, 0) < 0) { ok = false; break; }
            }
        }
        if (ok) {
            self.session_.store(self.serial_.fetch_add(1) + 1);
            self.activeGeneration_.store(cfg.generation);
        } else {
            esp_mqtt_client_reconnect(event->client);
        }
    } else if (id == MQTT_EVENT_DATA) {
        LightCommand command;
        command.session = self.session_.load();
        command.when = millis();
        if (command.session && decodeCommand(cfg.base, event->topic, event->topic_len,
                event->data, event->data_len, event->total_data_len, event->current_data_offset,
                event->retain, event->dup, event->qos, command)) self.commands_.push(command);
    }
}
bool LightMqtt::publish(const char* topic, const char* text) const {
    return esp_mqtt_client_publish(client_, topic, text, 0, 0, true) >= 0;
}
bool LightMqtt::publishDiscovery(uint8_t ch, bool enabled) const {
    char topic[100], config[640];
    return discoveryRecord(running_.base, ch + 1, enabled, topic, sizeof(topic), config, sizeof(config)) &&
           publish(topic, config);
}

bool LightMqtt::publishState(const Snapshot& snapshot) {
    const bool first = !sent_ || last_.session != snapshot.session;
    char topic[90], value[16];
    if (first) {
        snprintf(topic, sizeof(topic), "%s/availability", running_.base);
        if (!publish(topic, "online")) return false;
    }
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        if (snapshot.session != session_.load() || snapshot.generation != generation_.load()) return false;
        const auto& now = snapshot.zones[ch];
        const auto& before = last_.zones[ch];
        // A zone removed by a saved pin map may still have a retained HA
        // entity from the previous boot. Publish a tombstone for it too.
        if ((first || snapshot.discovery != last_.discovery || now.available != before.available) &&
            !publishDiscovery(ch, snapshot.discovery && now.available)) return false;
        if (!now.available || (!first && sameState(now, before))) continue;
        zoneTopic(topic, running_.base, ch + 1, "state");
        if (!publish(topic, now.on ? "ON" : "OFF")) return false;
        zoneTopic(topic, running_.base, ch + 1, "rgb/state");
        snprintf(value, sizeof(value), "%u,%u,%u", now.r, now.g, now.b);
        if (!publish(topic, value)) return false;
        zoneTopic(topic, running_.base, ch + 1, "brightness/state");
        snprintf(value, sizeof(value), "%u", now.brightness);
        if (!publish(topic, value)) return false;
    }
    return true;
}
}
