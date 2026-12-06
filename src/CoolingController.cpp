#include "CoolingController.h"
#include "PinMapSettings.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

namespace {
constexpr uint32_t kMagic = 0x46414E53UL; // "FANS"
constexpr uint32_t kFaultMagic = 0x45564E54UL; // "EVNT"
constexpr uint32_t kPwmMagic = 0x50574D31UL; // "PWM1"
constexpr uint8_t kVersion = 4;
constexpr uint32_t kControlIntervalMs = 250;
constexpr uint32_t kCalWarmupMs = 1200;
constexpr uint32_t kCalPointMs = 3500;
constexpr uint8_t kCalStopWindows = 4; // bounded wait at zero duty
constexpr uint16_t kCalMinRpm = board::kMinValidRpm;
constexpr uint32_t kStallDelayMs = 4000;
constexpr uint32_t kRestartDurationMs = 2200;
constexpr uint32_t kPumpStartupMs = 4000;

void fanKey(uint8_t ch, char* key, size_t size) {
    snprintf(key, size, "fan%u", static_cast<unsigned>(ch + 1));
}
void pumpKey(uint8_t ch, char (&key)[8]) {
    snprintf(key, sizeof(key), "pump%u", static_cast<unsigned>(ch + 1));
}
uint8_t clampPercent(int32_t value) {
    return static_cast<uint8_t>(value < 0 ? 0 : value > 100 ? 100 : value);
}
}

CoolingController::CoolingController(FanController& fans, Stream& events, CoolingAssistSettings* assist, PidGainsSettings* gains)
    : assist_(assist), pidGains_(gains), fans_(fans), events_(events) {}
const PidGainsSettings::Gains& CoolingController::pidGains(uint8_t ch) const {
    static const PidGainsSettings::Gains fixedDefaults = PidGainsSettings::defaults();
    return pidGains_ && ch < board::kChannelCount ? pidGains_->get(ch) : fixedDefaults;
}
bool CoolingController::setPidGains(uint8_t ch, const PidGainsSettings::Gains& gains) {
    // Passive fitting can be done on PC; actual coefficients are applied only
    // to a calibrated, physically validated, safely running TACH-controlled fan.
    if (benchmarkOwnsCooling() || !pidGains_ || ch >= board::kChannelCount || hasPumpRole(ch) || !hasCalibration(ch) ||
        !fans_.canControl(ch, 50) || !fans_.tachReliable(ch) ||
        !freshPair(ch, millis()) || overTemperature(ch) ||
        faultLatched_[ch] || activeCalibration_ >= 0 ||
        !PidGainsSettings::valid(gains)) return false;
    if (!pidGains_->set(ch, gains)) return false;
    integral_[ch] = 0;
    lastError_[ch] = 0;
    lastPidMs_[ch] = millis();
    return true;
}
bool CoolingController::configureAssist(const CoolingAssistSettings::Config& config) {
    return !benchmarkOwnsCooling() && assist_ && assist_->set(config);
}
const CoolingAssistSettings::Config& CoolingController::assistConfig() const {
    static const CoolingAssistSettings::Config disabled = CoolingAssistSettings::defaults();
    return assist_ ? assist_->get() : disabled;
}
void CoolingController::setPowerTelemetry(uint16_t cpuW, uint16_t gpuW, uint32_t nowMs) {
    cpuPowerW_ = cpuW;
    gpuPowerW_ = gpuW;
    lastPowerMs_ = nowMs;
    gotPower_ = true;
}

uint32_t CoolingController::checksum(const void* ptr, size_t count) {
    const uint8_t* bytes = static_cast<const uint8_t*>(ptr);
    uint32_t hash = 2166136261UL;
    for (size_t i = 0; i < count; ++i) {
        hash ^= bytes[i];
        hash *= 16777619UL;
    }
    return hash;
}
uint32_t CoolingController::calculateChecksum(const StoredFan& fan) {
    return checksum(&fan, offsetof(StoredFan, checksum));
}

void CoolingController::makeDefault(StoredFan& fan) {
    memset(&fan, 0, sizeof(fan));
    fan.magic = kMagic;
    fan.version = kVersion;
    const CurvePoint defaults[kCurvePoints] = {
        {25, 25}, {35, 35}, {50, 55}, {65, 80}, {80, 100}
    };
    memcpy(fan.curve, defaults, sizeof(defaults));
    memcpy(fan.secondCurve, defaults, sizeof(defaults));
    fan.minStart = 30;
    fan.minRun = 20;
    fan.ppr = board::kTachPulsesPerRevolution;
    fan.criticalC = 85;
    fan.stallRpm = 120;
    fan.fanType = board::kDefaultFanType; // new profiles default to 3-pin

    fan.checksum = calculateChecksum(fan);
}

bool CoolingController::readFan(uint8_t ch, StoredFan& fan) {
    char key[8];
    fanKey(ch, key, sizeof(key));
    const size_t size = storage_.getBytesLength(key);
    if (size == sizeof(StoredFan)) {
        if (storage_.getBytes(key, &fan, sizeof(fan)) != sizeof(fan)) return false;
        if (fan.magic != kMagic || (fan.version != 3 && fan.version != kVersion) ||
            fan.checksum != calculateChecksum(fan) || !validCurve(fan.curve) ||
            !validCurve(fan.secondCurve) || fan.calibrated > 1 ||
            fan.ppr < 1 || fan.ppr > 12 || fan.criticalC < 40 || fan.criticalC > 120 ||
            fan.minStart > 100 || fan.minRun > 100 || fan.stallRpm > 3000 ||
            fan.pidEnabled > 1 || fan.dualEnabled > 1 ||
            (fan.fanType != 0 && fan.fanType != 2 && fan.fanType != 3 && fan.fanType != 4))
            return false;
        if (fan.version == kVersion) {
            const bool supported = fan.fanType == 2 || fan.fanType == 3;
            persisted_[ch] = supported;
            return supported;
        }
        // v3 -> v4: physical drive topology changed; old PWM-to-RPM samples
        // cannot be reused even if the stored connector type was 3-pin.
        const uint8_t target = fan.fanType == 2 ? 2 : 3;
        fan.fanType = target;
    } else if (size == sizeof(StoredFanV2)) {
        StoredFanV2 old = {};
        if (storage_.getBytes(key, &old, sizeof(old)) != sizeof(old) ||
            old.magic != kMagic || old.version != 2 ||
            old.checksum != checksum(&old, offsetof(StoredFanV2, checksum)) ||
            !validCurve(old.curve) || !validCurve(old.secondCurve) ||
            old.calibrated > 1 || old.ppr < 1 || old.ppr > 12) return false;
        makeDefault(fan);
        memcpy(fan.curve, old.curve, sizeof(fan.curve));
        memcpy(fan.secondCurve, old.secondCurve, sizeof(fan.secondCurve));
        fan.ppr = old.ppr;
        fan.criticalC = old.criticalC >= 40 && old.criticalC <= 120 ? old.criticalC : 85;
        fan.stallRpm = old.stallRpm <= 3000 ? old.stallRpm : 120;
        fan.dualEnabled = old.dualEnabled <= 1 ? old.dualEnabled : 0;
    } else if (size == sizeof(LegacyFan)) {
        LegacyFan old = {};
        if (storage_.getBytes(key, &old, sizeof(old)) != sizeof(old) ||
            old.magic != kMagic || old.version != 1 || old.calibrated > 1 ||
            old.checksum != checksum(&old, offsetof(LegacyFan, checksum)) ||
            !validCurve(old.curve)) return false;
        makeDefault(fan);
        memcpy(fan.curve, old.curve, sizeof(old.curve));
    } else {
        return false;
    }
    fan.calibrated = 0;
    fan.pidEnabled = 0;
    fan.minStart = 30;
    fan.minRun = 20;
    memset(fan.rpm, 0, sizeof(fan.rpm));
    // Durable migration; never activate an obsolete calibrated profile on a
    // new power stage if storage fails. In-memory state remains safe.
    if (!writeFan(ch, fan)) return false;
    return true;
}

bool CoolingController::writeFan(uint8_t ch, StoredFan& value) {
    if (benchmarkOwnsCooling() || ch >= board::kChannelCount) return false;
    value.magic = kMagic;
    value.version = kVersion;
    value.checksum = calculateChecksum(value);
    if (persisted_[ch] && memcmp(&value, &saved_[ch], sizeof(value)) == 0)
        return true; // unchanged NVS image; no flash write
    char key[8];
    fanKey(ch, key, sizeof(key));
    if (storage_.putBytes(key, &value, sizeof(value)) != sizeof(value)) return false;
    saved_[ch] = value;
    persisted_[ch] = true;
    return true;
}

