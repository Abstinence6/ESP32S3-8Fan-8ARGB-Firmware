#include "LanDiscovery.h"
#if FANARGB_LAN_OTA
#include "LanControl.h"
#include "WebControl.h"
#include "FirmwareBuild.h"
#include <ESPmDNS.h>
#include <stdio.h>
namespace landiscovery {
Service& service() { static Service value; return value; }
void Service::suspend() {
    if (active_) mdns_free();
    active_ = false;
    retryPending_ = false;
}
void Service::poll(bool connected, const char* id, uint32_t now) {
    if (!connected || !lancontrol::transport().discoveryReady()) {
        suspend();
        return;
    }
    const uint16_t web = webcontrol::service().discoveryReady() ? 8080 : 0;
    const uint16_t ota = lanota::service().discoveryReady() ? 8765 : 0;
    if (active_ && web == webPort_ && ota == otaPort_) return;
    if (retryPending_ && static_cast<uint32_t>(now - retryAt_) < 5000U) return;
    retryPending_ = true;
    retryAt_ = now;
    char webText[6], otaText[6];
    snprintf(webText, sizeof(webText), "%u", static_cast<unsigned>(web));
    snprintf(otaText, sizeof(otaText), "%u", static_cast<unsigned>(ota));
    mdns_txt_item_t txt[] = {
        {"id", id}, {"api", "2"}, {"target", lanota::targetMarker()},
        {"version", FANARGB_RELEASE_VERSION}, {"web_port", webText}, {"ota_port", otaText}
    };
    if (active_) {
        if (mdns_service_txt_set("_fanargb", "_tcp", txt, sizeof(txt)/sizeof(txt[0])) == ESP_OK) {
            webPort_ = web; otaPort_ = ota;
            retryPending_ = false;
        }
        return;
    }
    char hostname[24];
    snprintf(hostname, sizeof(hostname), "fanargb-%s", id);
    if (mdns_init() != ESP_OK) return;
    if (mdns_hostname_set(hostname) != ESP_OK ||
        mdns_service_add(hostname, "_fanargb", "_tcp", 8766, txt, sizeof(txt)/sizeof(txt[0])) != ESP_OK) {
        mdns_free();
        return;
    }
    active_ = true;
    retryPending_ = false;
    webPort_ = web; otaPort_ = ota;
}
}
#endif
