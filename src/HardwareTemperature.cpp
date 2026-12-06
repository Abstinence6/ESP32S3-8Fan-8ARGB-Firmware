#include "HardwareTemperature.h"
#include <stdio.h>
#include <string.h>
#include "PinMapSettings.h"
#if defined(ARDUINO_ARCH_ESP32)
#include <driver/adc.h>
#include <esp_adc_cal.h>
#endif

namespace {
// Synthetic stable ID, deliberately outside DS18B20 family 0x28.
constexpr uint8_t kNtcId[8] = {0xFE, 0x4E, 0x54, 0x43, 0, 0, 0, 1};

bool permittedNtcPin(uint32_t pin) {
    if (pin == 0) return true;
    if (pin > 18 || pin == 3) return false;
#if HARDWARE_TEMP_ENABLED
    if (pin == static_cast<uint32_t>(board::kHardwareTempPin)) return false;
#endif
#if PC_POWER_ENABLED
    if (pin == static_cast<uint32_t>(board::kPcPowerPin) ||
        pin == static_cast<uint32_t>(board::kPcSensePin)) return false;
#endif
    return true;
}

// Conservative WROOM pin list. UART0 pins are eligible only in a Native
// USB build; check boot TX activity and the external 3.3 V wiring.
bool permittedDsPin(uint8_t pin) {
    if (pin == 0) return true;
    if (board::kLc25) return pin == board::kLc25OneWirePin;
    if (!((pin >= 1 && pin <= 18 && pin != 3) || pin == 21 ||
          (pin >= 38 && pin <= 42) ||
          (board::kNativeUsbUartPins && (pin == 43 || pin == 44)) ||
          pin == 47 || pin == 48)) return false;
#if PC_POWER_ENABLED
    if (pin == board::kPcPowerPin || pin == board::kPcSensePin) return false;
#endif
    return true;
}

const char* dsPinKey() {
    return board::kN16R8Prototype ? "ds-pin-r2" : "ds-pin";
}

bool readNtcMv(uint8_t pin, uint32_t& mv) {
#if defined(ARDUINO_ARCH_ESP32)
    // IDF 4.4 (Arduino ESP32 2.x): ADC2 may time out with Wi-Fi.
    // Check the return code; Arduino's millivolt helper can hide failures.
    const bool adc1 = pin <= 10;
    const adc_atten_t attenuation = ADC_ATTEN_DB_11;
    int raw = 0;
    if (adc1) {
        const auto channel = static_cast<adc1_channel_t>(pin - 1);
        if (adc1_config_width(ADC_WIDTH_BIT_12) != ESP_OK ||
            adc1_config_channel_atten(channel, attenuation) != ESP_OK) return false;
        raw = adc1_get_raw(channel);
    } else {
        const auto channel = static_cast<adc2_channel_t>(pin - 11);
        if (adc2_config_channel_atten(channel, attenuation) != ESP_OK ||
            adc2_get_raw(channel, ADC_WIDTH_BIT_12, &raw) != ESP_OK) return false;
    }
    if (raw <= 0 || raw >= 4095) return false;
    esp_adc_cal_characteristics_t calibration = {};
    esp_adc_cal_characterize(adc1 ? ADC_UNIT_1 : ADC_UNIT_2, attenuation,
                             ADC_WIDTH_BIT_12, 1100, &calibration);
    mv = esp_adc_cal_raw_to_voltage(static_cast<uint32_t>(raw), &calibration);
    return true;
#else
    mv = analogReadMilliVolts(pin);
    return mv != 0;
#endif
}

int hexValue(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}
} // namespace

const char* HardwareTemperature::modeName(Mode mode) {
    switch (mode) {
        case Mode::Local: return "LOCAL";
        case Mode::Backup: return "BACKUP";
        default: return "PC";
    }
}

