#include "../../src/Light/ReceiverSettings.h"
#include <cassert>
#include <map>
#include <string>
struct FakeStore {
    std::map<std::string, uint8_t> data;
    bool failWrite = false;
    bool failRead = false;
    int writes = 0;
    int failAt = -1;
    uint8_t getUChar(const char* key, uint8_t fallback) {
        if (failRead) return fallback;
        auto it = data.find(key);
        return it == data.end() ? fallback : it->second;
    }
    int putUChar(const char* key, uint8_t value) {
        if (failWrite || writes == failAt) return 0;
        data[key] = value; ++writes; return 1;
    }
};
int main() {
    FakeStore nvs;
    assert(!receiver_settings::load(nvs, true, "lan-rx"));
    assert(!receiver_settings::save(nvs, false, "lan-rx", true));
    assert(receiver_settings::save(nvs, true, "lan-rx", true));
    assert(receiver_settings::load(nvs, true, "lan-rx"));
    assert(!receiver_settings::load(nvs, true, "rgb-rx"));
    FakeStore reboot;
    reboot.data = nvs.data;  // Simulate reopening NVS after a reboot.
    assert(receiver_settings::load(reboot, true, "lan-rx"));
    assert(!receiver_settings::load(reboot, true, "rgb-rx"));
    assert(receiver_settings::save(reboot, true, "rgb-rx", true));
    assert(receiver_settings::load(reboot, true, "rgb-rx"));
    assert(receiver_settings::load(reboot, true, "lan-rx"));
    assert(receiver_settings::save(reboot, true, "lan-rx", false));
    FakeStore nextReboot;
    nextReboot.data = reboot.data;
    assert(!receiver_settings::load(nextReboot, true, "lan-rx"));
    assert(receiver_settings::load(nextReboot, true, "rgb-rx"));
    assert(receiver_settings::save(nvs, true, "lan-rx", true) && nvs.writes == 1);
    nvs.failWrite = true;
    assert(!receiver_settings::save(nvs, true, "lan-rx", false));
    assert(receiver_settings::load(nvs, true, "lan-rx"));
    nvs.failWrite = false;
    assert(receiver_settings::save(nvs, true, "lan-rx", false));
    assert(!receiver_settings::load(nvs, true, "lan-rx"));
    nvs.data["lan-rx"] = 2;
    assert(!receiver_settings::load(nvs, true, "lan-rx"));
    nvs.failRead = true;
    assert(!receiver_settings::load(nvs, true, "lan-rx"));
    assert(!receiver_settings::save(nvs, true, "lan-rx", true));
    FakeStore paired;
    paired.data = {{"lan-rx",1},{"rgb-rx",1}};
    paired.failAt = 0;
    assert(!receiver_settings::disableAll(paired,true));
    assert(paired.data["lan-rx"] == 1 && paired.data["rgb-rx"] == 1);
    paired.failAt = 1;
    assert(!receiver_settings::disableAll(paired,true));
    assert(paired.data["lan-rx"] == 0 && paired.data["rgb-rx"] == 1);
    paired.failAt = -1;
    assert(receiver_settings::disableAll(paired,true));
    assert(!paired.data["lan-rx"] && !paired.data["rgb-rx"]);
    const auto count = paired.writes;
    assert(receiver_settings::disableAll(paired,true) && paired.writes == count);
}