bool CoolingController::begin() {
    abortBenchmarkLease();
    initialized_ = false;
    masterFansEnabled_=true;
    masterFansStopped_=false;
    pcStandby_=pcStandbyTrustedOff_=false;pcStandbyLocalMask_=0;
    // A new power stage must not inherit a previous board's RPM calibration,
    // duty floors or saved switching frequency, even if its GPIOs match.
    if (!storage_.begin(board::kLc25 ? "cooling-lc25-v1" : "cooling-v1", false)) return false;
    // A separate versioned record avoids changing the existing fan NVS ABI.
    // Corrupt records fail closed to 100%. Only an absent v2 record can use
    // the legacy common reserve; the first successful change persists v2.
    memset(fallbackPwm_, 100, sizeof(fallbackPwm_));
    uint8_t reserve[1 + 2 * board::kChannelCount] = {};
    const size_t reserveLength = storage_.getBytesLength("fallback-v2");
    if (reserveLength == sizeof(reserve) &&
        storage_.getBytes("fallback-v2", reserve, sizeof(reserve)) == sizeof(reserve) &&
        reserve[0] == 2) {
        bool valid = true;
        for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
            const uint8_t value = reserve[1 + ch];
            if (value > 100 ||
                reserve[1 + board::kChannelCount + ch] != static_cast<uint8_t>(value ^ 0xffU))
                valid = false;
        }
        if (valid) memcpy(fallbackPwm_, reserve + 1, sizeof(fallbackPwm_));
    } else if (!reserveLength) {
        uint8_t legacy[3] = {};
        if (storage_.getBytesLength("fallback-v1") == sizeof(legacy) &&
            storage_.getBytes("fallback-v1", legacy, sizeof(legacy)) == sizeof(legacy) &&
            legacy[0] == 1 && legacy[1] >= 70 && legacy[1] <= 100 &&
            legacy[2] == static_cast<uint8_t>(legacy[1] ^ 0xffU))
            memset(fallbackPwm_, legacy[1], sizeof(fallbackPwm_));
    }
    StoredPwmFrequency pwm = {};
    pwmRecordValid_ = storage_.getBytesLength("pwm-hz") == sizeof(pwm) &&
        storage_.getBytes("pwm-hz", &pwm, sizeof(pwm)) == sizeof(pwm) &&
        pwm.magic == kPwmMagic && pwm.version == 1 &&
        FanController::pwmFrequencySupported(pwm.hz) &&
        pwm.checksum == checksum(&pwm, offsetof(StoredPwmFrequency, checksum));
    savedPwmFrequencyHz_ = pwmRecordValid_ ? pwm.hz : board::kFanPwmFrequencyHz;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        // Independent manual floors do not alter the deployed calibration ABI.
        pwmFloors_[ch] = fanpwm::Floors();
        floorStartUntilMs_[ch] = 0;
        char floorKey[12];snprintf(floorKey,sizeof(floorKey),"pwmflr%u",static_cast<unsigned>(ch+1));
        uint8_t floorRecord[5] = {};
        if (storage_.getBytesLength(floorKey) == sizeof(floorRecord) &&
            storage_.getBytes(floorKey,floorRecord,sizeof(floorRecord)) == sizeof(floorRecord))
            fanpwm::decode(floorRecord,pwmFloors_[ch]);
        if (!readFan(ch, saved_[ch])) makeDefault(saved_[ch]);
        if (!pinmap::fanEnabled(ch)) {
            fanMode_[ch] = Mode::Auto;
            continue; // No FAN2 PWM/TACH access on Octal-PSRAM N16R8.
        }
        fans_.setPulsesPerRevolution(ch, saved_[ch].ppr);
        // Physical jumper selection cannot be changed by software. Persisted
        // type represents the user's confirmed PCB wiring only.
        if (!fans_.setType(ch, static_cast<FanController::Type>(saved_[ch].fanType)))
            fans_.setType(ch, FanController::Type::ThreePin);
        fanMode_[ch] = Mode::Auto;
        fans_.setPercent(ch, 100); // Safe until real PC temperature telemetry arrives.
        spinupUntilMs_[ch] = millis() + 4000U;
    }
    if (!pwmRecordValid_) {
        // Legacy v4 calibration has no frequency identity. A missing/corrupt
        // record must not pair it with a different build's default frequency.
        // Clear it durably before establishing the first valid frequency record.
        for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
            if (!invalidateFrequencyCalibration(ch)) return false;
        if (!writePwmFrequency(savedPwmFrequencyHz_)) return false;
    }
    if (!fans_.setPwmFrequency(savedPwmFrequencyHz_)) return false;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) loadPump(ch);
    FaultStore savedHistory = {};
    if (storage_.getBytesLength("faults") == sizeof(savedHistory) &&
        storage_.getBytes("faults", &savedHistory, sizeof(savedHistory)) == sizeof(savedHistory) &&
        savedHistory.magic == kFaultMagic && savedHistory.size <= kFaultCapacity &&
        savedHistory.checksum == checksum(&savedHistory, offsetof(FaultStore, checksum))) {
        faultCount_ = savedHistory.size;
        memcpy(faultHistory_, savedHistory.entries, sizeof(faultHistory_));
    }
    // Separate per-channel CRC record; old NVS layouts remain unchanged.
    for(uint8_t ch=0;ch<board::kChannelCount;++ch) {
        struct Record {resonance::Bands bands;uint32_t crc;};
        Record record={};
        char key[9];snprintf(key,sizeof(key),"reson%u",ch+1);
        resonance_[ch]={};
        if(storage_.getBytesLength(key)==sizeof(record)&&
           storage_.getBytes(key,&record,sizeof(record))==sizeof(record)&&
           record.crc==checksum(&record.bands,sizeof(record.bands))&&resonance::valid(record.bands))
            resonance_[ch]=record.bands;
    }
    lastControlMs_ = millis();
    initialized_ = true;
    return true;
}

bool CoolingController::invalidateFrequencyCalibration(uint8_t ch) {
    StoredFan value = saved_[ch];
    value.calibrated = 0;
    value.pidEnabled = 0;
    value.minStart = 30;
    value.minRun = 20;
    memset(value.rpm, 0, sizeof(value.rpm));
    // Defaults need no new fan record. Preserve the deployed v4 layout and
    // every curve, connector/PPR setting, temperature and stall threshold.
    if (memcmp(&value, &saved_[ch], sizeof(value)) != 0 && !writeFan(ch, value))
        return false;
    integral_[ch] = 0;
    lastError_[ch] = 0;
    lastPidMs_[ch] = 0;
    desiredRpm_[ch] = 0;
    if (fanMode_[ch] == Mode::FixedRpm) {
        fanMode_[ch] = Mode::Auto;
        fixedRpm_[ch] = 0;
        if (pinmap::fanEnabled(ch)) fans_.setPercent(ch, 100);
    }
    return true;
}

bool CoolingController::writePwmFrequency(uint32_t hz) {
    if (pwmRecordValid_ && savedPwmFrequencyHz_ == hz) return true;
    StoredPwmFrequency value = {};
    value.magic = kPwmMagic;
    value.version = 1;
    value.hz = hz;
    value.checksum = checksum(&value, offsetof(StoredPwmFrequency, checksum));
    if (storage_.putBytes("pwm-hz", &value, sizeof(value)) != sizeof(value)) return false;
    savedPwmFrequencyHz_ = hz;
    pwmRecordValid_ = true;
    return true;
}

void CoolingController::enforceFrequencyChangeSafety() {
    const uint32_t now = millis();
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        if (!pinmap::fanEnabled(ch)) continue;
        const bool spinup = spinupUntilMs_[ch] &&
            static_cast<int32_t>(spinupUntilMs_[ch] - now) > 0;
        if (!freshPair(ch, now) || overTemperature(ch) || faultLatched_[ch] || spinup)
            fans_.setPercent(ch, 100);
    }
}

bool CoolingController::setPwmFrequency(uint32_t hz) {
    if (benchmarkOwnsCooling() || !initialized_ || calibrationActive() || !FanController::pwmFrequencySupported(hz))
        return false;
    if (pwmRecordValid_ && savedPwmFrequencyHz_ == hz && fans_.pwmFrequency() == hz)
        return true;
    // Pump duty is commissioned at a specific waveform, not LEDC capability.
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        if (hasPumpRole(ch)) return false;
    // Ordering is intentional: a reset or a partial NVS failure may discard
    // calibration, but can never revive old RPM samples at the new frequency.
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        if (!invalidateFrequencyCalibration(ch)) return false;
    enforceFrequencyChangeSafety();
    if (!fans_.setPwmFrequency(hz)) return false;
    if (writePwmFrequency(hz)) return true;
    // The old record remains authoritative after a failed NVS commit. If its
    // hardware restore fails, latch full output until a successful retry.
    enforceFrequencyChangeSafety();
    if (!fans_.setPwmFrequency(savedPwmFrequencyHz_)) fans_.latchPwmFault();
    return false;
}

bool CoolingController::validCurve(const CurvePoint* points) {
    if (!points) return false;
    for (uint8_t i = 0; i < kCurvePoints; ++i) {
        if (points[i].tempC > 125 || points[i].pwm > 100) return false;
        if (i && (points[i].tempC <= points[i-1].tempC ||
                  points[i].pwm < points[i-1].pwm)) return false;
    }
    return true;
}

uint8_t CoolingController::interpolate(const CurvePoint* points, uint16_t tempDeciC) {
    if (tempDeciC <= static_cast<uint16_t>(points[0].tempC) * 10U) return points[0].pwm;
    for (uint8_t i = 1; i < kCurvePoints; ++i) {
        const uint16_t rightTemp = static_cast<uint16_t>(points[i].tempC) * 10U;
        if (tempDeciC > rightTemp) continue;
        const uint16_t leftTemp = static_cast<uint16_t>(points[i-1].tempC) * 10U;
        const uint16_t deltaTemp = rightTemp - leftTemp;
        const uint16_t deltaPwm = points[i].pwm - points[i-1].pwm;
        return static_cast<uint8_t>(points[i-1].pwm +
            (static_cast<uint32_t>(tempDeciC - leftTemp) * deltaPwm + deltaTemp / 2U) / deltaTemp);
    }
    return points[kCurvePoints-1].pwm;
}

bool CoolingController::setCurve(uint8_t ch, const CurvePoint* points, bool secondary) {
    if (ch >= board::kChannelCount || !validCurve(points)) return false;
    StoredFan value = saved_[ch];
    memcpy(secondary ? value.secondCurve : value.curve, points, sizeof(value.curve));
    return writeFan(ch, value);
}
const CoolingController::CurvePoint* CoolingController::curve(uint8_t ch, bool secondary) const {
    if (ch >= board::kChannelCount) return nullptr;
    return secondary ? saved_[ch].secondCurve : saved_[ch].curve;
}

bool CoolingController::setOfflineCurves(
    const CurvePoint (&curves)[board::kChannelCount][kCurvePoints]) {
    if (benchmarkOwnsCooling() || activeCalibration_ >= 0) return false;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        if (!validCurve(curves[ch])) return false;
    memcpy(offlineCurves_, curves, sizeof(offlineCurves_));
    offlineEnabled_ = true;
    return true;
}

bool CoolingController::clearOfflineCurves() {
    if (benchmarkOwnsCooling()) return false;
    offlineEnabled_ = false;
    return true;
}

CoolingController::BenchmarkEligibility CoolingController::benchmarkEligibility(uint8_t ch, uint32_t nowMs) const {
    using Result = BenchmarkEligibility;
    if (!initialized_ || !pinmap::fanEnabled(ch)) return Result::Unavailable;
    if (!fans_.canControl(ch, 50)) return Result::PwmUnavailable;
    if (mode(ch) != Mode::Auto) return Result::NotAuto;
    if (calibrationActive() || runtimeProfileActive(nowMs) || runtimeTransaction_) return Result::Busy;
    if (!fanOutputRequestedEnabled() || masterFansStopped_) return Result::Power;
    if (faulted(ch)) return Result::Fault;
    // The routed console cannot vouch for physical USB telemetry. This
    // foundation only accepts a local probe and does not bypass dual-sensor,
    // assist, PID or resonance policies that would change the requested duty.
    if (dualSensor(ch) || closedLoop(ch) || assistConfig().enabled ||
        resonance_[ch].low1 || resonance_[ch].low2) return Result::ControlPolicy;
    if (!freshPair(ch, nowMs) || (primarySource_[ch] != TemperatureSource::Local &&
                                 primarySource_[ch] != TemperatureSource::Ntc) ||
        nowMs - lastProbeSampleMs_[ch] >= kBenchmarkProbeMaxAgeMs ||
        lastTemp_[ch] + 100U >= saved_[ch].criticalC * 10U) return Result::Temperature;
    if (spinupActive(ch, nowMs)) return Result::Spinup;
    if (stallSinceMs_[ch] || !fans_.tachFresh(ch, nowMs) ||
        fans_.getRpm(ch) < saved_[ch].stallRpm) return Result::Tach;
    return Result::Ready;
}

