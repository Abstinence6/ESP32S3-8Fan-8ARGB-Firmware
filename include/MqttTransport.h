#pragma once
#include "MqttWorker.h"
#if defined(ARDUINO_ARCH_ESP32)
#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace mqttio {
class Transport {
public:
    bool begin() {
        if (task_) return true;
        // Unpinned, low-priority task; a stalled broker must not own the Arduino
        // control task. Socket waits yield to the scheduler on either core.
        return xTaskCreate(run, "fan-mqtt", 8192, this, 1, &task_) == pdPASS;
    }
    Mailbox& mailbox() { return box_; }
private:
    class Broker {
    public:
        Broker() : mqtt_(tcp_) {}
        bool begin(Worker<Broker>& worker) {
            if (!mqtt_.setBufferSize(1536)) return false;
            mqtt_.setKeepAlive(15);
            mqtt_.setSocketTimeout(1);
            mqtt_.setCallback([&worker](char* topic, uint8_t* payload, unsigned bytes) {
                worker.receive(topic, payload, bytes, millis());
            });
            return true;
        }
        uint32_t nowMs() const { return millis(); }
        bool connected() { return mqtt_.connected(); }
        void disconnect() { mqtt_.disconnect(); }
        bool connect(const Config& config) {
            // PubSubClient retains this pointer, so host_ outlives the call and
            // is only changed by the same worker that owns mqtt_.
            std::strcpy(host_, config.host);
            mqtt_.setServer(host_, config.port);
            char will[80];
            std::snprintf(will, sizeof(will), "%s/availability", config.base);
            return config.user[0]
                ? mqtt_.connect(config.base, config.user, config.password, will, 0, true, "offline")
                : mqtt_.connect(config.base, will, 0, true, "offline");
        }
        bool publish(const char* topic, const char* payload, bool retained) {
            return mqtt_.publish(topic, payload, retained);
        }
        bool subscribe(const char* topic) { return mqtt_.subscribe(topic); }
        bool loop() { return mqtt_.loop(); }
    private:
        WiFiClient tcp_;
        PubSubClient mqtt_;
        char host_[64] = {};
    };
    static void run(void* value) {
        auto& self = *static_cast<Transport*>(value);
        if (self.broker_.begin(self.worker_)) {
            for (;;) {
                self.worker_.step(millis());
                vTaskDelay(pdMS_TO_TICKS(10));
            }
        }
        // Allocation failure leaves MQTT unavailable; never restart/delete the
        // task from the control loop or attempt network I/O there.
        vTaskDelete(nullptr);
    }
    Mailbox box_;
    Broker broker_;
    Worker<Broker> worker_{box_, broker_};
    TaskHandle_t task_ = nullptr;
};
}
#endif
