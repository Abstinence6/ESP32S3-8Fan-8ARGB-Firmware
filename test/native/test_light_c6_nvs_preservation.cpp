#include <cassert>
#include <cstring>
#include <iostream>
#include "Arduino.h"
#include "Preferences.h"
#include "PortableMetadata.h"
#include "LightPins.h"
#include "C6PinConfig.h"
#include "esp_timer.h"
#include "nvs.h"

FakeTimer testTimer{};
namespace lightota { bool busy() { return false; } }
namespace {
esp_err_t sdkResult=ESP_OK;
unsigned initCalls=0;
}
extern "C" esp_err_t nvs_flash_init() {++initCalls;return sdkResult;}
extern "C" esp_err_t __wrap_nvs_flash_init();

int main() {
    Preferences::reset();
    // Blank NVS still initializes normally: no forced erase, saved map or migration.
    assert(__wrap_nvs_flash_init()==ESP_OK&&initCalls==1);
    lightpins::begin();assert(lightpins::storageReady());
    assert(Preferences::writeCount()==0);
    for(uint8_t ch=0;ch<8;++ch) {
#ifdef FANARGB_LIGHT_C6_DEFAULT_MAP
        assert(lightpins::argbEnabled(ch));
#else
        assert(!lightpins::argbEnabled(ch));
#endif
    }
    // Older version-1 GPIO storage and unrelated old settings must survive a
    // firmware whose SDK cannot initialize the current partition format.
    struct LegacyMap {uint32_t format;int8_t pins[8];uint32_t crc;} saved{
        0x31475036,{0,1,2,3,19,20,21,22},0};
    static_assert(sizeof(saved)==16,"Legacy GPIO record ABI");
    saved.crc=PortableMetadata::crc32(reinterpret_cast<const uint8_t*>(&saved),12);
    Preferences pins,legacy;
    assert(pins.begin("light-c6-pins",false)&&legacy.begin("old-app-settings",false));
    assert(pins.putBytes("map",&saved,sizeof(saved))==sizeof(saved));
    constexpr uint8_t bytes[]={0x00,0x31,0x7f,0xff,0x19,0x42};
    assert(legacy.putBytes("config",bytes,sizeof(bytes))==sizeof(bytes));
    const auto writes=Preferences::writeCount();
    for(const auto error:{ESP_ERR_NVS_NO_FREE_PAGES,ESP_ERR_NVS_NEW_VERSION_FOUND,ESP_FAIL,ESP_OK,0x1107}) {
        sdkResult=error;initCalls=0;
        const auto result=__wrap_nvs_flash_init();
        assert(initCalls==1);
        assert(result==((error==ESP_ERR_NVS_NO_FREE_PAGES||error==ESP_ERR_NVS_NEW_VERSION_FOUND)?ESP_FAIL:error));
        // These are precisely the two errors for which pinned Arduino's
        // initArduino() would erase the whole NVS partition before setup().
        assert(result!=ESP_ERR_NVS_NO_FREE_PAGES&&result!=ESP_ERR_NVS_NEW_VERSION_FOUND);
        LegacyMap actual{};uint8_t old[sizeof(bytes)]={};
        assert(pins.getBytes("map",&actual,sizeof(actual))==sizeof(actual));
        assert(!memcmp(&actual,&saved,sizeof(saved)));
        assert(legacy.getBytes("config",old,sizeof(old))==sizeof(old)&&!memcmp(bytes,old,sizeof(bytes)));
        assert(Preferences::writeCount()==writes);
    }
    // Model an unavailable NVS driver after init failure. It must not silently
    // look like first boot and enable a default output map.
    Preferences::failNextOpen();lightpins::begin();assert(!lightpins::storageReady());
    for(uint8_t ch=0;ch<8;++ch)assert(!lightpins::argbEnabled(ch));
    assert(Preferences::writeCount()==writes);
    lightpins::begin();assert(lightpins::storageReady());
    for(uint8_t ch=0;ch<8;++ch)assert(lightpins::argbPin(ch)==uint8_t(saved.pins[ch]));
    assert(Preferences::writeCount()==writes);
    // A bad namespace is retained too: health remains failed, not empty/default.
    saved.crc^=1;assert(pins.putBytes("map",&saved,sizeof(saved))==sizeof(saved));
    lightpins::begin();assert(!lightpins::storageReady());
    for(uint8_t ch=0;ch<8;++ch)assert(!lightpins::argbEnabled(ch));
    LegacyMap damaged{};assert(pins.getBytes("map",&damaged,sizeof(damaged))==sizeof(damaged));
    assert(!memcmp(&damaged,&saved,sizeof(saved))&&Preferences::writeCount()==writes+1);
    std::cout<<"PASS: C6 NVS initialization preserves old namespaces and fails closed without an erase\n";
}