bool CoolingController::validBenchmarkDuty(uint8_t mask, const BenchmarkDuty& duty, uint32_t nowMs) const {
    if (!mask || (mask & ~pinmap::fanMask())) return false;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        if (pinmap::fanEnabled(ch) && (overTemperature(ch) || faulted(ch) ||
            pumpState(ch) == PumpState::ConfigFault || (hasTemperature(ch) && !freshPair(ch, nowMs)))) return false;
        if (!(mask & (1U << ch))) {
            if (duty[ch]) return false;
            continue;
        }
        if (benchmarkEligibility(ch, nowMs) != BenchmarkEligibility::Ready ||
            duty[ch] < saved_[ch].minStart || duty[ch] < effectivePwmFloors(ch).start ||
            !duty[ch] || !fans_.canControl(ch, duty[ch])) return false;
    }
    return true;
}

uint32_t CoolingController::startBenchmarkLease(uint32_t owner, uint8_t mask, const BenchmarkDuty& duty, uint32_t nowMs) {
    if (!kBenchmarkLeaseTestEnabled || !owner) return 0;
    checkBenchmarkLease(nowMs);
    if (benchmarkOwnsCooling() || lastBenchmarkId_ == UINT32_MAX || !validBenchmarkDuty(mask, duty, nowMs)) return 0;
    benchmark_.owner = owner;
    benchmark_.id = ++lastBenchmarkId_;
    benchmark_.startedMs = nowMs;
    benchmark_.mask = mask;
    benchmark_.duty = duty;
    return benchmark_.id;
}

bool CoolingController::benchmarkOwnerMatches(uint32_t owner, uint32_t id) const {
    return benchmarkOwnsCooling() && owner == benchmark_.owner && id == benchmark_.id;
}

void CoolingController::checkBenchmarkLease(uint32_t nowMs) {
    if (benchmarkOwnsCooling() && (nowMs - benchmark_.startedMs >= kBenchmarkLeaseMs ||
        !validBenchmarkDuty(benchmark_.mask, benchmark_.duty, nowMs))) abortBenchmarkLease();
}

bool CoolingController::setBenchmarkDuty(uint32_t owner, uint32_t id, const BenchmarkDuty& duty, uint32_t nowMs) {
    checkBenchmarkLease(nowMs);
    if (!benchmarkOwnerMatches(owner, id) || !validBenchmarkDuty(benchmark_.mask, duty, nowMs)) return false;
    benchmark_.duty = duty;
    return true;
}

CoolingController::BenchmarkReadback CoolingController::benchmarkReadback(uint32_t owner, uint32_t id) {
    checkBenchmarkLease(millis());
    BenchmarkReadback state;
    if (!benchmarkOwnerMatches(owner, id)) return state;
    state.id = id;
    state.mask = benchmark_.mask;
    state.requested = benchmark_.duty;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        if (state.mask & (1U << ch)) state.applied[ch] = appliedPwm(ch);
    return state;
}

bool CoolingController::cancelBenchmarkLease(uint32_t owner, uint32_t id) {
    if (!benchmarkOwnerMatches(owner, id)) return false;
    abortBenchmarkLease();
    return true;
}

void CoolingController::benchmarkOwnerDisconnected(uint32_t owner) {
    if (benchmarkOwnsCooling() && owner == benchmark_.owner) abortBenchmarkLease();
}

void CoolingController::abortBenchmarkLease() {
    if (!benchmarkOwnsCooling()) return;
    const uint8_t mask = benchmark_.mask;
    benchmark_ = {};
    // Do not replay stale physical duty. Restore the still-selected Auto
    // policy from a safe full-drive handoff, without touching any saved mode.
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        if (!(mask & (1U << ch))) continue;
        fans_.setPercent(ch, 100);
    }
}

bool CoolingController::runtimeBegin(uint32_t nowMs) {
    if (benchmarkOwnsCooling() || activeCalibration_ >= 0 || runtimeTransaction_) return false;
    runtimeTransaction_ = true;
    runtimeTransactionMs_ = nowMs;
    runtimeStageMask_ = 0;
    return true;
}
bool CoolingController::runtimeStage(uint8_t ch, const CurvePoint* points, uint32_t nowMs) {
    if (!runtimeTransaction_ || nowMs - runtimeTransactionMs_ > 10000U ||
        ch >= board::kChannelCount || !validCurve(points)) return false;
    memcpy(runtimeStaging_[ch], points, sizeof(runtimeStaging_[ch]));
    runtimeStageMask_ |= static_cast<uint8_t>(1U << ch);
    return true;
}
bool CoolingController::runtimeCommit(uint32_t nowMs) {
    if (!runtimeTransaction_ || nowMs - runtimeTransactionMs_ > 10000U ||
        runtimeStageMask_ != 0xFFU || activeCalibration_ >= 0) return false;
    memcpy(runtimeCurves_, runtimeStaging_, sizeof(runtimeCurves_));
    runtimeTransaction_ = false;
    runtimeStageMask_ = 0;
    runtimeRefreshMs_ = nowMs;
    runtimeEnabled_ = true;
    return true;
}
bool CoolingController::runtimeProfileActive(uint32_t nowMs) const {
    return runtimeEnabled_ && nowMs - runtimeRefreshMs_ <= 20000U;
}
bool CoolingController::runtimeKeepalive(uint32_t nowMs) {
    if (!runtimeProfileActive(nowMs)) return false;
    runtimeRefreshMs_ = nowMs;
    return true;
}
bool CoolingController::runtimeClear() {
    if (benchmarkOwnsCooling()) return false;
    runtimeEnabled_ = false;
    runtimeTransaction_ = false;
    runtimeStageMask_ = 0;
    return true;
}
bool CoolingController::setFanType(uint8_t ch, FanController::Type type) {
    if (benchmarkOwnsCooling() || ch >= board::kChannelCount || activeCalibration_ == ch || hasPumpRole(ch)) return false;
    if (type != FanController::Type::TwoPin && type != FanController::Type::ThreePin) return false;
    const auto oldType = fans_.configuredType(ch);
    if (!fans_.setType(ch, type)) return false;
    StoredFan candidate = saved_[ch];
    if (candidate.fanType != static_cast<uint8_t>(type)) {
        // Calibrations are motor/driver specific, never reuse across fan types.
        candidate.calibrated = 0;
        candidate.pidEnabled = 0;
        candidate.minStart = 30;
        candidate.minRun = 20;
        memset(candidate.rpm, 0, sizeof(candidate.rpm));
    }
    candidate.fanType = static_cast<uint8_t>(type);
    if (!writeFan(ch, candidate)) {
        fans_.setType(ch, oldType);
        return false;
    }
    fanMode_[ch] = Mode::Auto;
    fixedRpm_[ch] = 0;
    integral_[ch] = 0;
    restartAttempts_[ch] = 0;
    return true;
}
FanController::Type CoolingController::fanType(uint8_t ch) const {
    return fans_.configuredType(ch);
}
FanController::Type CoolingController::detectedFanType(uint8_t ch) const {
    return fans_.detectedType(ch);
}

bool CoolingController::canSetManual(uint8_t ch, uint8_t pwm) const {
    return !benchmarkOwnsCooling() && ch < board::kChannelCount && pwm <= 100 && activeCalibration_ != ch &&
           !hasPumpRole(ch) && fans_.canControl(ch, pwm);
}

fanpwm::Floors CoolingController::pwmFloorSettings(uint8_t ch) const {
    return ch < board::kChannelCount ? pwmFloors_[ch] : fanpwm::Floors();
}
fanpwm::Floors CoolingController::effectivePwmFloors(uint8_t ch) const {
    if (ch >= board::kChannelCount) return fanpwm::Floors(0,0);
    return fanpwm::resolve(pwmFloors_[ch],saved_[ch].calibrated && fans_.hasRpmFeedback(ch),
                           saved_[ch].minStart,saved_[ch].minRun);
}
bool CoolingController::setPwmFloors(uint8_t ch, const fanpwm::Floors& floors) {
    if (benchmarkOwnsCooling() || !initialized_ || calibrationActive() || !pinmap::fanEnabled(ch) || !fanpwm::valid(floors)) return false;
    if (pwmFloors_[ch].start == floors.start && pwmFloors_[ch].run == floors.run) return true;
    char key[12];snprintf(key,sizeof(key),"pwmflr%u",static_cast<unsigned>(ch+1));
    uint8_t record[5];fanpwm::encode(floors,record);
    if (storage_.putBytes(key,record,sizeof(record)) != sizeof(record)) return false;
    pwmFloors_[ch]=floors;
    floorStartUntilMs_[ch]=0;
    return true;
}

uint8_t CoolingController::fallbackPwm(uint8_t ch) const {
    return initialized_ && ch < board::kChannelCount ? fallbackPwm_[ch] : 100;
}

uint8_t CoolingController::fallbackPwm() const {
    const uint8_t common = fallbackPwm(0);
    for (uint8_t ch = 1; ch < board::kChannelCount; ++ch)
        if (fallbackPwm(ch) != common) return 100;
    return common;
}

bool CoolingController::writeFallbackPwm(const uint8_t* values) {
    if (benchmarkOwnsCooling()) return false;
    if (memcmp(values, fallbackPwm_, sizeof(fallbackPwm_)) == 0) return true;
    uint8_t record[1 + 2 * board::kChannelCount] = {};
    record[0] = 2;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        record[1 + ch] = values[ch];
        record[1 + board::kChannelCount + ch] = static_cast<uint8_t>(values[ch] ^ 0xffU);
    }
    if (storage_.putBytes("fallback-v2", record, sizeof(record)) != sizeof(record)) return false;
    memcpy(fallbackPwm_, values, sizeof(fallbackPwm_));
    return true;
}

bool CoolingController::setFallbackPwm(uint8_t ch, uint8_t pwm) {
    if (!initialized_ || calibrationActive() || !pinmap::fanEnabled(ch) || pwm > 100)
        return false;
    // Preferences may be stored even on an interlocked board. Actual power
    // continues to pass through the existing thermal and hardware guards.
    uint8_t values[board::kChannelCount];
    memcpy(values, fallbackPwm_, sizeof(values));
    values[ch] = pwm;
    return writeFallbackPwm(values);
}

