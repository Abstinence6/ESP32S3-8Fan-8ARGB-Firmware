#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>

#include "Arduino.h"
#include "Preferences.h"
#include "ArgbController.h"
#include "CoolingController.h"
#include "SerialConsole.h"

namespace {
// An independent fixture for the existing ARG4 NVS wire layout. Tests do not
// call the controller's private checksum or use its budget constants.
struct StoredConfig {
    uint32_t magic;
    uint16_t counts[8];
    uint8_t reversed[8];
    uint16_t budgetMa;
    uint32_t crc;
};
static_assert(sizeof(StoredConfig) == 36, "ARG4 fixture layout changed");

void seed(const char* space, uint16_t budget, uint16_t count, bool reversed) {
    StoredConfig config;
    std::memset(&config, 0, sizeof(config));
    config.magic = 0x41524734UL;
    for (uint8_t ch = 0; ch < 8; ++ch) {
        config.counts[ch] = count;
        config.reversed[ch] = reversed;
    }
    config.budgetMa = budget;
    uint32_t crc = 2166136261UL;
    const auto* bytes = reinterpret_cast<const uint8_t*>(&config);
    for (size_t n = 0; n < offsetof(StoredConfig, crc); ++n) {
        crc ^= bytes[n];
        crc *= 16777619UL;
    }
    config.crc = crc;
    Preferences storage;
    assert(storage.begin(space, false));
    assert(storage.putBytes("config", &config, sizeof(config)) == sizeof(config));
}

StoredConfig saved(const char* space) {
    StoredConfig config = {};
    Preferences storage;
    assert(storage.begin(space, false));
    assert(storage.getBytes("config", &config, sizeof(config)) == sizeof(config));
    return config;
}

void namespaceIsolation() {
    Preferences::reset();
    seed("argb-v4", 20000, 50, true);
    seed("argb-lc25-v1", 2700, 40, false);
    ArgbController lights;
    assert(lights.begin());
    if (board::kLc25) {
        assert(lights.powerBudget() == 2700);
        assert(lights.pixelCount(0) == 40);
        assert(!lights.isReversed(0));
        assert(lights.configureStripAndBudget(0, 60, true, 2500));
        assert(saved("argb-lc25-v1").budgetMa == 2500);
        assert(saved("argb-v4").budgetMa == 20000);
    } else {
        assert(lights.powerBudget() == 20000);
        assert(lights.pixelCount(0) == 50);
        assert(lights.isReversed(0));
        assert(lights.configureStripAndBudget(0, 60, true, 12000));
        assert(saved("argb-v4").budgetMa == 12000);
        assert(saved("argb-lc25-v1").budgetMa == 2700);
    }
    ArgbController reboot;
    assert(reboot.begin());
    assert(reboot.powerBudget() == (board::kLc25 ? 2500 : 12000));
    assert(reboot.pixelCount(0) == 60);
    assert(reboot.isReversed(0));
}

void unsafeSavedBudget() {
    Preferences::reset();
    // Seed both namespaces so this tests restoration limits independently
    // of which profile namespace the controller selects.
    seed("argb-v4", 20000, 170, true);
    seed("argb-lc25-v1", 20000, 170, true);
    ArgbController lights;
    // The safe 2 A constructor default also applies before begin().
    assert(lights.powerBudget() == 2000);
    assert(lights.begin());
    if (board::kLc25) {
        // Reject the entire invalid hardware record before any LED output;
        // do not briefly accept 20 A and repair it on the first update.
        assert(lights.powerBudget() == 2000);
        assert(lights.pixelCount(0) == 30);
        assert(!lights.isReversed(0));
    } else {
        assert(lights.powerBudget() == 20000);
        assert(lights.pixelCount(0) == 170);
        assert(lights.isReversed(0));
    }
    std::array<uint8_t, 510> white;
    white.fill(255);
    mock::currentMs = 1000;
    for (uint8_t ch = 0; ch < 8; ++ch)
        assert(lights.setPixels(ch, white.data(), lights.pixelCount(ch)));
    lights.update(1000);
    if (board::kLc25) assert(lights.estimatedLimitedCurrent() <= 3000);
    else assert(lights.estimatedLimitedCurrent() > 3000);
}

void runtimeValidation() {
    Preferences::reset();
    ArgbController lights;
    assert(lights.begin());
    assert(lights.powerBudget() == 2000);
    assert(lights.setBrightness(0, 77));
    assert(lights.setSolid(0, 128, 32, 64));
    if (board::kLc25) {
        const size_t writes = Preferences::writeCount();
        for (uint16_t budget : {3001, 20000, 65535}) {
            assert(!lights.configureStripAndBudget(0, 61, true, budget));
            assert(!lights.setPowerBudget(budget));
            assert(lights.powerBudget() == 2000);
            assert(lights.pixelCount(0) == 30);
            assert(!lights.isReversed(0));
            assert(lights.getStoredBrightness(0) == 77);
            assert(lights.getMode(0) == ArgbController::Mode::Solid);
            assert(Preferences::writeCount() == writes);
        }
        assert(lights.setPowerBudget(3000));
        assert(lights.powerBudget() == 3000);
    } else {
        assert(lights.setPowerBudget(3001));
        assert(lights.setPowerBudget(20000));
        assert(!lights.setPowerBudget(20001));
        assert(lights.powerBudget() == 20000);
    }
    // A failed flash commit must not raise the active budget or change strips.
    assert(lights.setPowerBudget(2000));
    Preferences::failNextWrite();
    assert(!lights.configureStripAndBudget(0, 61, true, 3000));
    assert(lights.powerBudget() == 2000);
    assert(lights.pixelCount(0) == 30);
    assert(!lights.isReversed(0));
}

std::string command(SerialConsole& console, MockSerial& stream, const char* text) {
    stream.out.clear();
    stream.send(std::string(text) + "\n");
    console.poll();
    return stream.out;
}

void sharedProtocolValidation() {
    Preferences::reset();
    FanController fans;
    ArgbController lights;
    assert(fans.begin());
    assert(lights.begin());
    MockSerial usb, networkPayload;
    CoolingController cooling(fans, usb);
    assert(cooling.begin());
    // LAN ControlStream feeds the same SerialConsole after removing framing.
    // Exercise that production handler on both stream inputs; ESP socket I/O
    // itself is outside this native test.
    SerialConsole usbConsole(usb, fans, lights, cooling);
    SerialConsole networkConsole(networkPayload, fans, lights, cooling);
    for (unsigned input = 0; input < 2; ++input) {
        SerialConsole& console = input ? networkConsole : usbConsole;
        MockSerial& stream = input ? networkPayload : usb;
        assert(command(console, stream, "ARGBCFG 1 45 1 3000 64") == "OK ARGBCFG_SAVED\n");
        const size_t writes = Preferences::writeCount();
        for (const char* text : {"ARGBCFG 1 61 0 3001 11", "ARGBCFG 1 61 0 20000 11"}) {
            const std::string reply = command(console, stream, text);
            if (board::kLc25) {
                assert(reply.find("ERR ARGB ") == 0);
                assert(lights.powerBudget() == 3000);
                assert(lights.pixelCount(0) == 45);
                assert(lights.isReversed(0));
                assert(lights.getStoredBrightness(0) == 64);
                assert(Preferences::writeCount() == writes);
            } else {
                assert(reply == "OK ARGBCFG_SAVED\n");
            }
        }
        for (const char* text : {"RGBBUDGET 3001", "RGBBUDGET 20000"}) {
            const std::string reply = command(console, stream, text);
            if (board::kLc25) {
                assert(reply.find("ERR ") == 0);
                assert(lights.powerBudget() == 3000);
                assert(Preferences::writeCount() == writes);
            } else {
                assert(reply == "OK BUDGET_SAVED\n");
            }
        }
        const std::string status = command(console, stream, "ARGBSTATUS");
        assert(status.find(board::kLc25 ? "LIMIT_MA=3000" : "LIMIT_MA=20000") != std::string::npos);
    }
}

void fullWhiteAtCeiling() {
    Preferences::reset();
    ArgbController lights;
    assert(lights.begin());
    std::array<uint8_t, 510> white;
    white.fill(255);
    mock::currentMs = 1000;
    for (uint8_t ch = 0; ch < 8; ++ch) {
        assert(lights.configureStripAndBudget(ch, 170, false, 3000));
        assert(lights.setPixels(ch, white.data(), 170));
    }
    for (unsigned frame = 0; frame < 16; ++frame) {
        mock::currentMs += 20;
        lights.update(mock::currentMs);
        assert(lights.estimatedLimitedCurrent() <= 3000);
    }
    // 1360 pixels consume an estimated 1360 mA idle. At 3 A the remaining
    // 1640 mA permits at most RGB=(5,5,5) for every full-white pixel under the
    // existing 20 mA/colour model. Check bytes actually handed to NeoPixel.
    bool lit = false;
    for (uint8_t ch = 0; ch < 8; ++ch) {
        const auto& pixels = Adafruit_NeoPixel::shown(board::kArgbDataPins[ch]);
        assert(pixels.size() == 170);
        for (uint32_t pixel : pixels) {
            for (unsigned shift : {0, 8, 16}) assert(((pixel >> shift) & 255U) <= 5U);
            lit = lit || pixel != 0;
        }
    }
    assert(lit);
}

uint32_t shownCurrent() {
    uint64_t channels = 0;
    uint32_t pixels = 0;
    for (uint8_t ch = 0; ch < 8; ++ch) {
        const auto& shown = Adafruit_NeoPixel::shown(board::kArgbDataPins[ch]);
        pixels += shown.size();
        for (uint32_t rgb : shown)
            channels += ((rgb >> 16) & 255U) + ((rgb >> 8) & 255U) + (rgb & 255U);
    }
    // Round up the aggregate, so fractional per-pixel currents are not lost.
    return pixels + static_cast<uint32_t>((channels * 20U + 254U) / 255U);
}

void movingWhiteFrame() {
    if (!board::kLc25) return;
    Preferences::reset();
    mock::currentMs = 1000;
    ArgbController lights;
    assert(lights.begin());
    std::array<uint8_t, 510> white{}, black{};
    white.fill(255);
    for (uint8_t ch = 0; ch < 8; ++ch) {
        assert(lights.configureStripAndBudget(ch, 170, false, 3000));
        assert(lights.setPixels(ch, ch == 7 ? white.data() : black.data(), 170));
    }
    unsigned shows = 0;
    Adafruit_NeoPixel::observeShow([&](uint16_t) {
        ++shows;
        assert(shownCurrent() <= lights.powerBudget());
    });
    for (unsigned n = 0; n < 16; ++n) {
        const unsigned previous = shows;
        mock::currentMs += 6;
        lights.update(mock::currentMs);
        assert(shows - previous <= 1); // preserve the normal control-loop cadence
    }
    assert(shownCurrent() > 2800);
    assert(lights.setPixels(7, black.data(), 170));
    assert(lights.setPixels(0, white.data(), 170));
    for (unsigned n = 0; n < 16; ++n) {
        const unsigned previous = shows;
        mock::currentMs += 6;
        lights.update(mock::currentMs);
        assert(shows - previous <= 1);
        assert(lights.estimatedLimitedCurrent() == shownCurrent());
    }
    // A capped channel must remain pending until the former bright strip dims.
    assert(Adafruit_NeoPixel::shown(board::kArgbDataPins[0])[0] != 0);
    for (uint32_t rgb : Adafruit_NeoPixel::shown(board::kArgbDataPins[7])) assert(rgb == 0);
    assert(shownCurrent() > 2800);
    Adafruit_NeoPixel::observeShow({});
}

void decreasingBudgetAndGeometry() {
    if (!board::kLc25) return;
    Preferences::reset();
    mock::currentMs = 1000;
    ArgbController lights;
    assert(lights.begin());
    std::array<uint8_t, 510> white{};
    white.fill(255);
    for (uint8_t ch = 0; ch < 8; ++ch) {
        assert(lights.configureStripAndBudget(ch, 170, false, 3000));
        assert(lights.setPixels(ch, white.data(), 170));
    }
    for (unsigned n = 0; n < 16; ++n) {
        mock::currentMs += 6;
        lights.update(mock::currentMs);
    }
    assert(shownCurrent() > 2800);
    unsigned shows = 0;
    bool oldLengthCleared = false;
    Adafruit_NeoPixel::observeShow([&](uint16_t pin) {
        ++shows;
        assert(shownCurrent() <= lights.powerBudget());
        if (pin == board::kArgbDataPins[0]) {
            const auto& pixels = Adafruit_NeoPixel::shown(pin);
            bool allOff = true;
            for (uint32_t rgb : pixels) allOff = allOff && rgb == 0;
            if (pixels.size() == 170 && allOff) oldLengthCleared = true;
            if (pixels.size() == 30) assert(oldLengthCleared);
        }
    });
    const uint32_t before = shownCurrent();
    Preferences::failNextWrite();
    assert(!lights.setPowerBudget(2000));
    assert(shows == 0);
    assert(lights.powerBudget() == 3000 && shownCurrent() == before);
    assert(lights.setPowerBudget(2000));
    assert(shows <= 8); // bounded configuration dim, not a normal render update
    assert(lights.powerBudget() == 2000);
    assert(shownCurrent() <= 2000);
    assert(lights.estimatedLimitedCurrent() == shownCurrent());
    for (unsigned n = 0; n < 16; ++n) {
        const unsigned previous = shows;
        mock::currentMs += 6;
        lights.update(mock::currentMs);
        assert(shows - previous <= 1);
    }
    // Clear all formerly addressed pixels before shortening a lit strip.
    // The new 1220 mA idle baseline leaves only 80 mA of colour at 1300 mA.
    const unsigned beforeResize = shows;
    assert(lights.configureStripAndBudget(0, 30, false, 1300));
    assert(oldLengthCleared);
    assert(shows - beforeResize <= 9);
    assert(lights.pixelCount(0) == 30 && lights.powerBudget() == 1300);
    assert(shownCurrent() <= 1300);
    assert(lights.estimatedLimitedCurrent() == shownCurrent());
    // Growing to the 1360 mA idle baseline also requires publishing an
    // increased budget before the new, longer cleared frame is transmitted.
    assert(lights.configureStripAndBudget(0, 170, false, 1400));
    assert(lights.pixelCount(0) == 170 && lights.powerBudget() == 1400);
    assert(shownCurrent() <= 1400);
    assert(lights.estimatedLimitedCurrent() == shownCurrent());
    Adafruit_NeoPixel::observeShow({});
}
}

int main(int argc, char** argv) {
    const struct { const char* name; void (*run)(); } cases[] = {
        {"namespace", namespaceIsolation}, {"restore", unsafeSavedBudget},
        {"runtime", runtimeValidation}, {"protocol", sharedProtocolValidation},
        {"render", fullWhiteAtCeiling},
        {"transition", movingWhiteFrame}, {"decrease", decreasingBudgetAndGeometry},
    };
    bool ran = false;
    for (const auto& item : cases) {
        if (argc > 1 && std::strcmp(argv[1], item.name)) continue;
        item.run();
        ran = true;
    }
    assert(ran);
    std::cout << "PASS: " << (board::kLc25 ? "LC25 3 A" : "legacy 20 A")
              << " ARGB budget, isolated NVS, shared protocol and rendered current\n";
}
