#pragma once
#include "LanOta.h"
#if FANARGB_LAN_OTA
namespace landiscovery {
// Read-only advertisement of the same service that LAN? reports. Discovery
// never enables a service, provisions credentials, or opens a control session.
class Service {
public:
    void poll(bool wifiConnected, const char* deviceId, uint32_t now);
    void suspend();
private:
    bool active_ = false, retryPending_ = false;
    uint32_t retryAt_ = 0;
    uint16_t webPort_ = 0, otaPort_ = 0;
};
Service& service();
}
#endif