bool CoolingController::setFallbackPwm(uint8_t pwm) {
    // Keep the legacy wire command's historical validation for old clients.
    if (!initialized_ || calibrationActive() || pwm < 70 || pwm > 100) return false;
    if (pwm < 100 && !fans_.dcHardwareAvailable()) return false;
    uint8_t values[board::kChannelCount];
    memset(values, pwm, sizeof(values));
    return writeFallbackPwm(values);
}

uint8_t CoolingController::sensorFallbackDuty(uint8_t ch, uint32_t nowMs) const {
    // A brief, explicitly configured reserve is allowed only after actual
    // valid cool readings. No stale sample is considered a fresh reading.
    // Never reduce the already applied cooling, and never relax startup,
    // overheat, stall or hardware interlock conditions.
    if (fallbackPwm_[ch] == 100 || !fans_.dcHardwareAvailable() || faultLatched_[ch] ||
        (spinupUntilMs_[ch] && static_cast<int32_t>(spinupUntilMs_[ch] - nowMs) > 0) ||
        !gotTemp_[ch] || nowMs - lastTempMs_[ch] > kFallbackMaxAgeMs ||
        static_cast<uint32_t>(lastTemp_[ch]) + 100U >= saved_[ch].criticalC * 10U ||
        (saved_[ch].dualEnabled && (!gotTemp2_[ch] ||
         nowMs - lastTemp2Ms_[ch] > kFallbackMaxAgeMs ||
         static_cast<uint32_t>(lastTemp2_[ch]) + 100U >= saved_[ch].criticalC * 10U)))
        return 100;
    uint8_t duty = fallbackPwm_[ch];
    if (fans_.getPercent(ch) > duty) duty = fans_.getPercent(ch);
    if (saved_[ch].minStart > duty) duty = saved_[ch].minStart;
    const auto floors=effectivePwmFloors(ch);
    if (floors.start > duty) duty=floors.start;
    return duty;
}

resonance::Bands CoolingController::resonanceBands(uint8_t ch) const {
    return ch<board::kChannelCount?resonance_[ch]:resonance::Bands{};
}
bool CoolingController::resonanceReady(uint8_t ch) const {
    return ch<board::kChannelCount&&pinmap::fanEnabled(ch)&&saved_[ch].calibrated&&
        fans_.hasRpmFeedback(ch)&&fans_.tachReliable(ch)&&fans_.dcHardwareAvailable()&&
        activeCalibration_!=ch;
}
bool CoolingController::setResonance(uint8_t ch,const resonance::Bands& bands) {
    if(benchmarkOwnsCooling()||!initialized_||!pinmap::fanEnabled(ch)||activeCalibration_==ch||!resonance::valid(bands))return false;
    if((bands.low1||bands.low2)&&!fans_.hasRpmFeedback(ch))return false;
    if(!memcmp(&resonance_[ch],&bands,sizeof(bands)))return true;
    struct Record {resonance::Bands bands;uint32_t crc;};
    Record record={};record.bands=bands;record.crc=checksum(&record.bands,sizeof(record.bands));
    char key[9];snprintf(key,sizeof(key),"reson%u",ch+1);
    if(storage_.putBytes(key,&record,sizeof(record))!=sizeof(record))return false;
    resonance_[ch]=bands;integral_[ch]=0;lastError_[ch]=0;
    return true;
}
bool CoolingController::masterStopSafe(uint32_t nowMs) const {
    if(!initialized_||calibrationActive()||!pinmap::fanMask()||!fans_.dcHardwareAvailable())return false;
    for(uint8_t ch=0;ch<board::kChannelCount;++ch) {
        if(!pinmap::fanEnabled(ch))continue;
        if(!fans_.canControl(ch,0)||faultLatched_[ch]||pumpState(ch)==PumpState::ConfigFault||
           overTemperature(ch)||spinupActive(ch,nowMs))
            return false;
        // Stop below 40 C, restart at 45 C, or earlier for a lower
        // configured critical threshold. Use raw (not smoothed) sensors.
        const uint16_t critical=static_cast<uint16_t>(saved_[ch].criticalC)*10U;
        const uint16_t margin=masterFansStopped_?100U:150U;
        if(critical<=margin)return false;
        const uint16_t ceiling=masterFansStopped_?450U:400U;
        const uint16_t limit=critical-margin<ceiling?critical-margin:ceiling;
        const auto safe=[&](bool secondary) {
            const auto source=secondary?secondarySource_[ch]:primarySource_[ch];
            const uint16_t temp=secondary?lastTemp2_[ch]:lastTemp_[ch];
            if(temperatureFresh(ch,nowMs,secondary))return temp<limit;
            // Physical PLED OFF, after cooldown, is the ONLY exception to
            // missing PC-source telemetry. Never waive a local/remote sensor
            // failure, a known critical reading or a configured local probe.
            if(!pcStandby_||!pcStandbyTrustedOff_)return false;
            if(!secondary&&(pcStandbyLocalMask_&(1U<<ch)))return false;
            if(source!=TemperatureSource::Usb&&source!=TemperatureSource::None)return false;
            return !hasTemperature(ch,secondary)||temp<critical;
        };
        if(!safe(false)||(saved_[ch].dualEnabled&&!safe(true)))return false;
    }
    return true;
}
void CoolingController::applyGlobalFanOutput(uint8_t ch) {
    fans_.setPercent(ch, masterFansStopped_ ? 0 : 100);
    if (masterFansStopped_ && hasPumpRole(ch)) pumpStates_[ch] = PumpState::Paused;
}
void CoolingController::setPcStandby(bool paused,bool trustedOff,uint8_t localMask,uint32_t nowMs) {
    trustedOff=paused&&trustedOff;
    if(pcStandby_==paused&&pcStandbyTrustedOff_==trustedOff&&pcStandbyLocalMask_==localMask)return;
    abortBenchmarkLease();
    const bool waking=pcStandby_&&!paused;
    pcStandby_=paused;pcStandbyTrustedOff_=trustedOff;pcStandbyLocalMask_=localMask;
    if(!initialized_)return;
    if(paused&&calibrationActive())cancelCalibration();
    if(fanOutputRequestedEnabled()) {
        masterFansStopped_=false;
        // On wake do not leave a stopped fan waiting on fresh host telemetry.
        if(waking)for(uint8_t ch=0;ch<board::kChannelCount;++ch)
            if(pinmap::fanEnabled(ch)) {
                fans_.setPercent(ch,100);
                integral_[ch]=0;lastError_[ch]=0;stallSinceMs_[ch]=0;
            }
        return;
    }
    masterFansStopped_=masterStopSafe(nowMs);
    for(uint8_t ch=0;ch<board::kChannelCount;++ch)if(pinmap::fanEnabled(ch)&&activeCalibration_!=ch) {
        applyGlobalFanOutput(ch);
        integral_[ch]=0;lastError_[ch]=0;
        if(masterFansStopped_){desiredRpm_[ch]=0;stallSinceMs_[ch]=0;}
    }
}
bool CoolingController::setMasterFansEnabled(bool enabled,uint32_t nowMs) {
    if(!initialized_||!pinmap::fanMask())return false;
    abortBenchmarkLease();
    if(enabled) {
        masterFansEnabled_=true;
        if(!pcStandby_)masterFansStopped_=false;
        return true; // normal mode/curve will resume on the next control tick
    }
    if(calibrationActive()||!fans_.dcHardwareAvailable())return false;
    for(uint8_t ch=0;ch<board::kChannelCount;++ch)
        if(pinmap::fanEnabled(ch)&&!fans_.canControl(ch,0))return false;
    masterFansEnabled_=false;
    masterFansStopped_=masterStopSafe(nowMs);
    for(uint8_t ch=0;ch<board::kChannelCount;++ch) {
        if(!pinmap::fanEnabled(ch))continue;
        applyGlobalFanOutput(ch);
        integral_[ch]=0;lastError_[ch]=0;
        if(masterFansStopped_){desiredRpm_[ch]=0;stallSinceMs_[ch]=0;}
    }
    return true;
}
bool CoolingController::setManual(uint8_t ch, uint8_t pwm) {
    if (!canSetManual(ch, pwm)) return false;
    const uint32_t nowMs = millis();
    // Apply the same safety conditions *before* writing the PWM output.
    // A manual Serial/MQTT command must not briefly undo a 100% failsafe
    // between the controller's 250-ms regulation ticks.
    const bool spinup = spinupUntilMs_[ch] &&
        static_cast<int32_t>(spinupUntilMs_[ch] - nowMs) > 0;
    const bool unsafe = overTemperature(ch) || faultLatched_[ch] || spinup;
    // Per-channel commands update the latent mode, not the master request.
    const uint8_t applied = !fanOutputRequestedEnabled() ? (masterStopSafe(nowMs)?0:100) :
        unsafe ? 100 : !freshPair(ch, nowMs) ? sensorFallbackDuty(ch, nowMs) : pwm;
    if (!fans_.setPercent(ch, applied)) return false;
    fanMode_[ch] = Mode::Manual;
    floorStartUntilMs_[ch] = 0;
    manualPwm_[ch] = pwm;
    integral_[ch] = 0;
    return true;
}
bool CoolingController::setFixedRpm(uint8_t ch, uint16_t rpm) {
    if (rpm > 20000 || !canSetFixedRpm(ch)) return false;
    fanMode_[ch] = Mode::FixedRpm;
    fixedRpm_[ch] = rpm;
    integral_[ch] = 0;
    return true;
}
bool CoolingController::canSetFixedRpm(uint8_t ch) const {
    return !benchmarkOwnsCooling() && ch < board::kChannelCount && activeCalibration_ != ch && !hasPumpRole(ch) &&
        saved_[ch].calibrated && fans_.tachReliable(ch) && fans_.canControl(ch, 50);
}
int CoolingController::manualDutyRequest(uint8_t ch) const {
    return pinmap::fanEnabled(ch) && mode(ch) == Mode::Manual ? manualPwm_[ch] : -1;
}
int CoolingController::fixedRpmRequest(uint8_t ch) const {
    return pinmap::fanEnabled(ch) && mode(ch) == Mode::FixedRpm ? fixedRpm_[ch] : -1;
}
bool CoolingController::spinupActive(uint8_t ch, uint32_t nowMs) const {
    if (hasPumpRole(ch)) return pumpState(ch) == PumpState::Starting;
    return ch < board::kChannelCount && spinupUntilMs_[ch] &&
        static_cast<int32_t>(spinupUntilMs_[ch] - nowMs) > 0;
}
bool CoolingController::canSetAuto(uint8_t ch) const {
    return !benchmarkOwnsCooling() && pinmap::fanEnabled(ch) && activeCalibration_ != ch && !hasPumpRole(ch);
}
bool CoolingController::setAuto(uint8_t ch) {
    if (!canSetAuto(ch)) return false;
    fanMode_[ch] = Mode::Auto;
    integral_[ch] = 0;
    if(!fanOutputRequestedEnabled())fans_.setPercent(ch,masterStopSafe(millis())?0:100);
    else if (!freshPair(ch, millis())) fans_.setPercent(ch,sensorFallbackDuty(ch,millis()));
    return true;
}
bool CoolingController::setManualMask(uint8_t mask, uint8_t pwm) {
    if (!mask || activeCalibration_ >= 0) return false;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        if ((mask & (1U << ch)) && !canSetManual(ch, pwm)) return false;
    // setManual rechecks temperature, faults and startup on each output.
    // After preflight, all selected calls are valid and cannot weaken safety.
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        if (mask & (1U << ch)) setManual(ch, pwm);
    return true;
}
bool CoolingController::setAutoMask(uint8_t mask) {
    if (!mask || activeCalibration_ >= 0 ||
        (mask & ~pinmap::fanMask())) return false;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        if ((mask & (1U << ch)) && !canSetAuto(ch)) return false;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        if (mask & (1U << ch)) setAuto(ch);
    return true;
}

