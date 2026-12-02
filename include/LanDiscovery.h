#pragma once
#include "LanOta.h"
#if FANARGB_LAN_OTA
#include "LanDiscoveryWorker.h"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
namespace landiscovery {
// Main-task facade: copies read-only eligibility/identity. The independent
// worker owns ALL SDK mDNS calls, including withdrawal and failed-init cleanup.
class Service {
public:
    bool begin();
    void poll(bool wifiConnected, const char* deviceId, uint32_t now);
    void suspend();
private:
    static void run(void* value);
    Mailbox mailbox_;
    TaskHandle_t task_ = nullptr;
};
Service& service();
}
#endif
