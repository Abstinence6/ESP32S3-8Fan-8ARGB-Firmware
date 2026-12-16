#include <Arduino.h>
#include <nvs.h>
#include "C6PinConfig.h"
#include "C6PowerSense.h"
#include "C6Ota.h"
#include "LightPins.h"
#include "MetadataWire.h"
#include <array>
#if defined(ARDUINO_ARCH_ESP32)
#include <esp_timer.h>
#include <mutex>
#include "C6PowerPulse.h"
#endif

#if defined(FANARGB_LIGHT_C6) && defined(ARDUINO_ARCH_ESP32) && defined(FANARGB_LIGHT_C6_PRESERVE_NVS)
extern "C" esp_err_t __real_nvs_flash_init();
extern "C" esp_err_t __wrap_nvs_flash_init() {
    // Preserve every namespace if a new image cannot open existing NVS. Arduino
    // otherwise erases this partition before setup() and OTA health/rollback.
    const esp_err_t result = __real_nvs_flash_init();
    return result == ESP_ERR_NVS_NO_FREE_PAGES || result == ESP_ERR_NVS_NEW_VERSION_FOUND
        ? ESP_FAIL : result;
}
#endif

namespace lightpins {
namespace {
constexpr size_t kPowerSwitch = kArgbPinCount, kPowerLed = kPowerSwitch + 1, kStatusLed = kPowerLed + 1;
using LegacyMap = std::array<int8_t, kArgbPinCount>;
using RoleMap = std::array<int8_t, kArgbPinCount + 2>;
using Map = std::array<int8_t, kArgbPinCount + 3>;
constexpr Map kNone = {-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1};
#if FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
constexpr int8_t kStatusDefault = 8;
constexpr bool statusAllowed(int pin) { return allowed(pin) || pin == 8; }
#else
constexpr int8_t kStatusDefault = -1;
constexpr bool statusAllowed(int pin) { return pin == -1; }
#endif
#ifdef FANARGB_LIGHT_C6_DEFAULT_MAP
constexpr Map kDefault = {0, 1, 2, 3, 19, 20, 21, 22, -1, -1, kStatusDefault};
#else
constexpr Map kDefault = {-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,kStatusDefault};
#endif
constexpr uint32_t kLegacyFormat = 0x31475036; // C6 ARGB pin record, version 1
constexpr uint32_t kRoleFormat = 0x32475036;   // C6 ARGB and PC roles, version 2
constexpr uint32_t kStatusFormat = 0x33475036; // v3: adds configurable status LED
constexpr char kKey[] = "map";
constexpr uint32_t kSenseFormat = 0x31535036; // PC sense polarity, version 1
constexpr char kSenseKey[] = "pc-sense";
struct LegacyRecord { uint32_t format; LegacyMap pins; uint32_t crc; };
struct RoleRecord { uint32_t format; RoleMap pins; uint8_t reserved[2]; uint32_t crc; };
struct StatusRecord { uint32_t format; Map pins; uint8_t reserved; uint32_t crc; };
struct SenseRecord { uint32_t format; int8_t pin; lightpower::Polarity polarity; uint8_t reserved[2]; uint32_t crc; };
static_assert(sizeof(LegacyRecord) == 16 && offsetof(LegacyRecord, crc) == 12, "C6 pin record v1 layout");
static_assert(sizeof(RoleRecord) == 20 && offsetof(RoleRecord, crc) == 16, "C6 pin record v2 layout");
static_assert(sizeof(StatusRecord) == 20 && offsetof(StatusRecord, crc) == 16, "C6 pin record v3 layout");
static_assert(sizeof(SenseRecord) == 12 && offsetof(SenseRecord, crc) == 8, "C6 PC sense record v1 layout");
enum class State { Empty, Valid, Invalid, Unavailable };
const char* const kStates[] = {"EMPTY", "VALID", "INVALID", "UNAVAILABLE"};
nvs_handle_t nvs;
Map configured = kNone, effective = kNone;
State state = State::Unavailable;
lightpower::LedSense powerLed;
SenseRecord sense{};
bool senseValid = false;
lightpower::CommandLatch powerCommands;
#if defined(ARDUINO_ARCH_ESP32)
std::mutex powerLock;
esp_timer_handle_t powerTimer = nullptr;
int powerPin = -1;
bool armPowerTimer(uint32_t ms, void*) {
    return powerTimer && esp_timer_start_once(powerTimer, uint64_t(ms) * 1000U) == ESP_OK;
}
void drivePower(bool pressed, void*) {
    if (powerPin < 0) return;
    if (pressed) {
        // The pad is already registered as a GPIO input. Preload LOW before
        // enabling the open-drain output; never source current into PWR_SW.
        digitalWrite(powerPin, LOW);
        pinMode(powerPin, OUTPUT_OPEN_DRAIN);
    } else {
        // Disconnect the sink completely: no output or internal pull-up.
        pinMode(powerPin, INPUT);
    }
}
lightpower::Pulse powerPulse(armPowerTimer, drivePower, nullptr);
void releasePower(void*) {
    std::lock_guard<std::mutex> guard(powerLock);
    powerPulse.release();
}
#endif

constexpr bool valid(const Map& pins) {
    uint32_t used = 0;
    for (size_t i = 0; i < pins.size(); ++i) {
        const int pin = pins[i];
        if (!(i == kStatusLed ? statusAllowed(pin) : allowed(pin))) return false;
        if (pin == -1) continue;
        const uint32_t bit = 1U << pin;
        if (used & bit) return false;
        used |= bit;
    }
    return true;
}
static_assert(valid(kDefault), "Invalid or duplicate default C6 ARGB GPIO");

template<class Record>
uint32_t checksum(const Record& record) {
    return PortableMetadata::crc32(reinterpret_cast<const uint8_t*>(&record), offsetof(Record, crc));
}

State readSaved(Map& pins) {
    pins = kNone;
    nvs_type_t type;
    const esp_err_t found = nvs_find_key(nvs, kKey, &type);
    if (found == ESP_ERR_NVS_NOT_FOUND) return State::Empty;
    if (found != ESP_OK) return State::Unavailable;
    if (type != NVS_TYPE_BLOB) return State::Invalid;
    uint8_t bytes[sizeof(StatusRecord)];
    size_t length = sizeof(bytes);
    const esp_err_t loaded = nvs_get_blob(nvs, kKey, bytes, &length);
    if (loaded != ESP_OK && loaded != ESP_ERR_NVS_INVALID_LENGTH) return State::Unavailable;
    if (loaded != ESP_OK) return State::Invalid;
    Map candidate = kNone;
    candidate[kStatusLed] = kStatusDefault; // v1/v2 migration retains the onboard LED.
    if (length == sizeof(LegacyRecord)) {
        LegacyRecord record;
        memcpy(&record, bytes, sizeof(record));
        if (record.format != kLegacyFormat || record.crc != checksum(record)) return State::Invalid;
        for (size_t i = 0; i < kArgbPinCount; ++i) candidate[i] = record.pins[i];
    } else if (length == sizeof(RoleRecord)) {
        RoleRecord record;
        memcpy(&record, bytes, sizeof(record));
        if (record.format == kStatusFormat) {
            StatusRecord statusRecord;
            memcpy(&statusRecord, bytes, sizeof(statusRecord));
            if (statusRecord.reserved || statusRecord.crc != checksum(statusRecord)) return State::Invalid;
            candidate = statusRecord.pins;
        } else {
            if (record.format != kRoleFormat || record.reserved[0] || record.reserved[1] ||
                record.crc != checksum(record)) return State::Invalid;
            for (size_t i = 0; i < record.pins.size(); ++i) candidate[i] = record.pins[i];
        }
    } else {
        return State::Invalid;
    }
    if (!valid(candidate)) return State::Invalid;
    pins = candidate;
    return State::Valid;
}

bool pending() { return state == State::Valid && configured != effective; }

bool readSense(SenseRecord& candidate) {
    nvs_type_t type;
    size_t length = sizeof(candidate);
    if (!nvs || nvs_find_key(nvs, kSenseKey, &type) != ESP_OK || type != NVS_TYPE_BLOB ||
        nvs_get_blob(nvs, kSenseKey, &candidate, &length) != ESP_OK || length != sizeof(candidate) ||
        candidate.format != kSenseFormat || candidate.reserved[0] || candidate.reserved[1] ||
        candidate.crc != checksum(candidate)) return false;
    if (candidate.polarity == lightpower::Polarity::None) return candidate.pin == -1;
    return (candidate.polarity == lightpower::Polarity::High || candidate.polarity == lightpower::Polarity::Low) &&
           candidate.pin >= 0 && allowed(candidate.pin);
}

lightpower::Polarity configuredPolarity() {
    return senseValid && sense.pin >= 0 && sense.pin == configured[kPowerLed]
        ? sense.polarity : lightpower::Polarity::None;
}

lightpower::Polarity appliedPolarity() {
    return !pending() && sense.pin == effective[kPowerLed]
        ? configuredPolarity() : lightpower::Polarity::None;
}

void resetPowerSense() {
    powerLed.begin(effective[kPowerLed], appliedPolarity());
    powerCommands = lightpower::CommandLatch{};
}

bool saveSense(lightpower::Polarity polarity, int8_t pin) {
    SenseRecord candidate{kSenseFormat, polarity == lightpower::Polarity::None ? int8_t(-1) : pin, polarity, {}, 0};
    candidate.crc = checksum(candidate);
    if (senseValid && !memcmp(&candidate, &sense, sizeof(candidate))) return true;
    if (!nvs || state == State::Unavailable || nvs_set_blob(nvs, kSenseKey, &candidate, sizeof(candidate)) != ESP_OK)
        return false;
    SenseRecord saved{};
    if (nvs_commit(nvs) != ESP_OK || !readSense(saved) || memcmp(&saved, &candidate, sizeof(candidate))) {
        // A partially successful NVS operation cannot authorize an input level.
        senseValid = false;
        resetPowerSense();
        return false;
    }
    sense = saved;
    senseValid = true;
    resetPowerSense();
    return true;
}

void printPcState(Stream& out) {
    const auto polarity = configuredPolarity();
    const auto actual = pcPowerStatus().state;
    out.print(F("PCSTATE POLARITY="));
    out.print(polarity == lightpower::Polarity::High ? "high" : polarity == lightpower::Polarity::Low ? "low" : "none");
    out.print(F(" STATE="));
    out.print(actual == lightpower::State::On ? "on" : actual == lightpower::State::Off ? "off" : "unknown");
    out.print(F(" PWR_LED_LEVEL=")); out.println(powerLed.level());
}

const char* savePolarity(char*& arguments) {
    const char* value = strtok_r(nullptr, " \t", &arguments);
    if (!value || strtok_r(nullptr, " \t", &arguments)) return "ERR PCSTATE arguments";
    lightpower::Polarity polarity;
    if (!strcmp(value, "none")) polarity = lightpower::Polarity::None;
    else if (!strcmp(value, "high")) polarity = lightpower::Polarity::High;
    else if (!strcmp(value, "low")) polarity = lightpower::Polarity::Low;
    else return "ERR PCSTATE arguments";
    if (polarity != lightpower::Polarity::None && configured[kPowerLed] < 0) return "ERR PCSTATE PWR_LED unavailable";
    if (lightota::busy()) return "ERR PCSTATE OTA busy";
#if defined(ARDUINO_ARCH_ESP32)
    {
        std::lock_guard<std::mutex> guard(powerLock);
        if (powerPulse.active()) return "ERR PCSTATE busy";
    }
#endif
    return saveSense(polarity, configured[kPowerLed]) ? "OK PCSTATE_SAVED" : "ERR PCSTATE NVS";
}

void printMap(Stream& out, const Map& pins, size_t first, size_t end) {
    for (size_t i = first; i < end; ++i) {
        if (i != first) out.print(",");
        out.print(static_cast<int>(pins[i]));
    }
}

void printStatus(Stream& out, bool full, bool status = false) {
    // Existing PC settings need a usable baseline map to be reported as VALID.
    const bool legacyDefault = memcmp(kDefault.data(), kNone.data(), kStatusLed) != 0;
    const State reported = state == State::Empty && (legacyDefault || (status && kStatusDefault >= 0)) ? State::Valid : state;
    out.print(F("PINCFG STATE=")); out.print(kStates[static_cast<unsigned>(reported)]);
    const bool argbPending = memcmp(configured.data(), effective.data(), kArgbPinCount) != 0;
    const bool pcPending = memcmp(configured.data(), effective.data(), kStatusLed) != 0;
    out.print(F(" PENDING=")); out.print((status ? pending() : state == State::Valid && (full ? pcPending : argbPending)) ? 1 : 0);
    out.print(F(" ALLOWED="));
    bool first = true;
    for (int pin = 0; pin < 31; ++pin) {
        if (!allowed(pin)) continue;
        if (!first) out.print(",");
        out.print(pin);
        first = false;
    }
    out.print(F(" CONFIGURED=")); printMap(out, configured, 0, kArgbPinCount);
    out.print(F(" EFFECTIVE=")); printMap(out, effective, 0, kArgbPinCount);
    if (full) {
        out.print(F(" PC_CONFIGURED=")); printMap(out, configured, kPowerSwitch, kStatusLed);
        out.print(F(" PC_EFFECTIVE=")); printMap(out, effective, kPowerSwitch, kStatusLed);
        out.print(F(" PWR_LED_LEVEL="));
        out.print(powerLed.level());
    }
    if (status) {
        out.print(F(" STATUS_CONFIGURED=")); out.print(static_cast<int>(configured[kStatusLed]));
        out.print(F(" STATUS_EFFECTIVE=")); out.print(static_cast<int>(effective[kStatusLed]));
        out.print(F(" STATUS_ALLOWED="));
        bool firstStatus = true;
        for (int pin = 0; pin < 31; ++pin) if (statusAllowed(pin)) {
            if (!firstStatus) out.print(",");
            out.print(pin); firstStatus = false;
        }
    }
    out.println("");
}

bool conflictsWithLive(const Map& candidate) {
    // A PC-role pin cannot change owners while its previous assignment is applied.
    // ARGB-only swaps retain the existing behavior.
    for (size_t i = 0; i < candidate.size(); ++i) {
        if (candidate[i] < 0) continue;
        for (size_t j = 0; j < effective.size(); ++j) {
            if (i != j && (i >= kPowerSwitch || j >= kPowerSwitch) && candidate[i] == effective[j]) return true;
        }
    }
    return false;
}

esp_err_t store(const Map& candidate) {
    if (candidate[kStatusLed] != kStatusDefault) {
        StatusRecord record{kStatusFormat, candidate, 0, 0};
        record.crc = checksum(record);
        return nvs_set_blob(nvs, kKey, &record, sizeof(record));
    }
    if (candidate[kPowerSwitch] < 0 && candidate[kPowerLed] < 0) {
        LegacyRecord record{kLegacyFormat, {}, 0};
        for (size_t i = 0; i < kArgbPinCount; ++i) record.pins[i] = candidate[i];
        record.crc = checksum(record);
        return nvs_set_blob(nvs, kKey, &record, sizeof(record));
    }
    RoleRecord record{kRoleFormat, {}, {}, 0};
    for (size_t i = 0; i < record.pins.size(); ++i) record.pins[i] = candidate[i];
    record.crc = checksum(record);
    return nvs_set_blob(nvs, kKey, &record, sizeof(record));
}

const char* save(char*& arguments, size_t count) {
    // Old clients may still change ARGB, but must never clear or repurpose PC roles.
    Map candidate = configured;
    for (size_t i = 0; i < count; ++i) {
        auto& pin = candidate[i];
        const char* token = strtok_r(nullptr, " \t", &arguments);
        if (token && !strcmp(token, "-1")) { pin = -1; continue; }
        uint32_t value;
        if (!metadatawire::number(token, 30, value)) return "ERR PINCFG arguments";
        pin = static_cast<int8_t>(value);
    }
    if (strtok_r(nullptr, " \t", &arguments)) return "ERR PINCFG arguments";
    if (!valid(candidate)) return "ERR PINCFG reserved or duplicate GPIO";
    if (conflictsWithLive(candidate)) return "ERR PINCFG live GPIO conflict";
    if (lightota::busy()) return "ERR PINCFG OTA busy";
    if (state == State::Unavailable) return "ERR PINCFG NVS";
    if (state == State::Valid && candidate == configured) return "OK PINCFG_SAVED";
    // Invalidate before the map write, even for A -> B -> A without a reboot.
    // A failed map save may leave polarity unset, but cannot revive old wiring.
    if (candidate[kPowerLed] != configured[kPowerLed] && !saveSense(lightpower::Polarity::None, -1))
        return "ERR PINCFG NVS";
    if (store(candidate) != ESP_OK || nvs_commit(nvs) != ESP_OK)
        return "ERR PINCFG NVS";
    state = readSaved(configured);
    return state == State::Valid && configured == candidate ? "OK PINCFG_SAVED" : "ERR PINCFG NVS";
}
} // namespace

void begin() {
    configured = effective = kNone;
    sense = SenseRecord{};
    senseValid = false;
    if (nvs) nvs_close(nvs);
    nvs = 0;
    state = nvs_open("light-c6-pins", NVS_READWRITE, &nvs) == ESP_OK
        ? readSaved(configured) : State::Unavailable;
    if (state == State::Empty) configured = kDefault;
    effective = configured;
#if defined(ARDUINO_ARCH_ESP32)
    powerPin = -1;
#endif
    if (effective[kPowerSwitch] >= 0) {
#if defined(ARDUINO_ARCH_ESP32)
        powerPin = effective[kPowerSwitch];
        // Remain high-impedance from setup through timer creation or failure.
        pinMode(powerPin, INPUT);
        esp_timer_create_args_t args{};
        args.callback = releasePower;
        args.name = "pc-pulse";
        if (!powerTimer && esp_timer_create(&args, &powerTimer) != ESP_OK) powerTimer = nullptr;
#else
        pinMode(effective[kPowerSwitch], INPUT);
#endif
    }
    senseValid = readSense(sense);
    resetPowerSense();
}

bool storageReady() { return state == State::Empty || state == State::Valid; }

void pollPowerSense(uint32_t now) {
    powerLed.poll(now);
    powerCommands.observe(appliedPolarity() == lightpower::Polarity::None ? lightpower::State::Unknown : powerLed.state());
}
const char* powerLedLevel() { return powerLed.level(); }
lightpower::Status pcPowerStatus() {
    lightpower::Status result;
    result.configured = effective[kPowerSwitch] >= 0 && effective[kPowerLed] >= 0;
    const bool hasPolarity = appliedPolarity() != lightpower::Polarity::None;
    if (hasPolarity) result.state = powerLed.state();
#if defined(ARDUINO_ARCH_ESP32)
    std::lock_guard<std::mutex> guard(powerLock);
    result.available = result.configured && hasPolarity && powerTimer && powerPin == effective[kPowerSwitch] &&
                       !pending() && !lightota::busy();
    result.busy = powerPulse.active();
    result.forceAvailable = result.available && result.state == lightpower::State::On && !result.busy &&
                            !powerCommands.repeated(lightpower::Command::ForceOff);
#endif
    return result;
}

lightpower::Result requestPcPower(lightpower::Command command) {
#if defined(ARDUINO_ARCH_ESP32)
    const auto actual = pcPowerStatus();
    if (!actual.available || actual.state == lightpower::State::Unknown) return lightpower::Result::Unavailable;
    switch (command) {
        case lightpower::Command::On:
            if (actual.state == lightpower::State::On) return lightpower::Result::NoChange;
            break;
        case lightpower::Command::Off:
            if (actual.state == lightpower::State::Off) return lightpower::Result::NoChange;
            break;
        case lightpower::Command::ForceOff:
            if (actual.state != lightpower::State::On) return lightpower::Result::Unavailable;
            break;
        default: return lightpower::Result::Unavailable;
    }
    powerCommands.observe(actual.state);
    if (powerCommands.repeated(command)) return lightpower::Result::Repeated;
    std::lock_guard<std::mutex> guard(powerLock);
    const bool available = powerPin >= 0 && powerTimer && !pending() && !lightota::busy();
    const auto pulse = powerPulse.start(available, command == lightpower::Command::ForceOff);
    if (pulse == lightpower::PulseResult::Started) {
        powerCommands.started(command);
        return lightpower::Result::Started;
    }
    if (pulse == lightpower::PulseResult::Busy) return lightpower::Result::Busy;
    if (pulse == lightpower::PulseResult::TimerFailed) return lightpower::Result::TimerFailed;
#else
    (void)command;
#endif
    return lightpower::Result::Unavailable;
}
void readStatus(Stream& out, bool full, bool status) { printStatus(out, full, status); }
int statusLedPin() { return effective[kStatusLed]; }
bool restartPending() { return pending(); }

void powerConsole(char*& arguments, Stream& out) {
    const char* op = strtok_r(nullptr, " \t", &arguments);
#if defined(ARDUINO_ARCH_ESP32)
    if (op && !strcmp(op, "FORCE") && !strtok_r(nullptr, " \t", &arguments)) {
        const auto result = requestPcPower(lightpower::Command::ForceOff);
        if (result == lightpower::Result::Started) out.println(F("OK PC_PULSE"));
        else if (result == lightpower::Result::Busy || result == lightpower::Result::Repeated) out.println(F("ERR PC busy"));
        else out.println(F("ERR PC unavailable"));
        return;
    }
    if (op && !strcmp(op, "PRESS") && !strtok_r(nullptr, " \t", &arguments)) {
        std::lock_guard<std::mutex> guard(powerLock);
        const bool available = powerPin >= 0 && powerTimer && !pending() && !lightota::busy();
        const auto result = powerPulse.start(available, false);
        if (result == lightpower::PulseResult::Started) out.println(F("OK PC_PULSE"));
        else if (result == lightpower::PulseResult::Busy) out.println(F("ERR PC busy"));
        else out.println(F("ERR PC unavailable"));
        return;
    }
#endif
    if (!op || strcmp(op, "STATUS") || strtok_r(nullptr, " \t", &arguments)) {
        out.println(F("ERR PC unavailable"));
        return;
    }
#if defined(ARDUINO_ARCH_ESP32)
    std::lock_guard<std::mutex> guard(powerLock);
    out.print(F("PC PULSE=")); out.print(powerTimer && powerPin >= 0 ? 1 : 0);
    out.print(F(" BUSY=")); out.print(powerPulse.active() ? 1 : 0);
    out.print(F(" PWR_LED_LEVEL="));
#else
    out.print(F("PC disabled BUSY=0 PWR_LED_LEVEL="));
#endif
    out.println(powerLedLevel());
}

void disableOutputs() {
    for (size_t i = 0; i < kArgbPinCount; ++i) effective[i] = -1;
    if (state == State::Empty && configured != kNone) {
        configured = effective = kNone;
        state = State::Unavailable;
    }
}
bool argbEnabled(uint8_t ch) { return ch < kArgbPinCount && effective[ch] != -1; }
uint8_t argbPin(uint8_t ch) { return static_cast<uint8_t>(effective[ch]); }

bool console(const char* command, char*& arguments, Stream& out) {
    const char* op = strtok_r(nullptr, " \t", &arguments);
    if (!strcmp(command, "PCSTATE?") && !op) {
        printPcState(out);
    } else if (!strcmp(command, "PCSTATE") && op && !strcmp(op, "POLARITY")) {
        out.println(savePolarity(arguments));
    } else if (!strcmp(command, "PCSTATE?") || !strcmp(command, "PCSTATE")) {
        out.println(F("ERR PCSTATE arguments"));
    } else if (!strcmp(command, "PINCFG?") && !op) {
        printStatus(out, false);
    } else if (!strcmp(command, "PINCFG") && op && !strcmp(op, "FULL?") && !strtok_r(nullptr, " \t", &arguments)) {
        printStatus(out, true);
#if FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
    } else if (!strcmp(command, "PINCFG") && op && !strcmp(op, "ALL?") && !strtok_r(nullptr, " \t", &arguments)) {
        printStatus(out, true, true);
    } else if (!strcmp(command, "PINCFG") && op && !strcmp(op, "SETALL")) {
        out.println(save(arguments, configured.size()));
#endif
    } else if (!strcmp(command, "PINCFG") && op && (!strcmp(op, "SET") || !strcmp(op, "SETROLES"))) {
        out.println(save(arguments, !strcmp(op, "SETROLES") ? kStatusLed : kArgbPinCount));
    } else if (!strcmp(command, "PINCFG") && op && !strcmp(op, "REBOOT") &&
               !strtok_r(nullptr, " \t", &arguments)) {
        if (lightota::busy()) out.println(F("ERR PINCFG OTA busy"));
        else if (!pending()) out.println(F("ERR PINCFG no pending map"));
        else { out.println(F("OK PINCFG_REBOOT")); return true; }
    } else {
        out.println(F("ERR PINCFG arguments"));
    }
    return false;
}
} // namespace lightpins