CoolingController::PumpState CoolingController::pumpState(uint8_t ch) const {
    return ch < board::kChannelCount ? pumpStates_[ch] : PumpState::Off;
}
uint16_t CoolingController::pumpMinRpm(uint8_t ch) const {
    return ch < board::kChannelCount ? pumps_[ch].minRpm : 0;
}
uint8_t CoolingController::pumpRunPwm(uint8_t ch) const {
    return ch < board::kChannelCount ? pumps_[ch].runPwm : 0;
}
bool CoolingController::validPumpSettings(uint16_t minRpm, uint8_t runPwm) {
    return minRpm >= board::kMinValidRpm && minRpm <= board::kMaxValidRpm &&
        runPwm >= 1 && runPwm <= 100;
}
void CoolingController::loadPump(uint8_t ch) {
    pumps_[ch] = {};
    pumpStates_[ch] = PumpState::Off;
    char key[8]; pumpKey(ch, key);
    const size_t length = storage_.getBytesLength(key);
    if (!length) return;
    StoredPump record = {};
    if (length != sizeof(record) || storage_.getBytes(key, &record, sizeof(record)) != sizeof(record) ||
        record.version != 1 || record.checksum != checksum(&record, offsetof(StoredPump, checksum))) {
        pumpStates_[ch] = PumpState::ConfigFault;
        return; // A damaged record must not resurrect ordinary fan stop behavior.
    }
    if (!record.minRpm && !record.runPwm) return; // Explicitly deprovisioned.
    pumps_[ch] = record;
    if (!validPumpSettings(record.minRpm, record.runPwm) || !fans_.hasRpmFeedback(ch) ||
        record.ppr != saved_[ch].ppr || record.hz != fans_.pwmFrequency() ||
        record.pwmPin != pinmap::pwmPin(ch) || record.tachPin != pinmap::tachPin(ch)) {
        pumpStates_[ch] = PumpState::ConfigFault;
        return; // Do not enable a disabled GPIO or reuse qualification on another output.
    }
    startPump(ch, millis());
}
bool CoolingController::setPump(uint8_t ch, uint16_t minRpm, uint8_t runPwm) {
    if (benchmarkOwnsCooling() || !initialized_ || ch >= board::kChannelCount || calibrationActive() ||
        !fanOutputRequestedEnabled()) return false;
    const bool removing = !minRpm && !runPwm;
    if (removing && !hasPumpRole(ch)) return true;
    StoredPump record = {};
    record.version = 1;
    if (!removing) {
        if (!validPumpSettings(minRpm, runPwm) || !fans_.hasRpmFeedback(ch) ||
            !fans_.pwmFrequency() || !fans_.canControl(ch, runPwm) ||
            pumpState(ch) == PumpState::ConfigFault) return false;
        const auto& nextPins = pinmap::settings().saved();
        if (nextPins.pwm[ch] != pinmap::pwmPin(ch) || nextPins.tach[ch] != pinmap::tachPin(ch)) return false;
        if (hasPumpRole(ch) && minRpm == pumpMinRpm(ch) && runPwm == pumpRunPwm(ch)) return true;
        if (faultLatched_[ch]) return false;
        record.hz = fans_.pwmFrequency();
        record.minRpm = minRpm;
        record.runPwm = runPwm;
        record.ppr = saved_[ch].ppr;
        record.pwmPin = pinmap::pwmPin(ch);
        record.tachPin = pinmap::tachPin(ch);
    }
    record.checksum = checksum(&record, offsetof(StoredPump, checksum));
    char key[8]; pumpKey(ch, key);
    if (storage_.putBytes(key, &record, sizeof(record)) != sizeof(record)) return false;
    pumps_[ch] = record;
    fanMode_[ch] = Mode::Auto;
    desiredRpm_[ch] = 0;
    integral_[ch] = 0;
    stallSinceMs_[ch] = 0;
    restartAttempts_[ch] = 0;
    if (!removing) startPump(ch, millis());
    else {
        pumpStates_[ch] = PumpState::Off;
        if (pinmap::fanEnabled(ch)) {
            fans_.setPercent(ch, 100);
            spinupUntilMs_[ch] = millis() + kPumpStartupMs;
        }
    }
    return true;
}
void CoolingController::startPump(uint8_t ch, uint32_t nowMs) {
    fans_.setPercent(ch, 100);
    pumpStartedMs_[ch] = nowMs;
    pumpStates_[ch] = PumpState::Starting;
}
void CoolingController::updatePump(uint8_t ch, uint32_t nowMs, bool forceFull) {
    const auto state = pumpState(ch);
    if (state == PumpState::ConfigFault || state == PumpState::Fault) {
        fans_.setPercent(ch, 100);
        return;
    }
    if (state == PumpState::Paused) {
        startPump(ch, nowMs);
        return;
    }
    const bool starting = state == PumpState::Starting;
    if (starting && nowMs - pumpStartedMs_[ch] < kPumpStartupMs) return;
    const auto& pump = pumps_[ch];
    if (!fans_.tachFresh(ch, nowMs) || fans_.getRpm(ch) < pump.minRpm ||
        (starting && static_cast<int32_t>(fans_.tachWindowStartMs() - pumpStartedMs_[ch]) < 0)) {
        abortBenchmarkLease();
        fans_.setPercent(ch, 100);
        pumpStates_[ch] = PumpState::Fault;
        faultLatched_[ch] = true;
        recordFault(ch, starting ? Fault::PumpStartup : Fault::PumpTach, nowMs);
        return;
    }
    pumpStates_[ch] = PumpState::Running;
    // A verified duty is not a flow guarantee. A low/invalid RPM is never
    // followed by a power cycle or another low-duty attempt before reset.
    fans_.setPercent(ch, forceFull || !fans_.canControl(ch, pump.runPwm) ? 100 : pump.runPwm);
}

void CoolingController::setTemperatureFrom(uint8_t ch, uint16_t deciC, uint32_t nowMs,
                                            bool secondary, TemperatureSource source, uint32_t probeSampleMs) {
    if (ch >= board::kChannelCount || deciC > 1250) return;
    checkBenchmarkLease(nowMs); // never refresh over a temperature gap
    uint16_t& raw = secondary ? lastTemp2_[ch] : lastTemp_[ch];
    uint16_t& filtered = secondary ? filteredTemp2_[ch] : filteredTemp_[ch];
    uint32_t& stamp = secondary ? lastTemp2Ms_[ch] : lastTempMs_[ch];
    bool& valid = secondary ? gotTemp2_[ch] : gotTemp_[ch];
    // Old readings must not dilute a newly available source after expiry.
    const bool wasFresh = valid && nowMs - stamp <= kSensorTimeoutMs;
    filtered = wasFresh ? static_cast<uint16_t>((3U * filtered + deciC + 2U) / 4U) : deciC;
    raw = deciC;
    stamp = nowMs;
    valid = true;
    (secondary ? secondarySource_[ch] : primarySource_[ch]) = source;
    if (source == TemperatureSource::Local || source == TemperatureSource::Ntc)
        lastProbeSampleMs_[ch] = probeSampleMs;
    timeoutRecorded_[ch] = false;
    if (benchmarkOwnsCooling() && (!secondary || dualSensor(ch)) && overTemperature(ch)) abortBenchmarkLease();
    checkBenchmarkLease(nowMs);
}
bool CoolingController::setTemperature(uint8_t ch, uint16_t deciC,
                                       uint32_t nowMs, bool secondary) {
    if (ch >= board::kChannelCount || deciC > 1250) return false;
    checkBenchmarkLease(nowMs);
    if (benchmarkOwnsCooling() && (benchmark_.mask & (1U << ch))) {
        // A competing console producer may never replace selected probe
        // telemetry with a cooler reading. Keep legacy hot reports safe.
        if (secondary || deciC + 100U < saved_[ch].criticalC * 10U) return false;
        abortBenchmarkLease();
    }
    setTemperatureFrom(ch, deciC, nowMs, secondary, TemperatureSource::Usb);
    return true;
}
void CoolingController::setHardwareTemperature(uint8_t ch, uint16_t deciC, uint32_t nowMs, bool ntc) {
    setHardwareTemperature(ch, deciC, nowMs, ntc, nowMs);
}
void CoolingController::setHardwareTemperature(uint8_t ch, uint16_t deciC, uint32_t nowMs, bool ntc,
                                               uint32_t sampleMs) {
    setTemperatureFrom(ch, deciC, nowMs, false, ntc ? TemperatureSource::Ntc : TemperatureSource::Local, sampleMs);
}
bool CoolingController::setMqttTemperature(uint8_t ch, uint16_t deciC, uint32_t nowMs, bool secondary) {
    if (ch >= board::kChannelCount || deciC > 1250) return false;
    checkBenchmarkLease(nowMs);
    if (benchmarkOwnsCooling() && (benchmark_.mask & (1U << ch))) return false;
    const TemperatureSource source = secondary ? secondarySource_[ch] : primarySource_[ch];
    // Fresh USB or DS18B20 temperatures always preempt remote telemetry.
    if (temperatureFresh(ch, nowMs, secondary) && source != TemperatureSource::Mqtt)
        return false;
    setTemperatureFrom(ch, deciC, nowMs, secondary, TemperatureSource::Mqtt);
    return true;
}
const char* CoolingController::temperatureSourceName(uint8_t ch, bool secondary) const {
    if (ch >= board::kChannelCount) return "none";
    const TemperatureSource source = secondary ? secondarySource_[ch] : primarySource_[ch];
    switch (source) {
        case TemperatureSource::Usb: return "usb";
        case TemperatureSource::Local: return "ds18b20";
        case TemperatureSource::Ntc: return "ntc";
        case TemperatureSource::Mqtt: return "mqtt";
        default: return "none";
    }
}
bool CoolingController::hasTemperature(uint8_t ch, bool secondary) const {
    return ch < board::kChannelCount && (secondary ? gotTemp2_[ch] : gotTemp_[ch]);
}
uint32_t CoolingController::temperatureAgeMs(uint8_t ch, uint32_t nowMs, bool secondary) const {
    if (!hasTemperature(ch, secondary)) return UINT32_MAX;
    return nowMs - (secondary ? lastTemp2Ms_[ch] : lastTempMs_[ch]);
}
const char* CoolingController::failSafeReason(uint8_t ch, uint32_t nowMs) const {
    if (ch >= board::kChannelCount) return "invalid";
    if (pumpState(ch) == PumpState::ConfigFault) return "pump_config";
    if (pumpState(ch) == PumpState::Fault) return "pump_fault";
    if (faultLatched_[ch]) return "fault";
    if (overTemperature(ch)) return "overheat";
    if (!freshPair(ch, nowMs)) return "sensor";
    if (!fans_.dcHardwareAvailable()) return "dc_lock";
    return "none";
}
bool CoolingController::temperatureFresh(uint8_t ch, uint32_t nowMs, bool secondary) const {
    if (ch >= board::kChannelCount) return false;
    const bool valid = secondary ? gotTemp2_[ch] : gotTemp_[ch];
    const uint32_t stamp = secondary ? lastTemp2Ms_[ch] : lastTempMs_[ch];
    return valid && nowMs - stamp <= kSensorTimeoutMs;
}
bool CoolingController::freshPair(uint8_t ch, uint32_t nowMs) const {
    return temperatureFresh(ch, nowMs) &&
        (!saved_[ch].dualEnabled || temperatureFresh(ch, nowMs, true));
}
bool CoolingController::overTemperature(uint8_t ch) const {
    return gotTemp_[ch] && (lastTemp_[ch] >= saved_[ch].criticalC * 10U ||
        (saved_[ch].dualEnabled && gotTemp2_[ch] && lastTemp2_[ch] >= saved_[ch].criticalC * 10U));
}