bool HardwareTemperature::parseRom(const char* hex, uint8_t (&rom)[8]) {
    if (!hex || strlen(hex) != 16) return false;
    for (uint8_t i = 0; i < 8; ++i) {
        const int hi = hexValue(hex[2 * i]);
        const int lo = hexValue(hex[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        rom[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

void HardwareTemperature::formatRom(const uint8_t (&rom)[8], char (&hex)[17]) {
    snprintf(hex, 17, "%02X%02X%02X%02X%02X%02X%02X%02X",
             rom[0], rom[1], rom[2], rom[3],
             rom[4], rom[5], rom[6], rom[7]);
}

bool HardwareTemperature::begin() {
    // GPIO38 could have been a probe on the old prototype; on LC25 it drives
    // the PC power optocoupler. Do not restore that physical assignment.
    storageReady_ = preferences_.begin(board::kLc25 ? "sensor-lc25-v1" : "ds18b20", false);
    if (!storageReady_) return false;
    ntc_ = NtcConfig{};
    NtcConfig storedNtc;
    if (preferences_.getBytesLength("ntc") == sizeof(storedNtc) &&
        preferences_.getBytes("ntc", &storedNtc, sizeof(storedNtc)) == sizeof(storedNtc) &&
        storedNtc.valid()) ntc_ = storedNtc;
    pinmap::settings().reserveAuxPins(0, 0);
    dsPin_ = HARDWARE_TEMP_ENABLED ? static_cast<uint8_t>(board::kHardwareTempPin) : 0;
    const size_t dsLength = preferences_.getBytesLength(dsPinKey());
    bool pinOk = true;
    if (dsLength != 0 &&
        (dsLength != sizeof(dsPin_) ||
         preferences_.getBytes(dsPinKey(), &dsPin_, sizeof(dsPin_)) != sizeof(dsPin_))) {
        dsPin_ = 0;
        pinOk = false;
    }
    // Never touch pins owned by an active or pending fan/ARGB map.
    if (!permittedNtcPin(ntc_.pin) ||
        !pinmap::settings().auxPinFree(static_cast<uint8_t>(ntc_.pin))) {
        ntc_.pin = 0;
        pinOk = false;
    }
    if (!dsPinAvailable(dsPin_)) {
        dsPin_ = 0;
        pinOk = false;
    }
    if (!pinmap::settings().reserveAuxPins(static_cast<uint8_t>(ntc_.pin), dsPin_))
        return false;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        char key[8];
        snprintf(key, sizeof(key), "fan%u", ch + 1);
        uint8_t value = 0;
        const bool stored = preferences_.getBytesLength(key) == 1 &&
            preferences_.getBytes(key, &value, 1) == 1;
        modes_[ch] = stored && value <= 2 ? static_cast<Mode>(value) : Mode::PcOnly;
        snprintf(key, sizeof(key), "rom%u", ch + 1);
        mapped_[ch] = preferences_.getBytesLength(key) == 8 &&
            preferences_.getBytes(key, assignedRom_[ch], 8) == 8;
        if (mapped_[ch]) {
            bool allZero = true;
            for (uint8_t i = 0; i < 8; ++i)
                if (assignedRom_[ch][i] != 0) allZero = false;
            mapped_[ch] = !allZero;
        }
    }
    rescan();
    return pinOk;
}

bool HardwareTemperature::rescan() {
    count_ = 0;
    ntcIndex_ = -1;
    if (ds18b20Enabled()) {
        oneWire_.begin(dsPin_);
        sensor_.begin();
        sensor_.setResolution(12);
        sensor_.setWaitForConversion(false);
        const uint8_t capacity = kMaxProbes - (ntc_.pin != 0 ? 1 : 0);
        for (uint8_t idx = 0; idx < sensor_.getDeviceCount() && count_ < capacity; ++idx) {
            uint8_t address[8] = {};
            if (!sensor_.getAddress(address, idx) ||
                !sensor_.validAddress(address) || !sensor_.validFamily(address))
                continue;
            bool duplicate = false;
            for (uint8_t j = 0; j < count_; ++j) {
                if (memcmp(probes_[j].rom, address, 8) == 0) duplicate = true;
            }
            if (duplicate) continue;
            Probe& probe = probes_[count_++];
            memcpy(probe.rom, address, 8);
            probe.deciC = 0;
            probe.sampleMs = 0;
            probe.valid = false;
        }
    }
    conversionPending_ = false;
    lastRequestMs_ = 0;
    if (ntc_.pin != 0 && count_ < kMaxProbes) {
        ntcIndex_ = static_cast<int8_t>(count_++);
        Probe& probe = probes_[ntcIndex_];
        probe = Probe{};
        memcpy(probe.rom, kNtcId, sizeof(kNtcId));
    }
    lastNtcMs_ = 0;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        lastInjectMs_[ch] = 0;
    return enabled();
}

bool HardwareTemperature::dsPinAvailable(uint8_t pin) const {
    return permittedDsPin(pin) &&
        (pin == 0 || (pin != ntc_.pin && pinmap::settings().auxPinFree(pin)));
}

bool HardwareTemperature::ntcPinAvailable(uint8_t pin) const {
    return permittedNtcPin(pin) &&
        (pin == 0 || (pin != dsPin_ && pinmap::settings().auxPinFree(pin)));
}

bool HardwareTemperature::setDsPin(uint8_t pin) {
    if (!storageReady_ || !dsPinAvailable(pin)) return false;
    const uint8_t previous = dsPin_;
    const uint8_t ntcPin = static_cast<uint8_t>(ntc_.pin);
    if (!pinmap::settings().reserveAuxPins(ntcPin, pin)) return false;
    if (pin != previous &&
        preferences_.putBytes(dsPinKey(), &pin, sizeof(pin)) != sizeof(pin)) {
        pinmap::settings().reserveAuxPins(ntcPin, previous);
        return false;
    }
    if (pin != previous && previous != 0) pinMode(previous, INPUT);
    dsPin_ = pin;
    rescan();
    return true;
}

bool HardwareTemperature::setNtcConfig(const NtcConfig& config) {
    if (!storageReady_ || !config.valid() ||
        !ntcPinAvailable(static_cast<uint8_t>(config.pin))) return false;
    const uint8_t previous = pinmap::settings().reservedAuxPin();
    if (!pinmap::settings().reserveAuxPin(static_cast<uint8_t>(config.pin))) return false;
    if (memcmp(&config, &ntc_, sizeof(config)) != 0 &&
        preferences_.putBytes("ntc", &config, sizeof(config)) != sizeof(config)) {
        pinmap::settings().reserveAuxPin(previous);
        return false;
    }
    ntc_ = config;
    rescan();
    return true;
}

void HardwareTemperature::sampleNtc(uint32_t nowMs) {
    if (ntcIndex_ < 0 || nowMs - lastNtcMs_ < 1000U) return;
    lastNtcMs_ = nowMs;
    Probe& probe = probes_[ntcIndex_];
    probe.valid = false;
    if (pinmap::settings().reservedAuxPin() != ntc_.pin) return;
    // Median of five independent one-shot readings. A failed conversion
    // rejects the whole batch rather than fabricating a low temperature.
    uint32_t values[5] = {};
    for (uint8_t i = 0; i < 5; ++i) {
        uint32_t value = 0;
        uint16_t checked = 0;
        if (!readNtcMv(static_cast<uint8_t>(ntc_.pin), value) ||
            !ntc_.temperature(value, checked)) return;
        uint8_t j = i;
        while (j > 0 && values[j - 1] > value) {
            values[j] = values[j - 1];
            --j;
        }
        values[j] = value;
    }
    probe.valid = ntc_.temperature(values[2], probe.deciC);
    if (probe.valid) probe.sampleMs = nowMs;
}

bool HardwareTemperature::setMode(uint8_t channel, Mode mode) {
    if (channel >= board::kChannelCount || static_cast<uint8_t>(mode) > 2)
        return false;
    if (mode != Mode::PcOnly && !enabled()) return false;
    if (modes_[channel] == mode) return true;
    if (!storageReady_) return false;
    char key[8];
    snprintf(key, sizeof(key), "fan%u", channel + 1);
    const uint8_t value = static_cast<uint8_t>(mode);
    if (preferences_.putBytes(key, &value, 1) != 1) return false;
    modes_[channel] = mode;
    return true;
}

bool HardwareTemperature::setAddress(uint8_t channel, const char* romOrAuto) {
    if (channel >= board::kChannelCount || !romOrAuto) return false;
    if (!storageReady_ || !enabled()) return false;
    uint8_t address[8] = {};
    const bool automatic = strcmp(romOrAuto, "AUTO") == 0;
    if (!automatic) {
        if (!parseRom(romOrAuto, address))
            return false;
        bool present = false;
        for (uint8_t idx = 0; idx < count_; ++idx)
            if (memcmp(probes_[idx].rom, address, 8) == 0) present = true;
        if (!present) return false;
    }
    char key[8];
    snprintf(key, sizeof(key), "rom%u", channel + 1);
    if (preferences_.putBytes(key, address, 8) != 8) return false;
    memcpy(assignedRom_[channel], address, 8);
    mapped_[channel] = !automatic;
    lastInjectMs_[channel] = 0;
    return true;
}

HardwareTemperature::Mode HardwareTemperature::mode(uint8_t channel) const {
    return channel < board::kChannelCount ? modes_[channel] : Mode::PcOnly;
}

bool HardwareTemperature::mappedAddress(uint8_t channel, char rom[17]) const {
    if (!rom || channel >= board::kChannelCount) return false;
    if (!mapped_[channel]) {
        memcpy(rom, "AUTO", 5);
        return true;
    }
    snprintf(rom, 17, "%02X%02X%02X%02X%02X%02X%02X%02X",
             assignedRom_[channel][0], assignedRom_[channel][1],
             assignedRom_[channel][2], assignedRom_[channel][3],
             assignedRom_[channel][4], assignedRom_[channel][5],
             assignedRom_[channel][6], assignedRom_[channel][7]);
    return true;
}

int8_t HardwareTemperature::resolve(uint8_t channel) const {
    if (channel >= board::kChannelCount) return -1;
    if (!mapped_[channel]) {
        // With multiple devices, AUTO must not attach a fan to an arbitrary
        // ROM: a changed discovery order might cool the wrong component.
        return count_ == 1 ? 0 : -1;
    }
    for (uint8_t idx = 0; idx < count_; ++idx)
        if (memcmp(assignedRom_[channel], probes_[idx].rom, 8) == 0)
            return static_cast<int8_t>(idx);
    return -1;
}

bool HardwareTemperature::acceptsPc(uint8_t channel) const {
    return channel < board::kChannelCount && mode(channel) != Mode::Local;
}

void HardwareTemperature::notePc(uint8_t channel, uint32_t nowMs) {
    if (channel >= board::kChannelCount) return;
    pcReceivedMs_[channel] = nowMs;
    pcSeen_[channel] = true;
}

bool HardwareTemperature::fresh(uint32_t nowMs) const {
    return count_ > 0 && probes_[0].valid &&
        nowMs - probes_[0].sampleMs <= 3000U;
}

bool HardwareTemperature::sensorInfo(uint8_t index, char rom[17],
                                     uint16_t& deci, bool& valid,
                                     uint32_t& ageMs, uint32_t nowMs) const {
    if (!rom || index >= count_) return false;
    snprintf(rom, 17, "%02X%02X%02X%02X%02X%02X%02X%02X",
             probes_[index].rom[0], probes_[index].rom[1],
             probes_[index].rom[2], probes_[index].rom[3],
             probes_[index].rom[4], probes_[index].rom[5],
             probes_[index].rom[6], probes_[index].rom[7]);
    valid = probes_[index].valid && nowMs - probes_[index].sampleMs <= 3000U;
    deci = valid ? probes_[index].deciC : 0;
    ageMs = valid ? nowMs - probes_[index].sampleMs : 0;
    return true;
}

void HardwareTemperature::update(uint32_t nowMs, CoolingController& cooling) {
    const uint8_t dsCount = count_ - (ntcIndex_ >= 0 ? 1 : 0);
    if (dsCount > 0) {
    // Conversion runs for every discovered probe, with a single 1-Wire request.
    // Never block the cooling loop while the DS18B20 converts (up to 750ms).
    if (!conversionPending_) {
        if (lastRequestMs_ == 0 || nowMs - lastRequestMs_ >= 1000U) {
            sensor_.requestTemperatures();
            conversionMs_ = nowMs;
            lastRequestMs_ = nowMs;
            conversionPending_ = true;
        }
    } else if (nowMs - conversionMs_ >= 800U) {
        conversionPending_ = false;
        for (uint8_t i = 0; i < dsCount; ++i) {
            Probe& probe = probes_[i];
            // getTempC validates the scratchpad CRC via the DallasTemperature
            // library; unplugged (-127C), reset-default (85C) and invalid
            // values are not allowed to refresh the fan watchdog.
            const float celsius = sensor_.getTempC(probe.rom);
            probe.valid = celsius >= 0.0f && celsius <= 125.0f &&
                          (celsius < 84.9f || celsius > 85.1f);
            if (probe.valid) {
                probe.deciC = static_cast<uint16_t>(celsius * 10.0f + 0.5f);
                probe.sampleMs = nowMs;
            }
        }
    }
    }
    sampleNtc(nowMs);
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        const Mode configured = modes_[ch];
        if (configured == Mode::PcOnly) continue;
        if (configured == Mode::Backup && pcSeen_[ch] &&
            nowMs - pcReceivedMs_[ch] < 6000U) continue;
        const int8_t index = resolve(ch);
        if (index < 0) continue;
        const Probe& probe = probes_[index];
        if (probe.valid && nowMs - probe.sampleMs <= 3000U &&
            lastInjectMs_[ch] != probe.sampleMs) {
            cooling.setHardwareTemperature(ch, probe.deciC, nowMs, isNtc(static_cast<uint8_t>(index)), probe.sampleMs);
            lastInjectMs_[ch] = probe.sampleMs;
        }
    }
}
