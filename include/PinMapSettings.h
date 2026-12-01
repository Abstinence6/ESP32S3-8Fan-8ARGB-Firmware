#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "BoardConfig.h"

// Runtime routing is loaded BEFORE fans, TACH interrupts or ARGB are started.
// Changes to NVS are never applied to live outputs: a power-cycle/reboot is
// mandatory. Validate the actual PCB and external fail-ON hardware first.
namespace pinmap {

struct Pins {
    uint8_t pwm[board::kChannelCount] = {};
    uint8_t tach[board::kChannelCount] = {};
    uint8_t argb[board::kChannelCount] = {};
    // Zero means unassigned (not GPIO0). Both PC pins must be set together.
    uint8_t pcPower = 0;
    uint8_t pcSense = 0;
};

inline Pins defaults() {
    Pins result = {};
    for (uint8_t i = 0; i < board::kChannelCount; ++i) {
        result.pwm[i] = board::kFanPwmPins[i];
        result.tach[i] = board::kFanTachPins[i];
        result.argb[i] = board::kArgbDataPins[i];
    }
#if PC_POWER_ENABLED
    result.pcPower = board::kPcPowerPin;
    result.pcSense = board::kPcSensePin;
#endif
    return result;
}

inline uint8_t at(const Pins& pins, uint8_t index) {
    return index < board::kChannelCount ? pins.pwm[index] :
        index < board::kChannelCount * 2U ? pins.tach[index - board::kChannelCount] :
        pins.argb[index - board::kChannelCount * 2U];
}

inline bool allowed(uint8_t pin, uint8_t slot) {
    // Both optocouplers remain physically connected even when the feature is
    // disabled. Never let a saved or runtime fan/ARGB map drive these nets.
    if (board::kLc25 && (pin == board::kLc25PcPowerPin || pin == board::kLc25PcSensePin))
        return false;
#if FANARGB_N16R8_SAFE
    // Permit only the three INACTIVE, legacy channel-2 placeholders.
    // No enabled pin may ever be assigned to Octal PSRAM GPIO33..37,
    // even through a previously saved NVS pin-map transaction.
    if (pin >= 33 && pin <= 37)
        return (slot % board::kChannelCount) == 1U &&
               pin == board::pinAt(slot);
#endif
    if (pin > 48 || pin == 0 || pin == 3 || pin == 19 || pin == 20 ||
        (pin >= 22 && pin <= 32) ||
        ((pin == 43 || pin == 44) && !board::kNativeUsbUartPins) ||
        pin == 45) return false;
    // GPIO33-37 are flash/PSRAM signals on OCTAL variants. Their existing
    // slot assignments are grandfathered, never silently moved to a new role.
    if (pin >= 33 && pin <= 37 && pin != board::pinAt(slot))
        return false;
    // GPIO46 is a strapping pin; verify external reset/boot circuitry.
    // Preserve a legacy assignment only; do not allow new users of GPIO46.
    if (pin == 46 && pin != board::pinAt(slot))
        return false;
#if PC_POWER_ENABLED
    if (pin == board::kPcPowerPin || pin == board::kPcSensePin) return false;
#endif
#if HARDWARE_TEMP_ENABLED
    if (pin == board::kHardwareTempPin) return false;
#endif
    return true;
}

// New auxiliary roles exclude boot straps, USB and flash/PSRAM.
// Native USB may reuse UART0 pins, except TX as PWR_SW.
// GPIO33/34 are grandfathered only for explicitly compiled legacy PC pins.
inline bool allowedPcPin(uint8_t pin, bool sense) {
    if (pin == 0) return true;
    if (board::kLc25)
        return pin == (sense ? board::kLc25PcSensePin : board::kLc25PcPowerPin);
    if ((pin == 43 && (!board::kNativeUsbUartPins || !sense)) ||
        (pin == 44 && !board::kNativeUsbUartPins)) return false;
#if PC_POWER_ENABLED
    if (pin == (sense ? board::kPcSensePin : board::kPcPowerPin)) return true;
#endif
    if (!((pin >= 1 && pin <= 18 && pin != 3) || pin == 21 ||
          (pin >= 38 && pin <= 42) ||
          (board::kNativeUsbUartPins && (pin == 43 || pin == 44)) ||
          pin == 47 || pin == 48)) return false;
#if HARDWARE_TEMP_ENABLED
    if (pin == board::kHardwareTempPin) return false;
#endif
    return true;
}
inline bool validate(const Pins& pins) {
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        if ((pins.pwm[ch] == 0) != (pins.tach[ch] == 0)) return false;
    if ((pins.pcPower == 0) != (pins.pcSense == 0) ||
        (pins.pcPower && pins.pcPower == pins.pcSense) ||
        !allowedPcPin(pins.pcPower, false) || !allowedPcPin(pins.pcSense, true))
        return false;
    for (uint8_t a = 0; a < 3 * board::kChannelCount; ++a) {
        const uint8_t candidate = at(pins, a);
        if (!candidate) continue;
        if (!allowed(candidate, a)) return false;
        if (candidate == pins.pcPower || candidate == pins.pcSense) return false;
        for (uint8_t b = 0; b < a; ++b)
            if (candidate == at(pins, b)) return false;
    }
    return true;
}

class Settings {
public:
    bool begin() {
        applied_ = defaults();
        saved_ = defaults();
        // A different physical build must not inherit the previous PCB map.
        // Isolate runtime GPIO edits in NVS per hardware profile.
        if (!storage_.begin(board::kLc25 ? "pinmap-lc25-v1" :
                            board::kN16R8Prototype ? "pinmap-proto-v2" : "pinmap-v1", false)) return false;
        const size_t storedLength = storage_.getBytesLength("pins");
        if (storedLength == 0) return true; // Fresh NVS: factory pin mapping.
        Record record = {};
        if (storedLength != sizeof(record) ||
            storage_.getBytes("pins", &record, sizeof(record)) != sizeof(record) ||
            record.magic != kMagic || (record.version != 1 && record.version != 2) ||
            record.crc != checksum(record))
            return false; // Corrupt NVS must not enable incorrect GPIO outputs.
        // Version 1 used three reserved bytes. Preserve the record size and
        // legacy compiled PC assignment without rewriting NVS at boot.
        if (record.version == 1) {
            record.pins.pcPower = defaults().pcPower;
            record.pins.pcSense = defaults().pcSense;
        }
        if (!validate(record.pins)) return false;
        applied_ = record.pins;
        saved_ = record.pins;
        return true;
    }
    const Pins& applied() const { return applied_; }
    const Pins& saved() const { return saved_; }
    // Runtime auxiliary input reservation; check both active and next-boot maps.
    bool auxPinFree(uint8_t gpio) const {
        if (gpio == 0) return true;
        if (board::kLc25 && (gpio == board::kLc25PcPowerPin || gpio == board::kLc25PcSensePin))
            return false;
        if (gpio == applied_.pcPower || gpio == applied_.pcSense ||
            gpio == saved_.pcPower || gpio == saved_.pcSense) return false;
        for (uint8_t i = 0; i < 3 * board::kChannelCount; ++i)
            if (at(applied_, i) == gpio || at(saved_, i) == gpio) return false;
        return true;
    }
    bool reserveAuxPins(uint8_t ntc, uint8_t ds) {
        if ((ntc != 0 && ntc == ds) || !auxPinFree(ntc) || !auxPinFree(ds))
            return false;
        reservedAuxPin_ = ntc;
        reservedDsPin_ = ds;
        return true;
    }
    bool reserveAuxPin(uint8_t gpio) { return reserveAuxPins(gpio, reservedDsPin_); }
    uint8_t reservedAuxPin() const { return reservedAuxPin_; }
    uint8_t reservedDsPin() const { return reservedDsPin_; }
    bool rebootNeeded() const {
        return memcmp(&applied_, &saved_, sizeof(Pins)) != 0;
    }