bool CoolingController::startCalibration(uint8_t ch, uint32_t nowMs, bool smart) {
    if (benchmarkOwnsCooling() || !fanOutputRequestedEnabled() || ch >= board::kChannelCount || calibrationActive() || faultLatched_[ch] ||
        hasPumpRole(ch) || !fans_.tachReliable(ch) || !fans_.canControl(ch, 50) ||
        !freshPair(ch, nowMs) || overTemperature(ch)) return false;
    previousCalibrationMode_ = fanMode_[ch];
    activeCalibration_ = static_cast<int8_t>(ch);
    calibrationStep_ = 0;
    smartCalibration_ = smart;
    downward_ = false;
    calRetry_ = 0;
    warmup_ = true;
    memset(workingRpm_, 0, sizeof(workingRpm_));
    memset(downRpm_, 0, sizeof(downRpm_));
    stepStartMs_ = nowMs;
    fans_.setPercent(ch, 100);
    spinupUntilMs_[ch] = nowMs + kCalWarmupMs;
    events_.print(F("CAL_STARTED ")); events_.println(ch + 1);
    return true;
}
bool CoolingController::cancelCalibration() {
    if (!calibrationActive()) return false;
    endCalibration(true, false);
    return true;
}
void CoolingController::reportPoint(uint8_t ch, uint8_t step, uint16_t rpm) {
    events_.print(F("CAL_POINT ")); events_.print(ch + 1);
    events_.print(F(" ")); events_.print(step * 5);
    events_.print(F(" ")); events_.println(rpm);
}
void CoolingController::endCalibration(bool cancelled, bool validRpm, const char* failure) {
    const uint8_t ch = static_cast<uint8_t>(activeCalibration_);
    activeCalibration_ = -1;
    fanMode_[ch] = previousCalibrationMode_;
    integral_[ch] = 0;
    fans_.setPercent(ch, 100);
    spinupUntilMs_[ch] = millis() + 3000U;
    if (cancelled) {
        events_.print(F("CAL_CANCELLED ")); events_.println(ch + 1);
        return;
    }
    if (!validRpm) {
        events_.print(F("CAL_ERROR ")); events_.print(ch + 1);
        events_.print(F(" ")); events_.println(failure);
        return;
    }
    StoredFan candidate = saved_[ch];
    // Learn the first useful ascending point after a verified stop. Respect
    // the configured stall threshold so the learned floor does not trip it.
    const uint16_t minRpm = candidate.stallRpm > kCalMinRpm
        ? candidate.stallRpm : kCalMinRpm;
    uint8_t start = 101, run = 101;
    for (uint8_t i = 1; i < kCalibrationPoints; ++i) {
        if (workingRpm_[i] >= minRpm && start == 101) start = i * 5;
        if (smartCalibration_ && downRpm_[i] >= minRpm && run == 101)
            run = i * 5;
    }
    if (!smartCalibration_) run = start; // conservative floor without descending data
    if (start > 100 || run > 100) {
        events_.print(F("CAL_ERROR ")); events_.print(ch + 1);
        events_.println(F(" NO_VALID_START"));
        return; // previous successful calibration remains unchanged
    }
    candidate.minRun = run;
    candidate.minStart = start > run ? start : run;
    if (smartCalibration_) {
        for (uint8_t i = 0; i < kCalibrationPoints; ++i) {
            workingRpm_[i] = static_cast<uint16_t>(
                (static_cast<uint32_t>(workingRpm_[i]) + downRpm_[i] + 1) / 2U);
        }
    }
    memcpy(candidate.rpm, workingRpm_, sizeof(workingRpm_));
    candidate.calibrated = 1;
    if (writeFan(ch, candidate)) {
        events_.print(F("CAL_SAVED ")); events_.println(ch + 1);
        events_.print(F("CAL_MIN ")); events_.print(ch + 1);
        events_.print(F(" ")); events_.print(candidate.minStart);
        events_.print(F(" ")); events_.println(candidate.minRun);
    } else {
        events_.print(F("CAL_ERROR ")); events_.print(ch + 1);
        events_.println(F(" STORAGE"));
    }
}

uint16_t CoolingController::targetRpmFromPwm(uint8_t ch, uint8_t pwm) const {
    if (ch >= board::kChannelCount || !saved_[ch].calibrated) return 0;
    const uint8_t left = pwm / 5;
    const uint8_t right = left >= 20 ? 20 : left + 1;
    const int32_t a = saved_[ch].rpm[left];
    const int32_t b = saved_[ch].rpm[right];
    const int32_t target = a + (b - a) * (pwm % 5) / 5;
    return static_cast<uint16_t>(target < 0 ? 0 : target);
}
uint8_t CoolingController::pwmFromRpm(uint8_t ch, uint16_t rpm) const {
    if (rpm == 0) return 0;
    for (uint8_t i = 1; i < kCalibrationPoints; ++i) {
        if (saved_[ch].rpm[i] >= rpm && saved_[ch].rpm[i] > saved_[ch].rpm[i-1]) {
            const uint32_t below = saved_[ch].rpm[i-1];
            const uint32_t span = saved_[ch].rpm[i] - below;
            const uint32_t increment = rpm > below ? (rpm - below) * 5U / span : 0;
            return static_cast<uint8_t>((i - 1) * 5 + (increment > 5 ? 5 : increment));
        }
    }
    return 100;
}
uint8_t CoolingController::controlPwm(uint8_t ch, uint8_t feedforward, uint16_t targetRpm, uint32_t nowMs) {
    if (targetRpm == 0 || !saved_[ch].calibrated) return feedforward;
    if (!fans_.tachReliable(ch)) {
        // No fresh measurement: avoid integrating a fabricated zero-RPM error.
        integral_[ch] = 0;
        lastError_[ch] = 0;
        return feedforward;
    }
    const uint32_t elapsed = nowMs - lastPidMs_[ch];
    if (elapsed < 1000U) return fans_.getPercent(ch);
    lastPidMs_[ch] = nowMs;
    const int32_t error = static_cast<int32_t>(targetRpm) - static_cast<int32_t>(fans_.getRpm(ch));
    const float seconds = static_cast<float>(elapsed) / 1000.0f;
    const PidGainsSettings::Gains& g = pidGains(ch);
    integral_[ch] += static_cast<float>(error) * (g.kiMilli / 1000.0f) * seconds;
    if (integral_[ch] > 30) integral_[ch] = 30;
    if (integral_[ch] < -30) integral_[ch] = -30;
    const float derivative = static_cast<float>(error - lastError_[ch]) / seconds;
    lastError_[ch] = error;
    const int32_t correction = static_cast<int32_t>((g.kpMilli / 1000.0f) * error +
        integral_[ch] + (g.kdMilli / 1000.0f) * derivative);
    const int32_t bound = correction > 35 ? 35 : correction < -35 ? -35 : correction;
    const uint8_t requested = clampPercent(static_cast<int32_t>(feedforward) + bound);
    const uint8_t run=effectivePwmFloors(ch).run;
    return requested && requested < run ? run : requested;
}

