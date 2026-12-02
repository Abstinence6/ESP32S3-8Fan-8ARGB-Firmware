#include "LanDiscovery.h"
#if FANARGB_LAN_OTA
#include "LanControl.h"
#include "WebControl.h"
#include "FirmwareBuild.h"
#include <ESPmDNS.h>
#include <stdio.h>
#include <string.h>
namespace landiscovery {
namespace {
class Advertiser {
public:
    bool begin() { return mdns_init() == ESP_OK; }
    bool hostname(const char* name) { return mdns_hostname_set(name) == ESP_OK; }
    bool advertise(const Config& config) {
        char web[6], ota[6], hostname[24];
        snprintf(web, sizeof(web), "%u", static_cast<unsigned>(config.webPort));
        snprintf(ota, sizeof(ota), "%u", static_cast<unsigned>(config.otaPort));
        snprintf(hostname, sizeof(hostname), "fanargb-%s", config.id);
        mdns_txt_item_t txt[] = {
            {"id", config.id}, {"api", "2"}, {"target", config.target},
            {"version", config.version}, {"web_port", web}, {"ota_port", ota}
        };
        return mdns_service_add(hostname, "_fanargb", "_tcp", 8766, txt,
                                sizeof(txt)/sizeof(txt[0])) == ESP_OK;
    }
    void end() { mdns_free(); }
};
}
Service& service() { static Service value; return value; }
bool Service::begin() {
    if (task_) return true;
    return xTaskCreate(run, "fan-mdns", 6144, this, 1, &task_) == pdPASS;
}
void Service::run(void* value) {
    auto& self = *static_cast<Service*>(value);
    Advertiser advertiser;
    Worker<Advertiser> worker(self.mailbox_, advertiser);
    for (;;) {
        worker.step(millis());
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}
void Service::suspend() {
    // Immediately revoke the generation. Withdrawal can finish asynchronously
    // if an SDK call is still waiting; main already closes the LAN endpoint.
    mailbox_.configure(Config{});
}
void Service::poll(bool connected, const char* id, uint32_t now) {
    (void)now;
    Config config;
    config.enabled = connected && lancontrol::transport().discoveryReady();
    if (config.enabled) {
        strncpy(config.id, id, sizeof(config.id)-1);
        strncpy(config.target, lanota::targetMarker(), sizeof(config.target)-1);
        strncpy(config.version, FANARGB_RELEASE_VERSION, sizeof(config.version)-1);
        config.webPort = webcontrol::service().discoveryReady() ? 8080 : 0;
        config.otaPort = lanota::service().discoveryReady() ? 8765 : 0;
    }
    mailbox_.configure(config);
}
}
#endif