    bool start(uint32_t nowMs) {
        if (transaction_) return false;
        staging_ = saved_;
        transaction_ = true;
        startedMs_ = nowMs;
        return true;
    }
    bool set(uint8_t kind, uint8_t channel, uint8_t gpio, uint32_t nowMs) {
        if (!active(nowMs) || channel >= board::kChannelCount || kind > 2 ||
            gpio > 48) return false;
        uint8_t* dst = kind == 0 ? staging_.pwm : kind == 1 ?
                       staging_.tach : staging_.argb;
        dst[channel] = gpio;
        // A temporary collision during a pin swap is permitted; commit
        // validates all 24 roles as a single atomic map.
        return true;
    }
    bool setPcPins(uint8_t power, uint8_t sense, uint32_t nowMs) {
        if (!active(nowMs) || power > 48 || sense > 48) return false;
        staging_.pcPower = power;
        staging_.pcSense = sense;
        return true;
    }
    bool commit(uint32_t nowMs) {
        if (!active(nowMs) || !validate(staging_)) return false;
        if ((staging_.pcPower && (staging_.pcPower == reservedAuxPin_ || staging_.pcPower == reservedDsPin_)) ||
            (staging_.pcSense && (staging_.pcSense == reservedAuxPin_ || staging_.pcSense == reservedDsPin_)))
            return false;
        for (uint8_t i = 0; i < 3 * board::kChannelCount; ++i) {
            const uint8_t pin = at(staging_, i);
            if ((reservedAuxPin_ != 0 && pin == reservedAuxPin_) ||
                (reservedDsPin_ != 0 && pin == reservedDsPin_)) return false;
        }
        if (memcmp(&staging_, &saved_, sizeof(Pins)) != 0) {
            Record record = {};
            record.magic = kMagic;
            // Keep the legacy record format for ordinary complete maps
            // (including factory restore) so an intentional downgrade can
            // work only after all repurposed roles are removed.
            bool extended = staging_.pcPower != defaults().pcPower ||
                            staging_.pcSense != defaults().pcSense;
            for (uint8_t i = 0; i < 3 * board::kChannelCount; ++i)
                extended = extended || at(staging_, i) == 0;
            record.version = extended ? 2 : 1;
            record.pins = staging_;
            if (!extended) record.pins.pcPower = record.pins.pcSense = 0;
            record.crc = checksum(record);
            if (storage_.putBytes("pins", &record, sizeof(record)) != sizeof(record))
                return false;
            saved_ = staging_;
        }
        cancel();
        return true;
    }
    bool factory(uint32_t nowMs) {
        if (!start(nowMs)) return false;
        staging_ = defaults();
        if (!commit(nowMs)) {
            cancel();
            return false;
        }
        return true;
    }
    void cancel() { transaction_ = false; }
    bool active(uint32_t nowMs) {
        if (transaction_ && nowMs - startedMs_ > 30000U)
            transaction_ = false;
        return transaction_;
    }
private:
    static constexpr uint32_t kMagic = 0x50494E31UL; // PIN1
    struct Record {
        uint32_t magic = 0;
        uint8_t version = 0;
        Pins pins = {};
        uint8_t reserved[1] = {};
        uint32_t crc = 0;
    };
    static_assert(sizeof(Record) == 36 && offsetof(Record, crc) == 32,
                  "Preserve PIN1 record size and CRC offset");
    static uint32_t checksum(const Record& record) {
        uint32_t hash = 2166136261UL;
        const auto* bytes = reinterpret_cast<const uint8_t*>(&record);
        for (size_t i = 0; i < offsetof(Record, crc); ++i) {
            hash ^= bytes[i];
            hash *= 16777619UL;
        }
        return hash;
    }
    Preferences storage_;
    Pins applied_ = defaults();
    Pins saved_ = defaults();
    Pins staging_ = {};
    uint32_t startedMs_ = 0;
    uint8_t reservedAuxPin_ = 0;
    uint8_t reservedDsPin_ = 0;
    bool transaction_ = false;
};

inline Settings& settings() {
    static Settings instance;
    return instance;
}
inline uint8_t pwmPin(uint8_t channel) { return settings().applied().pwm[channel]; }
inline uint8_t tachPin(uint8_t channel) { return settings().applied().tach[channel]; }
inline uint8_t argbPin(uint8_t channel) { return settings().applied().argb[channel]; }
inline bool fanEnabled(uint8_t ch) {
    return board::channelEnabled(ch) && pwmPin(ch) != 0 && tachPin(ch) != 0;
}
inline bool argbEnabled(uint8_t ch) {
    return board::channelEnabled(ch) && argbPin(ch) != 0;
}
inline uint8_t fanMask() {
    uint8_t mask = 0;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        if (fanEnabled(ch)) mask |= 1U << ch;
    return mask;
}
inline uint8_t argbMask() {
    uint8_t mask = 0;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        if (argbEnabled(ch)) mask |= 1U << ch;
    return mask;
}

} // namespace pinmap