void CoolingController::recordFault(uint8_t ch, Fault code, uint32_t nowMs) {
    const FaultRecord entry = {nowMs / 1000U, static_cast<uint8_t>(ch + 1), static_cast<uint8_t>(code)};
    if (faultCount_ < kFaultCapacity) faultHistory_[faultCount_++] = entry;
    else {
        memmove(faultHistory_, faultHistory_ + 1, sizeof(FaultRecord) * (kFaultCapacity - 1));
        faultHistory_[kFaultCapacity - 1] = entry;
    }
    events_.print(F("FAULT ")); events_.print(ch + 1);
    events_.print(F(" ")); events_.print(entry.code);
    events_.print(F(" ")); events_.println(entry.uptimeSeconds);
    FaultStore store = {};
    store.magic = kFaultMagic;
    store.size = faultCount_;
    memcpy(store.entries, faultHistory_, sizeof(faultHistory_));
    store.checksum = checksum(&store, offsetof(FaultStore, checksum));
    storage_.putBytes("faults", &store, sizeof(store)); // only when new event occurs
}
void CoolingController::updateStall(uint8_t ch, uint32_t nowMs) {
    // Stall monitoring continues even when PC telemetry is absent: in this
    // case the fan is commanded to 100%, but a missing tach is still serious.
    // Do NOT fault an unconfirmed TACH input: no edges can equally mean an
    // unplugged fan, a broken TACH line, or a 3-pin power-gated output.
    const uint8_t configuredRun=effectivePwmFloors(ch).run;
    const uint8_t stallFloor=pwmFloors_[ch].manual() && configuredRun<saved_[ch].minRun
        ? configuredRun : saved_[ch].minRun;
    if (fanMode_[ch] == Mode::Calibration || !fans_.hasRpmFeedback(ch) ||
        !fans_.tachObserved(ch) || fans_.getPercent(ch) == 0 ||
        fans_.getPercent(ch) < stallFloor ||
        saved_[ch].stallRpm == 0) {
        stallSinceMs_[ch] = 0;
        return;
    }
    if (faultLatched_[ch]) { fans_.setPercent(ch, 100); return; }
    if (spinupUntilMs_[ch] && static_cast<int32_t>(spinupUntilMs_[ch] - nowMs) > 0) {
        fans_.setPercent(ch, 100);
        return;
    }
    spinupUntilMs_[ch] = 0;
    if (fans_.getRpm(ch) >= saved_[ch].stallRpm) {
        stallSinceMs_[ch] = 0;
        restartAttempts_[ch] = 0;
        return;
    }
    if (!stallSinceMs_[ch]) stallSinceMs_[ch] = nowMs;
    if (nowMs - stallSinceMs_[ch] < kStallDelayMs) return;
    abortBenchmarkLease();
    stallSinceMs_[ch] = 0;
    ++restartAttempts_[ch];
    fans_.setPercent(ch, 100);
    if (restartAttempts_[ch] >= 3) {
        faultLatched_[ch] = true;
        recordFault(ch, Fault::Stall, nowMs);
    } else {
        spinupUntilMs_[ch] = nowMs + kRestartDurationMs;
    }
}

void CoolingController::updateCalibration(uint32_t nowMs) {
    if (activeCalibration_ < 0) return;
    const uint8_t ch = static_cast<uint8_t>(activeCalibration_);
    if (!freshPair(ch, nowMs) || overTemperature(ch) || !fans_.canControl(ch, 50)) {
        recordFault(ch, Fault::CalibrationAborted, nowMs);
        endCalibration(true, false);
        return;
    }
    const uint32_t elapsed = nowMs - stepStartMs_;
    if (warmup_) {
        if (elapsed >= kCalWarmupMs) {
            warmup_ = false;
            stepStartMs_ = nowMs;
            fans_.setPercent(ch, 0);
            calStopPulseCount_ = fans_.tachPulseCount(ch);
        }
        return;
    }
    if (elapsed < kCalPointMs) return;

    // At the initial 0% point, require an entire sampling window without
    // TACH edges, not merely a zero/invalid RPM sample. Coasting or noise
    // must not be mistaken for successful startup at the next PWM point.
    if (!downward_ && calibrationStep_ == 0) {
        const uint32_t pulses = fans_.tachPulseCount(ch);
        if (pulses != calStopPulseCount_ || fans_.getRpm(ch) != 0) {
            if (++calRetry_ >= kCalStopWindows) {
                endCalibration(false, false, "NO_STOP");
                return;
            }
            calStopPulseCount_ = pulses;
            stepStartMs_ = nowMs;
            return;
        }
    }
    if (calibrationStep_ >= 16 && !fans_.tachReliable(ch)) {
        if (calRetry_++ == 0) { stepStartMs_ = nowMs; return; }
        events_.print(F("CAL_WARNING ")); events_.println(ch + 1);
        endCalibration(false, false);
        return;
    }
    calRetry_ = 0;
    uint32_t rpm = fans_.tachReliable(ch) ? fans_.getRpm(ch) : 0;
    if (rpm > 65535U) rpm = 65535U;
    if (downward_) downRpm_[calibrationStep_] = static_cast<uint16_t>(rpm);
    else workingRpm_[calibrationStep_] = static_cast<uint16_t>(rpm);
    reportPoint(ch, calibrationStep_, static_cast<uint16_t>(rpm));

    if (!downward_ && ++calibrationStep_ >= kCalibrationPoints) {
        if (!smartCalibration_) {
            endCalibration(false, true);
            return;
        }
        downward_ = true;
        calibrationStep_ = kCalibrationPoints - 1;
    } else if (downward_ && calibrationStep_ == 0) {
        endCalibration(false, true);
        return;
    } else if (downward_) {
        --calibrationStep_;
    }
    fans_.setPercent(ch, calibrationStep_ * 5);
    stepStartMs_ = nowMs;
}

void CoolingController::update(uint32_t nowMs) {
    checkBenchmarkLease(nowMs);
    if (runtimeEnabled_ && !runtimeProfileActive(nowMs)) runtimeClear();
    if (runtimeTransaction_ && nowMs - runtimeTransactionMs_ > 10000U)
        runtimeTransaction_ = false;
    updateCalibration(nowMs);

    if (nowMs - lastControlMs_ < kControlIntervalMs) return;
    lastControlMs_ = nowMs;
    masterFansStopped_=!fanOutputRequestedEnabled()&&masterStopSafe(nowMs);
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        if (!pinmap::fanEnabled(ch) || activeCalibration_ == ch) continue;
        const bool pump = hasPumpRole(ch);
        if ((pcStandby_ || pump) && masterFansStopped_) {
            applyGlobalFanOutput(ch);
            integral_[ch]=0;lastError_[ch]=0;desiredRpm_[ch]=0;stallSinceMs_[ch]=0;
            continue;
        }
        if (!freshPair(ch, nowMs)) {
            if (gotTemp_[ch] && !timeoutRecorded_[ch]) abortBenchmarkLease();
            fans_.setPercent(ch,!pump&&fanOutputRequestedEnabled()?sensorFallbackDuty(ch,nowMs):100);
            if (gotTemp_[ch] && !timeoutRecorded_[ch]) {
                recordFault(ch, Fault::SensorTimeout, nowMs);
                timeoutRecorded_[ch] = true;
            }
            if (pump) updatePump(ch, nowMs, true);
            else updateStall(ch, nowMs);
            continue;
        }
        if (overTemperature(ch)) {
            abortBenchmarkLease();
            fans_.setPercent(ch, 100);
            if (!overheatRecorded_[ch]) {
                recordFault(ch, Fault::Overheat, nowMs);
                overheatRecorded_[ch] = true;
            }
            if (pump) updatePump(ch, nowMs, true);
            else updateStall(ch, nowMs);
            continue;
        }
        overheatRecorded_[ch] = false;
        if (pump) { updatePump(ch, nowMs, !fanOutputRequestedEnabled()); continue; }
        if (faultLatched_[ch]) { fans_.setPercent(ch, 100); continue; }
        if (spinupUntilMs_[ch] && static_cast<int32_t>(spinupUntilMs_[ch] - nowMs) > 0) {
            fans_.setPercent(ch, 100);
            continue;
        }
        if(!fanOutputRequestedEnabled()) {
            // A global stop cannot silence one fan while another has unsafe
            // telemetry: all enabled outputs fail ON if any guard fails.
            fans_.setPercent(ch,masterFansStopped_?0:100);
            integral_[ch]=0;lastError_[ch]=0;
            if(masterFansStopped_)desiredRpm_[ch]=0;
            updateStall(ch,nowMs);
            continue;
        }
        if (benchmarkOwnsCooling() && (benchmark_.mask & (1U << ch))) continue;
        uint8_t targetPwm = 100;
        bool regulate = false;
        if (fanMode_[ch] == Mode::Manual) {
            targetPwm = manualPwm_[ch];
        } else if (fanMode_[ch] == Mode::FixedRpm) {
            targetPwm = pwmFromRpm(ch, fixedRpm_[ch]);
            desiredRpm_[ch] = fixedRpm_[ch];
            regulate = true;
        } else {
            // Leased host profiles win while fresh; offline scenes persist
            // without the PC. Both remain subject to all existing fan safety.
            const CurvePoint* curvePoints = runtimeProfileActive(nowMs)
                ? runtimeCurves_[ch]
                : offlineEnabled_ ? offlineCurves_[ch] : saved_[ch].curve;
            targetPwm = interpolate(curvePoints, filteredTemp_[ch]);
            if (saved_[ch].dualEnabled) {
                const uint8_t second = interpolate(saved_[ch].secondCurve, filteredTemp2_[ch]);
                if (second > targetPwm) targetPwm = second;
            }
            // Intake balancing is only an upward bias; power predictions must
            // never replace measured temperature or reduce cooling demand.
            if (assist_ && assist_->get().enabled) {
                const uint32_t age = gotPower_ ? nowMs - lastPowerMs_ : UINT32_MAX;
                const uint8_t extra = CoolingAssistSettings::boost(
                    assist_->get(), ch, cpuPowerW_, gpuPowerW_, age);
                targetPwm = clampPercent(static_cast<int32_t>(targetPwm) + extra);
            }
            desiredRpm_[ch] = targetRpmFromPwm(ch, targetPwm);
            regulate = saved_[ch].pidEnabled && saved_[ch].calibrated;
        }
        const uint8_t current = fans_.getPercent(ch);
        // Auto and fixed-RPM honor independent user PWM floors. Explicit
        // manual commissioning and a requested zero retain their old meaning.
        const bool wantsRotation = fanMode_[ch] == Mode::FixedRpm
            ? fixedRpm_[ch] > 0 : targetPwm > 0;
        uint8_t floor = 0;
        const auto floors=effectivePwmFloors(ch);
        const bool tach=fans_.hasRpmFeedback(ch);
        const bool useFloors=pwmFloors_[ch].manual() || (saved_[ch].calibrated && tach);
        if (!wantsRotation || fanMode_[ch]==Mode::Manual || !useFloors)
            floorStartUntilMs_[ch]=0;
        if (wantsRotation && fanMode_[ch] != Mode::Manual && useFloors) {
            bool rotating;
            if (tach) {
                rotating=current>0 && fans_.tachReliable(ch) &&
                    fans_.getRpm(ch)>=saved_[ch].stallRpm;
            } else {
                // No fabricated RPM. On a zero-to-nonzero transition hold
                // the user's starting floor for at least one second.
                if (!current) floorStartUntilMs_[ch]=nowMs+1000U;
                const bool starting=floorStartUntilMs_[ch] &&
                    static_cast<int32_t>(floorStartUntilMs_[ch]-nowMs)>0;
                if (!starting) floorStartUntilMs_[ch]=0;
                rotating=current>0 && !starting;
            }
            floor = rotating ? floors.run : floors.start;
            if (targetPwm < floor) targetPwm = floor;
            if (fanMode_[ch] == Mode::Auto)
                desiredRpm_[ch] = targetRpmFromPwm(ch, targetPwm);
        }
        const auto& bands=resonance_[ch];
        const bool avoid=fanMode_[ch]!=Mode::Manual&&wantsRotation&&resonanceReady(ch)&&
                         (bands.low1||bands.low2);
        const auto rpmAt=[this,ch](uint8_t pwm){return targetRpmFromPwm(ch,pwm);};
        uint8_t resonanceFloor=0;
        if(avoid) {
            const uint8_t originalDuty=targetPwm;
            const uint16_t requested=desiredRpm_[ch];
            desiredRpm_[ch]=resonance::avoidRpm(bands,requested);
            if(desiredRpm_[ch]>requested) {
                const uint8_t higher=pwmFromRpm(ch,desiredRpm_[ch]);
                if(higher>targetPwm)targetPwm=higher;
            }
            targetPwm=resonance::avoidDuty(bands,targetPwm,rpmAt);
            if(targetPwm>originalDuty||desiredRpm_[ch]>requested)resonanceFloor=targetPwm;
        }
        if (regulate && wantsRotation)
            targetPwm = controlPwm(ch, targetPwm, desiredRpm_[ch], nowMs);
        if (!wantsRotation) targetPwm = 0;
        if (targetPwm < floor) targetPwm = floor;
        if(targetPwm<resonanceFloor)targetPwm=resonanceFloor;
        if(avoid)targetPwm=resonance::avoidDuty(bands,targetPwm,rpmAt);
        // Jump directly over the non-starting range, then resume normal ramps.
        if (floor > current) {
            fans_.setPercent(ch, avoid?resonance::avoidDuty(bands,floor,rpmAt):floor);
            updateStall(ch, nowMs);
            continue;
        }
        // A configured minimum must not prevent a true zero request. Do not
        // linger below that minimum during a requested shutdown.
        if (!wantsRotation && fanMode_[ch]!=Mode::Manual && pwmFloors_[ch].manual() && current<=floors.run) {
            fans_.setPercent(ch,0);
            updateStall(ch,nowMs);
            continue;
        }
        // Ramp-up fast, ramp-down slowly (avoids hunting and acoustic oscillation).
        if (targetPwm > current) {
            const uint8_t diff = targetPwm - current;
            const uint8_t step=static_cast<uint8_t>(current + (diff > 20 ? 20 : diff));
            fans_.setPercent(ch,avoid?resonance::rampDuty(bands,current,step,targetPwm,rpmAt):step);
        } else if (targetPwm < current) {
            const uint8_t diff = current - targetPwm;
            const uint8_t step=static_cast<uint8_t>(current - (diff > 2 ? 2 : diff));
            fans_.setPercent(ch,avoid?resonance::rampDuty(bands,current,step,targetPwm,rpmAt):step);
        }
        updateStall(ch, nowMs);
    }
    // Finish arbitration across *all* ordinary channels before applying any
    // benchmark duty. An unselected fan/pump can revoke it in this same tick.
    if (!benchmarkOwnsCooling()) return;
    for (uint8_t ch = 0; ch < board::kChannelCount && benchmarkOwnsCooling(); ++ch) {
        if (!(benchmark_.mask & (1U << ch))) continue;
        desiredRpm_[ch] = 0;
        if (!fans_.setPercent(ch, benchmark_.duty[ch])) abortBenchmarkLease();
        else updateStall(ch, nowMs);
    }
}

