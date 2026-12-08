#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include "esp_err.h"

using esp_event_base_t = const char*;
using TaskHandle_t = void*;
struct esp_mqtt_client_config_t {
    struct { struct { const char* hostname; int port, transport; } address; } broker;
    struct { const char* client_id; const char* username; struct { const char* password; } authentication; } credentials;
    struct { struct { const char* topic; const char* msg; int retain; } last_will; int protocol_ver, keepalive; } session;
    struct { int timeout_ms, reconnect_timeout_ms; } network;
    struct { int size; } buffer;
};
namespace mqtt_mock {
struct Client;
}
using esp_mqtt_client_handle_t = mqtt_mock::Client*;
struct esp_mqtt_event_t {
    esp_mqtt_client_handle_t client;
    const char* topic;
    int topic_len;
    const char* data;
    int data_len, total_data_len, current_data_offset;
    bool retain, dup;
    int qos;
};
using esp_mqtt_event_handle_t = esp_mqtt_event_t*;
using Event = void (*)(void*, esp_event_base_t, int32_t, void*);
constexpr int MQTT_EVENT_ANY = -1, MQTT_EVENT_CONNECTED = 1, MQTT_EVENT_DISCONNECTED = 2, MQTT_EVENT_DATA = 3;
constexpr int MQTT_TRANSPORT_OVER_TCP = 1, MQTT_PROTOCOL_V_3_1_1 = 4;
namespace mqtt_mock {
struct Publication { std::string topic, text; int qos; bool retained; };
struct Client {
    Event event = nullptr;
    void* context = nullptr;
    bool connected = false, failPublish = false;
    int failAfterPublish = -1;
    int nextId = 0;
    std::string willTopic, willText;
    std::vector<std::string> subscriptions;
    std::vector<Publication> publications;
};
inline Client client;
inline void (*task)(void*) = nullptr;
inline void* taskContext = nullptr;
inline void (*afterPublish)() = nullptr;
struct Yield {};
inline void step() {
    try { task(taskContext); }
    catch (const Yield&) {}
}
inline void connection(bool online) {
    client.connected = online;
    esp_mqtt_event_t event{}; event.client = &client;
    client.event(client.context, "mqtt", online ? MQTT_EVENT_CONNECTED : MQTT_EVENT_DISCONNECTED, &event);
}
inline void data(const std::string& topic, const std::string& payload, bool retained = false, bool duplicate = false,
                 int qos = 0, int offset = 0, int total = -1) {
    esp_mqtt_event_t event{&client, topic.data(), static_cast<int>(topic.size()), payload.data(),
                           static_cast<int>(payload.size()), total < 0 ? static_cast<int>(payload.size()) : total,
                           offset, retained, duplicate, qos};
    client.event(client.context, "mqtt", MQTT_EVENT_DATA, &event);
}
inline std::string last(const std::string& topic) {
    for (auto it = client.publications.rbegin(); it != client.publications.rend(); ++it)
        if (it->topic == topic) return it->text;
    return "<missing>";
}
}
inline int xTaskCreate(void (*task)(void*), const char*, unsigned, void* context, unsigned, TaskHandle_t* handle) {
    mqtt_mock::task = task; mqtt_mock::taskContext = context;
    *handle = reinterpret_cast<void*>(1); return 1;
}
inline unsigned pdMS_TO_TICKS(unsigned milliseconds) { return milliseconds; }
inline void vTaskDelay(unsigned) { throw mqtt_mock::Yield{}; }
inline esp_mqtt_client_handle_t esp_mqtt_client_init(const esp_mqtt_client_config_t* config) {
    auto& client = mqtt_mock::client;
    client.willTopic = config->session.last_will.topic;
    client.willText = config->session.last_will.msg;
    if (config->session.last_will.retain != 1) return nullptr;
    return &client;
}
inline esp_err_t esp_mqtt_client_register_event(esp_mqtt_client_handle_t client, int, Event event, void* context) {
    client->event = event; client->context = context; return ESP_OK;
}
inline esp_err_t esp_mqtt_client_start(esp_mqtt_client_handle_t) { return ESP_OK; }
inline esp_err_t esp_mqtt_client_stop(esp_mqtt_client_handle_t) { mqtt_mock::connection(false); return ESP_OK; }
inline esp_err_t esp_mqtt_client_destroy(esp_mqtt_client_handle_t) { return ESP_OK; }
inline esp_err_t esp_mqtt_client_reconnect(esp_mqtt_client_handle_t) { mqtt_mock::connection(false); return ESP_OK; }
inline int esp_mqtt_client_subscribe(esp_mqtt_client_handle_t client, const char* topic, int qos) {
    if (qos != 0) return -1;
    client->subscriptions.emplace_back(topic); return ++client->nextId;
}
inline int esp_mqtt_client_publish(esp_mqtt_client_handle_t client, const char* topic, const char* payload,
                                   int length, int qos, int retain) {
    if (!client->connected || client->failPublish) return -1;
    if (client->failAfterPublish == 0) { client->failAfterPublish = -1; return -1; }
    if (client->failAfterPublish > 0) --client->failAfterPublish;
    client->publications.push_back({topic, std::string(payload, length ? length : std::strlen(payload)), qos, retain != 0});
    if (mqtt_mock::afterPublish) {
        const auto callback = mqtt_mock::afterPublish;
        mqtt_mock::afterPublish = nullptr;
        callback();
    }
    return ++client->nextId;
}