bool CoolingController::hasCalibration(uint8_t ch) const { return ch < board::kChannelCount && saved_[ch].calibrated; }
uint16_t CoolingController::rpmAt(uint8_t ch, uint8_t step) const {
    return ch < board::kChannelCount && step < kCalibrationPoints ? saved_[ch].rpm[step] : 0;
}
uint8_t CoolingController::minStartPwm(uint8_t ch) const { return ch < board::kChannelCount ? saved_[ch].minStart : 0; }
uint8_t CoolingController::minRunPwm(uint8_t ch) const { return ch < board::kChannelCount ? saved_[ch].minRun : 0; }
uint8_t CoolingController::appliedPwm(uint8_t ch) const { return fans_.getPercent(ch); }
uint16_t CoolingController::temperature(uint8_t ch, bool secondary) const {
    if (ch >= board::kChannelCount) return 0;
    return secondary ? lastTemp2_[ch] : lastTemp_[ch];
}
CoolingController::Mode CoolingController::mode(uint8_t ch) const {
    if (hasPumpRole(ch)) return Mode::Pump;
    if (activeCalibration_ == ch) return Mode::Calibration;
    return ch < board::kChannelCount ? fanMode_[ch] : Mode::Auto;
}
bool CoolingController::closedLoop(uint8_t ch) const { return ch < board::kChannelCount && saved_[ch].pidEnabled; }
bool CoolingController::setClosedLoop(uint8_t ch, bool enabled) {
    if (benchmarkOwnsCooling() || ch >= board::kChannelCount || (enabled && (hasPumpRole(ch) || !saved_[ch].calibrated ||
        !fans_.hasRpmFeedback(ch) || !fans_.canControl(ch, 50)))) return false;
    StoredFan value = saved_[ch]; value.pidEnabled = enabled; integral_[ch] = 0;
    return writeFan(ch, value);
}
bool CoolingController::setDualSensor(uint8_t ch, bool enabled) {
    if (ch >= board::kChannelCount) return false;
    StoredFan value = saved_[ch]; value.dualEnabled = enabled;
    return writeFan(ch, value);
}
bool CoolingController::dualSensor(uint8_t ch) const { return ch < board::kChannelCount && saved_[ch].dualEnabled; }
bool CoolingController::setPulsesPerRevolution(uint8_t ch, uint8_t ppr) {
    if (ch >= board::kChannelCount || ppr == 0 || ppr > 12) return false;
    if (saved_[ch].ppr == ppr) return true;
    if (activeCalibration_ == ch || hasPumpRole(ch)) return false;
    StoredFan value = saved_[ch];
    value.ppr = ppr;
    // The previously measured PWM-to-RPM curve was calibrated with a
    // different tach pulse ratio. Reusing it would corrupt closed-loop RPM.
    value.calibrated = 0;
    value.pidEnabled = 0;
    memset(value.rpm, 0, sizeof(value.rpm));
    if (!writeFan(ch, value)) return false;
    fans_.setPulsesPerRevolution(ch, ppr);
    if (fanMode_[ch] == Mode::FixedRpm) {
        fanMode_[ch] = Mode::Auto;
        fixedRpm_[ch] = 0;
        integral_[ch] = 0;
        fans_.setPercent(ch, 100);
    }
    return true;
}
uint8_t CoolingController::pulsesPerRevolution(uint8_t ch) const { return ch < board::kChannelCount ? saved_[ch].ppr : 0; }
bool CoolingController::setCriticalTemperature(uint8_t ch, uint8_t t) {
    if (ch >= board::kChannelCount || t < 40 || t > 120) return false;
    StoredFan value = saved_[ch]; value.criticalC = t; return writeFan(ch, value);
}
uint8_t CoolingController::criticalTemperature(uint8_t ch) const { return ch < board::kChannelCount ? saved_[ch].criticalC : 0; }
bool CoolingController::setFanThresholds(uint8_t ch, uint8_t ppr,
                                          uint8_t criticalC, uint16_t stallRpm) {
    if (ch >= board::kChannelCount || ppr < 1 || ppr > 12 ||
        criticalC < 40 || criticalC > 120 || stallRpm > 3000) return false;
    if (saved_[ch].ppr == ppr && saved_[ch].criticalC == criticalC &&
        saved_[ch].stallRpm == stallRpm) return true;
    const bool pprChanged = saved_[ch].ppr != ppr;
    if (pprChanged && (activeCalibration_ == ch || hasPumpRole(ch))) return false;
    StoredFan value = saved_[ch];
    value.ppr = ppr;
    value.criticalC = criticalC;
    value.stallRpm = stallRpm;
    if (pprChanged) {
        value.calibrated = 0;
        value.pidEnabled = 0;
        memset(value.rpm, 0, sizeof(value.rpm));
    }
    if (!writeFan(ch, value)) return false;
    fans_.setPulsesPerRevolution(ch, ppr);
    if (pprChanged && fanMode_[ch] == Mode::FixedRpm) {
        fanMode_[ch] = Mode::Auto;
        fixedRpm_[ch] = 0;
        integral_[ch] = 0;
        fans_.setPercent(ch, 100);
    }
    return true;
}
bool CoolingController::setStallThreshold(uint8_t ch, uint16_t rpm) {
    if (ch >= board::kChannelCount || rpm > 3000) return false;
    StoredFan value = saved_[ch]; value.stallRpm = rpm; return writeFan(ch, value);
}
uint16_t CoolingController::stallThreshold(uint8_t ch) const { return ch < board::kChannelCount ? saved_[ch].stallRpm : 0; }
bool CoolingController::faulted(uint8_t ch) const { return ch < board::kChannelCount && faultLatched_[ch]; }
bool CoolingController::clearFault(uint8_t ch) {
    if (ch >= board::kChannelCount) return false;
    if (hasPumpRole(ch)) {
        if (pumpState(ch) != PumpState::Fault || !pinmap::fanEnabled(ch) ||
            !fanOutputRequestedEnabled() || calibrationActive()) return false;
        abortBenchmarkLease();
        faultLatched_[ch] = false;
        startPump(ch, millis());
        return true;
    }
    abortBenchmarkLease();
    faultLatched_[ch] = false;
    restartAttempts_[ch] = 0;
    stallSinceMs_[ch] = 0;
    spinupUntilMs_[ch] = millis() + 3000U;
    fans_.setPercent(ch, 100);
    return true;
}
CoolingController::FaultRecord CoolingController::faultAt(uint8_t i) const {
    return i < faultCount_ ? faultHistory_[i] : FaultRecord{};
}
bool CoolingController::clearHistory() {
    if (benchmarkOwnsCooling()) return false;
    faultCount_ = 0;
    memset(faultHistory_, 0, sizeof(faultHistory_));
    FaultStore store = {};
    store.magic = kFaultMagic;
    store.size = 0;
    store.checksum = checksum(&store, offsetof(FaultStore, checksum));
    return storage_.putBytes("faults", &store, sizeof(store)) == sizeof(store);
}
uint16_t CoolingController::rpmTarget(uint8_t ch) const { return ch < board::kChannelCount ? desiredRpm_[ch] : 0; }
