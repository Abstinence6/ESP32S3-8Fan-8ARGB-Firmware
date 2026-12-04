#include "MqttBridge.h"
#include "ConfigWire.h"
#include "ArgbEffectCatalog.h"
#include "PinMapSettings.h"
#include <ctype.h>
#include <stddef.h>
#include <initializer_list>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {
constexpr uint32_t kMagic = 0x4D515435UL; // MQT5 (legacy settings)
constexpr uint32_t kSnapshotMagic = 0x4D515436UL; // MQT6, one-record settings
constexpr unsigned kMaxFixedRpm = 20000;
#if defined(ARDUINO_ARCH_ESP32)
constexpr uint8_t kControlDiscoveryStart = 21;
constexpr uint8_t kDiscoverySteps = kControlDiscoveryStart + board::kChannelCount;
#endif
bool parseUInt(const char* s, unsigned max, unsigned& value) {
    if (!s || !*s) return false;
    unsigned n = 0;
    for (; *s; ++s) {
        if (*s < '0' || *s > '9') return false;
        const unsigned digit=static_cast<unsigned>(*s-'0');
        if(n>max/10U||(n==max/10U&&digit>max%10U))return false;
        n=n*10U+digit;
    }
    value = n;
    return true;
}
}

MqttBridge::MqttBridge(CoolingController& cooling, FanController& fans,
                       ArgbController& leds, NetworkRgbBridge& network, PcPowerController* pc,
                       OfflineProfiles* profiles, AirflowAssistant* airflow)
    : cooling_(cooling), fans_(fans), leds_(leds), network_(network),
      pc_(pc), profiles_(profiles), airflow_(airflow)
{}

bool MqttBridge::begin() {
    if (!storage_.begin("fanmqtt", false)) return false;
    settings_ = {};
    settings_.magic = kMagic;
    settings_.port = 1883;
    const size_t newSize = storage_.getBytesLength("config_v2");
    if (newSize) {
        Snapshot state = {};
        if (newSize == sizeof(state) &&
            storage_.getBytes("config_v2", &state, sizeof(state)) == sizeof(state) &&
            state.magic == kSnapshotMagic && state.checksum == snapshotChecksum(state) &&
            state.settings.magic == kMagic && state.settings.enabled <= 1 &&
            state.settings.port > 0 &&
            (!state.settings.enabled || state.settings.host[0]) &&
            memchr(state.settings.host, 0, sizeof(state.settings.host)) &&
            memchr(state.settings.user, 0, sizeof(state.settings.user)) &&
            memchr(state.settings.password, 0, sizeof(state.settings.password)) &&
            state.discovery <= 1 && state.allowTemperatures <= 1) {
            settings_ = state.settings;
            discoveryEnabled_ = state.discovery != 0;
            externalTemperaturesEnabled_ = state.allowTemperatures != 0;
        } else {
            // Corrupt new state: never re-enable MQTT using stale legacy keys.
            storageHealthy_ = false;
            discoveryEnabled_ = false;
            externalTemperaturesEnabled_ = false;
        }
    } else {
        // Upgrade from v8 NVS without writing or changing live settings on boot.
        Settings old = {};
        if (storage_.getBytesLength("config") == sizeof(old) &&
            storage_.getBytes("config", &old, sizeof(old)) == sizeof(old) &&
            old.magic == kMagic && old.enabled <= 1 && old.port > 0 &&
            memchr(old.host, 0, sizeof(old.host)) &&
            memchr(old.user, 0, sizeof(old.user)) &&
            memchr(old.password, 0, sizeof(old.password))) {
            settings_ = old;
        }
        uint8_t discovery = 1;
        if (storage_.getBytesLength("ha_discovery") == 1 &&
            storage_.getBytes("ha_discovery", &discovery, 1) == 1 && discovery <= 1)
            discoveryEnabled_ = discovery != 0;
        uint8_t externalTemps = 0;
        if (storage_.getBytesLength("mqtt_temp") == 1 &&
            storage_.getBytes("mqtt_temp", &externalTemps, 1) == 1 && externalTemps <= 1)
            externalTemperaturesEnabled_ = externalTemps != 0;
    }
    if (!discoveryEnabled_) discoveryCleanupStep_ = 0;
#if defined(ARDUINO_ARCH_ESP32)
    snprintf(baseTopic_, sizeof(baseTopic_), "esp32fan/%08lx",
             static_cast<unsigned long>(ESP.getEfuseMac() & 0xFFFFFFFFULL));
    if (!transport_.begin()) return false;
    configureTransport();
#endif
    return true;
}

uint32_t MqttBridge::snapshotChecksum(const Snapshot& state) {
    const uint8_t* b = reinterpret_cast<const uint8_t*>(&state);
    uint32_t hash = 2166136261UL;
    for (size_t i = 0; i < offsetof(Snapshot, checksum); ++i) {
        hash ^= b[i];
        hash *= 16777619UL;
    }
    return hash;
}
bool MqttBridge::persistValues(const Settings& config, bool discovery, bool allowTemperatures) {
    Snapshot state = {};
    state.magic = kSnapshotMagic;
    state.settings = config;
    state.discovery = discovery ? 1 : 0;
    state.allowTemperatures = allowTemperatures ? 1 : 0;
    state.checksum = snapshotChecksum(state);
    const bool ok = storage_.putBytes("config_v2", &state, sizeof(state)) == sizeof(state);
    storageHealthy_ = ok;
    return ok;
}
bool MqttBridge::persist() {
    return persistValues(settings_, discoveryEnabled_, externalTemperaturesEnabled_);
}
void MqttBridge::applyDiscoveryChange(bool enabled) {
    if (discoveryEnabled_ == enabled) return;
    discoveryEnabled_ = enabled;
    if (enabled) {
        discoveryStep_ = 0;
        discoveryCleanupStep_ = 255;
        lastDiscoveryMs_ = 0;
    } else {
        discoveryCleanupStep_ = 0;
    }
}
bool MqttBridge::transactionValid() {
    if (!transactionActive_) return false;
    if (static_cast<uint32_t>(millis() - transactionStartMs_) > 30000U) {
        txCancel();
        return false;
    }
    return true;
}
bool MqttBridge::txBegin() {
    txCancel();
    staged_ = settings_;
    stagedDiscovery_ = discoveryEnabled_;
    stagedTemperatures_ = externalTemperaturesEnabled_;
    transactionStartMs_ = millis();
    transactionActive_ = true;
    return true;
}
bool MqttBridge::txSetBroker(const char* host, uint16_t port) {
    if (!transactionValid() || !host || !*host ||
        strlen(host) >= sizeof(staged_.host) || port == 0) return false;
    memset(staged_.host, 0, sizeof(staged_.host));
    memcpy(staged_.host, host, strlen(host));
    staged_.port = port;
    return true;
}
bool MqttBridge::txSetCredentials(const char* user, const char* password) {
    if (!transactionValid() || !user || !password ||
        strlen(user) >= sizeof(staged_.user) ||
        strlen(password) >= sizeof(staged_.password) ||
        (!user[0] && password[0])) return false;
    memset(staged_.user, 0, sizeof(staged_.user));
    memset(staged_.password, 0, sizeof(staged_.password));
    memcpy(staged_.user, user, strlen(user));
    memcpy(staged_.password, password, strlen(password));
    return true;
}
bool MqttBridge::txSetOptions(bool enabled, bool discovery, bool allowTemperatures) {
    if (!transactionValid()) return false;
    staged_.enabled = enabled ? 1 : 0;
    stagedDiscovery_ = discovery;
    stagedTemperatures_ = allowTemperatures;
    return true;
}
bool MqttBridge::txClear() {
    if (!transactionValid()) return false;
    staged_ = {};
    staged_.magic = kMagic;
    staged_.port = 1883;
    stagedDiscovery_ = true;
    stagedTemperatures_ = false;
    return true;
}
bool MqttBridge::txCommit() {
    if (!transactionValid() || (staged_.enabled && !staged_.host[0])) return false;
    const bool changes = memcmp(&settings_, &staged_, sizeof(settings_)) != 0 ||
        stagedDiscovery_ != discoveryEnabled_ ||
        stagedTemperatures_ != externalTemperaturesEnabled_;
    if (changes && !persistValues(staged_, stagedDiscovery_, stagedTemperatures_))
        return false; // no live mutation on NVS failure; caller may retry or cancel

    const bool transportChanged = memcmp(&settings_, &staged_, sizeof(settings_)) != 0;
    settings_ = staged_;
    applyDiscoveryChange(stagedDiscovery_);
    externalTemperaturesEnabled_ = stagedTemperatures_;
    if (transportChanged) configureTransport();
    txCancel();
    return true;
}
void MqttBridge::txCancel() {
    transactionActive_ = false;
    memset(&staged_, 0, sizeof(staged_)); // discard any uncommitted secrets
    stagedDiscovery_ = true;
    stagedTemperatures_ = false;
}
bool MqttBridge::setBroker(const char* host, uint16_t port, bool enable) {
    if (!host || !*host || strlen(host) >= sizeof(settings_.host) || !port) return false;
    if (!strcmp(settings_.host, host) && settings_.port == port &&
        (!enable || settings_.enabled)) return true;
    const Settings before = settings_;
    memset(settings_.host, 0, sizeof(settings_.host));
    memcpy(settings_.host, host, strlen(host));
    settings_.port = port;
    if (enable) settings_.enabled = 1;
    if (!persist()) { settings_ = before; return false; }
    configureTransport();
    return true;
}
bool MqttBridge::setCredentials(const char* user, const char* password) {
    if (!user || !password || strlen(user) >= sizeof(settings_.user) ||
        strlen(password) >= sizeof(settings_.password)) return false;
    if (!strcmp(settings_.user, user) && !strcmp(settings_.password, password))
        return true;
    const Settings before = settings_;
    memset(settings_.user, 0, sizeof(settings_.user));
    memset(settings_.password, 0, sizeof(settings_.password));
    memcpy(settings_.user, user, strlen(user));
    memcpy(settings_.password, password, strlen(password));
    if (!persist()) { settings_ = before; return false; }
    configureTransport();
    return true;
}
bool MqttBridge::setEnabled(bool enabled) {
    if (enabled && !settings_.host[0]) return false;
    if (settings_.enabled == (enabled ? 1 : 0)) return true;
    const uint8_t old = settings_.enabled;
    settings_.enabled = enabled ? 1 : 0;
    if (!persist()) { settings_.enabled = old; return false; }
    configureTransport();
    return true;
}
bool MqttBridge::setDiscovery(bool enabled) {
    if (discoveryEnabled_ == enabled) return true;
    if (!persistValues(settings_, enabled, externalTemperaturesEnabled_)) return false;
    applyDiscoveryChange(enabled);
    return true;
}
bool MqttBridge::setExternalTemperatures(bool enabled) {
    if (externalTemperaturesEnabled_ == enabled) return true;
    if (!persistValues(settings_, discoveryEnabled_, enabled)) return false;
    externalTemperaturesEnabled_ = enabled;
    return true;
}
bool MqttBridge::resetSettings() {
    Settings empty = {};
    empty.magic = kMagic;
    empty.port = 1883;
    if (!memcmp(&settings_, &empty, sizeof(empty)) && !externalTemperaturesEnabled_ &&
        discoveryEnabled_) return true;
    if (!persistValues(empty, true, false)) return false;
    settings_ = empty;
    applyDiscoveryChange(true);
    externalTemperaturesEnabled_ = false;
    configureTransport();
    return true;
}
bool MqttBridge::connected() {
#if defined(ARDUINO_ARCH_ESP32)
    return settings_.enabled && !suspended_ && network_.connected() && transport_.mailbox().connected();
#else
    return false;
#endif
}
void MqttBridge::printConfig(Stream& serial) {
    serial.print(F("MQTT_CONFIG ENABLED=")); serial.print(settings_.enabled);
    serial.print(F(" CONNECTED=")); serial.print(connected() ? 1 : 0);
    serial.print(F(" HOST_HEX=")); configwire::printHex(serial, settings_.host);
    serial.print(F(" PORT=")); serial.print(settings_.port);
    serial.print(F(" USER_HEX=")); configwire::printHex(serial, settings_.user);
    serial.print(F(" AUTH=")); serial.print(settings_.user[0] ? 1 : 0);
    serial.print(F(" DISCOVERY=")); serial.print(discoveryEnabled_ ? 1 : 0);
    serial.print(F(" TEMP_ALLOW=")); serial.print(externalTemperaturesEnabled_ ? 1 : 0);
    serial.print(F(" STORAGE_OK=")); serial.print(storageHealthy_ ? 1 : 0);
    serial.print(F(" TOPIC=")); serial.print(baseTopic_);
#if defined(ARDUINO_ARCH_ESP32)
    serial.print(F(" TX_DROPPED=")); serial.print(transport_.mailbox().droppedPublications());
    serial.print(F(" RX_DROPPED=")); serial.print(transport_.mailbox().droppedCommands());
#endif
    serial.println("");
}
void MqttBridge::printStatus(Stream& serial) {
    serial.print(F("MQTT ENABLED=")); serial.print(settings_.enabled);
    serial.print(F(" HOST=")); serial.print(settings_.host);
    serial.print(F(" PORT=")); serial.print(settings_.port);
    serial.print(F(" AUTH=")); serial.print(settings_.user[0] ? 1 : 0);
    serial.print(F(" CONNECTED=")); serial.print(connected() ? 1 : 0);
    serial.print(F(" TOPIC=")); serial.println(baseTopic_);
}

int MqttBridge::dutyRequest(uint8_t ch) const {
    return ch < board::kChannelCount && cooling_.mode(ch) == CoolingController::Mode::Manual
        ? fanRequests_[ch].duty : -1;
}
int MqttBridge::rpmRequest(uint8_t ch) const {
    return ch < board::kChannelCount && cooling_.mode(ch) == CoolingController::Mode::FixedRpm
        ? fanRequests_[ch].rpm : -1;
}
bool MqttBridge::applyDuty(uint8_t ch, uint8_t value) {
    if (!cooling_.setManual(ch, value)) return false;
    fanRequests_[ch].duty = value;
    fanRequests_[ch].rpm = -1;
    return true;
}

bool MqttBridge::applyCommand(const char* topic, const char* payload, uint32_t nowMs) {
    if (!topic || !payload) return false;
    const size_t prefix = strlen(baseTopic_);
    if (strncmp(topic, baseTopic_, prefix) || topic[prefix] != '/') return false;
    const char* p = topic + prefix + 1;
    unsigned number = 0;
    const char* suffix = nullptr;
    if(!strcmp(p,"all/argb/set")||!strcmp(p,"all/fans/set")) {
        if(strcmp(payload,"ON")&&strcmp(payload,"OFF"))return false;
        const bool enabled=!strcmp(payload,"ON");
        if(!strcmp(p,"all/argb/set")){leds_.setLightingEnabled(enabled);return true;}
        return cooling_.setMasterFansEnabled(enabled,nowMs);
    }
    if (!strcmp(p, "pc/set") && pc_ && pc_->enabled()) {
        if (!strcmp(payload, "ON")) return pc_->request(PcPowerController::Action::On, nowMs);
        if (!strcmp(payload, "OFF")) return pc_->request(PcPowerController::Action::Off, nowMs);
        if (!strcmp(payload, "FORCE")) return pc_->request(PcPowerController::Action::ForceOff, nowMs);
        return false;
    }
    if (!strncmp(p, "fan/", 4)) {
        p += 4;
        if (*p < '1' || *p > '8' || p[1] != '/') return false;
        number = static_cast<unsigned>(*p - '1');
        suffix = p + 2;
        unsigned value = 0;
        if ((!strcmp(suffix, "set") || !strcmp(suffix, "duty/set")) && parseUInt(payload, 100, value))
            return applyDuty(number, static_cast<uint8_t>(value));
        if (!strcmp(suffix, "rpm/set")) {
            if (!parseUInt(payload, kMaxFixedRpm, value) ||
                !cooling_.setFixedRpm(number, static_cast<uint16_t>(value))) return false;
            fanRequests_[number].rpm = static_cast<int16_t>(value);
            fanRequests_[number].duty = -1;
            return true;
        }
        if (!strcmp(suffix, "power/set")) {
            if (!strcmp(payload, "ON")) return applyDuty(number, 100);
            if (!strcmp(payload, "OFF")) return applyDuty(number, 0);
        }
        if (!strcmp(suffix, "mode/set")) {
            if (!strcmp(payload, "auto")) {
                if (!cooling_.setAuto(number)) return false;
                fanRequests_[number] = {};
                return true;
            }
            if (!strcmp(payload, "manual"))
                return cooling_.mode(number) == CoolingController::Mode::Manual ||
                    applyDuty(number, 100);
            return false;
        }
        if (externalTemperaturesEnabled_ &&
            (!strcmp(suffix, "temp/set") || !strcmp(suffix, "temp2/set")) &&
            parseUInt(payload, 1250, value))
            return cooling_.setMqttTemperature(number, static_cast<uint16_t>(value),
                                               nowMs, !strcmp(suffix, "temp2/set"));
        return false;
    }
    if (!strcmp(p, "audio/set")) {
        unsigned bass=0,mid=0,treble=0,peak=0;
        char extra=0;
        if (sscanf(payload,"%u,%u,%u,%u%c",&bass,&mid,&treble,&peak,&extra)!=4 ||
            bass>255 || mid>255 || treble>255 || peak>255) return false;
        argbaudio::Levels levels={};
        levels.bass=static_cast<uint8_t>(bass);
        levels.mid=static_cast<uint8_t>(mid);
        levels.treble=static_cast<uint8_t>(treble);
        levels.peak=static_cast<uint8_t>(peak);
        leds_.setAudioLevels(levels,nowMs);
        return true;
    }
    if (!strcmp(p, "profile/set") && profiles_) {
        if (!strcmp(payload, "Base")) return profiles_->clear();
        if (!strcmp(payload, "Profile 1")) return profiles_->activate(1);
        if (!strcmp(payload, "Profile 2")) return profiles_->activate(2);
        if (!strcmp(payload, "Profile 3")) return profiles_->activate(3);
        return false;
    }
    if (!strncmp(p, "reactive/", 9)) {
        p += 9;
        if (*p < '1' || *p > '8' || strcmp(p+1, "/set")) return false;
        unsigned value = 0;
        if (!parseUInt(payload, argbreaction::kMaxValue, value)) return false;
        return leds_.setReactiveInput(static_cast<uint8_t>(25U+(*p-'1')),
                                      value, nowMs);
    }
    if (!strncmp(p,"group/",6)) {
        p+=6;
        if(*p<'1'||*p>'8'||p[1]!='/')return false;
        const uint8_t slot=*p-'0';
        suffix=p+2;
        if(!strcmp(suffix,"set")) {
            if(!strcmp(payload,"OFF"))return leds_.stopGroup(slot);
            if(!strcmp(payload,"ON"))return leds_.setGroup(slot,leds_.group(slot),350);
            return false;
        }
        auto g=leds_.group(slot);
        if(!argbeffects::validGroup(g))return false;
        unsigned value=0;
        if(!strcmp(suffix,"effect/set")) {
            if(!strcmp(payload,"Off"))return leds_.stopGroup(slot);
            uint8_t pattern=argbeffects::patternId(payload);
            if(!pattern&&parseUInt(payload,argbeffects::kPatternCount,value))pattern=value;
            if(!pattern)return false;
            g.scene.pattern=pattern;
        } else {
            if(!leds_.fullGroupActive(slot))return false;
            if(!strcmp(suffix,"brightness/set")&&parseUInt(payload,255,value))g.scene.brightness=value;
            else if(!strcmp(suffix,"speed/set")&&parseUInt(payload,10,value)&&value>=1)g.scene.speed=value;
            else return false;
        }
        return leds_.setGroup(slot,g,350); // RAM only
    }
    if (!strncmp(p, "light/", 6)) {
        p += 6;
        if (*p < '1' || *p > '8' || p[1] != '/') return false;
        number = static_cast<unsigned>(*p - '1');
        suffix = p + 2;
        if (!strcmp(suffix, "set")) {
            if (!strcmp(payload, "OFF")) return leds_.setOff(number);
            if (!strcmp(payload, "RAINBOW") || !strcmp(payload, "ON"))
                return leds_.setRainbow(number);
            return false;
        }
        if (!strcmp(suffix, "mode/set") || !strcmp(suffix, "effect/set")) {
            if (!strcmp(payload,"OFF")) return leds_.setOff(number);
            if (!strcmp(payload,"RAINBOW")) return leds_.setRainbow(number);
            if (!strcmp(payload,"EFFECT")) return leds_.startEffect(number);
            if (!strcmp(payload,"REACTIVE")) return leds_.startReactive(number);
            if (!strcmp(payload,"AUDIO")) return leds_.startAudio(number);
            if (!strcmp(suffix, "mode/set")) {
                uint8_t r=0, g=0, b=0;
                return !strcmp(payload, "SOLID") && leds_.solidColor(number, r, g, b) &&
                    leds_.setSolid(number, r, g, b);
            }
            unsigned value=0;
            uint8_t pattern=argbeffects::patternId(payload);
            if(!pattern&&parseUInt(payload,argbeffects::kPatternCount,value))pattern=value;
            if(pattern) {
                auto scene=leds_.effect(number);scene.pattern=pattern;
                return leds_.setEffect(number,scene);
            }
            return false;
        }
        if(!strcmp(suffix,"brightness/set")) {
            unsigned value=0;
            return parseUInt(payload,255,value)&&leds_.setRuntimeBrightness(number,value);
        }
        if (!strcmp(suffix, "rgb/set")) {
            unsigned r = 0, g = 0, b = 0; char tail = 0;
            if (sscanf(payload, "%u,%u,%u%c", &r, &g, &b, &tail) != 3 ||
                r > 255 || g > 255 || b > 255) return false;
            return leds_.setSolid(number, r, g, b);
        }
    }
    return false;
}

void MqttBridge::configureTransport() {
#if defined(ARDUINO_ARCH_ESP32)
    mqttio::Config config;
    config.enabled = settings_.enabled && settings_.host[0] && network_.connected() && !suspended_;
    config.port = settings_.port;
    memcpy(config.host, settings_.host, sizeof(config.host));
    memcpy(config.user, settings_.user, sizeof(config.user));
    memcpy(config.password, settings_.password, sizeof(config.password));
    memcpy(config.base, baseTopic_, sizeof(config.base));
    transport_.mailbox().configure(config);
    transport_.mailbox().flushConfiguration();
#endif
}
void MqttBridge::suspend() {
    suspended_ = true;
    configureTransport();
}
bool MqttBridge::publish(const char* topic, const char* payload, bool retained) {
#if defined(ARDUINO_ARCH_ESP32)
    const bool entityDefinition = topic && !strncmp(topic, "homeassistant/", 14);
    const bool accepted = transport_.mailbox().publish(topic, payload, retained, millis(),
                                                      entityDefinition ? 0U : 2500U);
    batchAccepted_ = batchAccepted_ && accepted;
    return accepted;
#else
    (void)topic; (void)payload; (void)retained;
    return false;
#endif
}

void MqttBridge::publishStatus(uint8_t ch) {
#if defined(ARDUINO_ARCH_ESP32)
    if (!connected()) return;
    char topic[96], payload[36];
    const unsigned idx = static_cast<unsigned>(ch + 1);
    snprintf(topic, sizeof(topic), "%s/fan/%u/pct", baseTopic_, idx);
    snprintf(payload, sizeof(payload), "%u", fans_.getPercent(ch));
    publish(topic, payload, true);
    snprintf(topic, sizeof(topic), "%s/fan/%u/state", baseTopic_, idx);
    publish(topic, fans_.getPercent(ch) ? "ON" : "OFF", true);
    snprintf(topic, sizeof(topic), "%s/fan/%u/rpm", baseTopic_, idx);
    snprintf(payload, sizeof(payload), "%lu", static_cast<unsigned long>(fans_.getRpm(ch)));
    publish(topic, payload, true);
    snprintf(topic, sizeof(topic), "%s/fan/%u/mode", baseTopic_, idx);
    switch (cooling_.mode(ch)) {
        case CoolingController::Mode::Auto: publish(topic, "auto", true); break;
        case CoolingController::Mode::Manual: publish(topic, "manual", true); break;
        case CoolingController::Mode::Calibration: publish(topic, "calibration", true); break;
        case CoolingController::Mode::FixedRpm: publish(topic, "fixed_rpm", true); break;
    }
    snprintf(topic, sizeof(topic), "%s/fan/%u/duty/request", baseTopic_, idx);
    const int duty = dutyRequest(ch);
    if (duty >= 0) snprintf(payload, sizeof(payload), "%d", duty);
    publish(topic, duty >= 0 ? payload : "None", true);
    snprintf(topic, sizeof(topic), "%s/fan/%u/rpm/request", baseTopic_, idx);
    const int rpm = rpmRequest(ch);
    if (rpm >= 0) snprintf(payload, sizeof(payload), "%d", rpm);
    publish(topic, rpm >= 0 ? payload : "None", true);
    snprintf(topic, sizeof(topic), "%s/fan/%u/fault", baseTopic_, idx);
    publish(topic, cooling_.faulted(ch) ? "ON" : "OFF", true);
    snprintf(topic, sizeof(topic), "%s/fan/%u/temp", baseTopic_, idx);
    if (cooling_.temperatureFresh(ch, millis()))
        snprintf(payload, sizeof(payload), "%.1f", cooling_.temperature(ch) / 10.0f);
    else
        snprintf(payload, sizeof(payload), "unknown");
    publish(topic, payload, true);
    snprintf(topic, sizeof(topic), "%s/light/%u/mode", baseTopic_, idx);
    const auto mode = leds_.getMode(ch);
    const char* modeText =
        mode == ArgbController::Mode::Off ? "OFF" :
        mode == ArgbController::Mode::Solid ? "SOLID" :
        mode == ArgbController::Mode::Rainbow ? "RAINBOW" :
        mode == ArgbController::Mode::External ? "EXTERNAL" :
        mode == ArgbController::Mode::Effect ? "EFFECT" :
        mode == ArgbController::Mode::Reactive ? "REACTIVE" :
        mode == ArgbController::Mode::Audio ? "AUDIO" : "UNKNOWN";
    publish(topic, modeText, true);
    snprintf(topic,sizeof(topic),"%s/light/%u/state",baseTopic_,idx);
    publish(topic,!leds_.lightingOutputEnabled()||mode==ArgbController::Mode::Off?"OFF":"ON",true);
    snprintf(topic,sizeof(topic),"%s/light/%u/brightness",baseTopic_,idx);
    snprintf(payload,sizeof(payload),"%u",leds_.getBrightness(ch));publish(topic,payload,true);
    snprintf(topic,sizeof(topic),"%s/light/%u/effect",baseTopic_,idx);
    const char* effect=mode==ArgbController::Mode::Effect&&!leds_.groupOwner(ch)?
        argbeffects::patternName(leds_.effect(ch).pattern):modeText;
    publish(topic,effect,true);
    snprintf(topic,sizeof(topic),"%s/light/%u/rgb",baseTopic_,idx);
    uint8_t r=0,g=0,b=0;
    if(leds_.solidColor(ch,r,g,b)) {
        snprintf(payload,sizeof(payload),"%u,%u,%u",r,g,b);publish(topic,payload,true);
    }
    const auto& group=leds_.group(idx);
    const uint8_t mask=leds_.groupActiveMask(idx);
    snprintf(topic,sizeof(topic),"%s/group/%u/state",baseTopic_,idx);
    publish(topic,mask&&leds_.lightingOutputEnabled()?"ON":"OFF",true);
    snprintf(topic,sizeof(topic),"%s/group/%u/effect",baseTopic_,idx);
    publish(topic,mask?argbeffects::patternName(group.scene.pattern):"Off",true);
    snprintf(topic,sizeof(topic),"%s/group/%u/brightness",baseTopic_,idx);
    snprintf(payload,sizeof(payload),"%u",group.scene.brightness);publish(topic,payload,true);
    snprintf(topic,sizeof(topic),"%s/group/%u/speed",baseTopic_,idx);
    snprintf(payload,sizeof(payload),"%u",group.scene.speed);publish(topic,payload,true);
    snprintf(topic,sizeof(topic),"%s/group/%u/mask",baseTopic_,idx);
    snprintf(payload,sizeof(payload),"%u",mask);publish(topic,payload,true);
#else
    (void)ch;
#endif
}

void MqttBridge::publishControlDiscovery(uint8_t ch, bool remove) {
#if defined(ARDUINO_ARCH_ESP32)
    const unsigned idx = static_cast<unsigned>(ch + 1);
    const char* id = strchr(baseTopic_, '/');
    id = id ? id + 1 : "esp32s3";
    const bool fan = pinmap::fanEnabled(ch);
    const bool duty = fans_.canControl(ch, 50);
    struct Control {
        const char* domain;
        const char* key;
        const char* name;
        const char* kind;
        const char* state;
        const char* command;
        const char* options;
        unsigned maximum;
        const char* unit;
        bool enabled;
    };
    const Control controls[] = {
        {"select", "cooling_mode", "Cooling Mode", "fan", "mode", "mode", "[\"auto\",\"manual\"]", 0, "", fan},
        {"select", "lighting_mode", "Lighting Mode", "light", "mode", "mode", "[\"OFF\",\"SOLID\",\"RAINBOW\",\"EFFECT\",\"REACTIVE\",\"AUDIO\"]", 0, "", pinmap::argbEnabled(ch)},
        {"number", "duty_request", "MQTT Duty Request", "fan", "duty/request", "duty", nullptr, 100, "%", duty},
        {"number", "rpm_request", "MQTT RPM Request", "fan", "rpm/request", "rpm", nullptr, kMaxFixedRpm, "rpm", duty && fans_.hasRpmFeedback(ch)},
    };
    for (const auto& control : controls) {
        char topic[120], payload[760], detail[250];
        snprintf(topic, sizeof(topic), "homeassistant/%s/%s_ch%u_%s/config", control.domain, id, idx, control.key);
        if (remove || !control.enabled) {
            publish(topic, "", true);
            continue;
        }
        if (control.options) {
            snprintf(detail, sizeof(detail), "\"options\":%s,\"value_template\":\"{{ value if value in %s else 'None' }}\",",
                     control.options, control.kind[0] == 'f' ? "['auto','manual']"
                         : "['OFF','SOLID','RAINBOW','EFFECT','REACTIVE','AUDIO']");
        } else {
            snprintf(detail, sizeof(detail), "\"min\":0,\"max\":%u,\"step\":1,\"mode\":\"box\","
                     "\"unit_of_measurement\":\"%s\",\"payload_reset\":\"None\",",
                     control.maximum, control.unit);
        }
        snprintf(payload, sizeof(payload),
            "{\"name\":\"%s %u\",\"unique_id\":\"%s_ch%u_%s\","
            "\"command_topic\":\"%s/%s/%u/%s/set\",\"state_topic\":\"%s/%s/%u/%s\","
            "%s\"qos\":0,\"retain\":false,\"availability_topic\":\"%s/availability\","
            "\"device\":{\"identifiers\":[\"%s\"]}}",
            control.name, idx, id, idx, control.key, baseTopic_, control.kind, idx, control.command,
            baseTopic_, control.kind, idx, control.state, detail, baseTopic_, id);
        publish(topic, payload, true);
    }
#else
    (void)ch; (void)remove;
#endif
}

void MqttBridge::removeDiscovery(uint8_t channel) {
#if defined(ARDUINO_ARCH_ESP32)
    if (!connected() || channel >= kDiscoverySteps) return;
    if (channel >= kControlDiscoveryStart) {
        publishControlDiscovery(channel - kControlDiscoveryStart, true);
        return;
    }
    const char* id = strchr(baseTopic_, '/');
    id = id ? id + 1 : "esp32s3";
    char topic[120];
    if (channel < board::kChannelCount) {
        const unsigned i = channel + 1;
        snprintf(topic, sizeof(topic), "homeassistant/fan/%s_f%u/config", id, i);
        publish(topic, "", true);
        snprintf(topic, sizeof(topic), "homeassistant/sensor/%s_f%u_rpm/config", id, i);
        publish(topic, "", true);
        snprintf(topic, sizeof(topic), "homeassistant/light/%s_l%u/config", id, i);
        publish(topic, "", true);
        snprintf(topic, sizeof(topic), "homeassistant/sensor/%s_f%u_temp/config", id, i);
        publish(topic, "", true);
        snprintf(topic, sizeof(topic), "homeassistant/binary_sensor/%s_f%u_fault/config", id, i);
        publish(topic, "", true);
    } else if (channel == board::kChannelCount) {
        snprintf(topic, sizeof(topic), "homeassistant/binary_sensor/%s_pc_power/config", id);
        publish(topic, "", true);
        for (const char* key : {"pc_on", "pc_off", "pc_force"}) {
            snprintf(topic, sizeof(topic), "homeassistant/button/%s_%s/config", id, key);
            publish(topic, "", true);
        }
    } else if (channel == 9) {
        snprintf(topic, sizeof(topic), "homeassistant/select/%s_offline_profile/config", id);
        publish(topic, "", true);
    } else if (channel == 10) {
        for (const char* name : {"intake", "exhaust", "balance", "trend"}) {
            snprintf(topic, sizeof(topic), "homeassistant/sensor/%s_airflow_%s/config", id, name);
            publish(topic, "", true);
        }
    } else if(channel>=19U) {
        snprintf(topic,sizeof(topic),"homeassistant/switch/%s_all_%s/config",id,channel==19U?"argb":"fans");
        publish(topic,"",true);
    } else {
        const unsigned slot=channel-10U;
        snprintf(topic,sizeof(topic),"homeassistant/switch/%s_g%u/config",id,slot);publish(topic,"",true);
        snprintf(topic,sizeof(topic),"homeassistant/select/%s_g%u_effect/config",id,slot);publish(topic,"",true);
        for(const char* field:{"brightness","speed"}) {
            snprintf(topic,sizeof(topic),"homeassistant/number/%s_g%u_%s/config",id,slot,field);publish(topic,"",true);
        }
    }
#else
    (void)channel;
#endif
}
void MqttBridge::publishDiscovery() {
#if defined(ARDUINO_ARCH_ESP32)
    if (discoveryStep_ >= kControlDiscoveryStart) {
        if (discoveryStep_ < kDiscoverySteps)
            publishControlDiscovery(discoveryStep_++ - kControlDiscoveryStart, false);
        return;
    }
    char topic[120], payload[1400];
    static constexpr char options[]="[\"Off\",\"Gradient\",\"Wave\",\"Breathe\",\"Chase\",\"Comet\",\"Scanner\",\"Rainbow drift\",\"Plasma\",\"Fire\",\"Sparkle\",\"Rain\",\"Gradient flow\",\"Ripple\",\"Starfield\",\"Color wipe\",\"Lava\",\"Aurora\",\"Noise\",\"Dual comet\",\"Collision\",\"Pulse train\",\"Color bands\",\"Theater chase\",\"Twinkle fade\",\"Fireflies\",\"Meteor shower\",\"Ocean\",\"Neon trail\",\"Color shift\",\"Interference\"]";
    static constexpr char lightOptions[]="[\"RAINBOW\",\"REACTIVE\",\"AUDIO\",\"EFFECT\",\"Gradient\",\"Wave\",\"Breathe\",\"Chase\",\"Comet\",\"Scanner\",\"Rainbow drift\",\"Plasma\",\"Fire\",\"Sparkle\",\"Rain\",\"Gradient flow\",\"Ripple\",\"Starfield\",\"Color wipe\",\"Lava\",\"Aurora\",\"Noise\",\"Dual comet\",\"Collision\",\"Pulse train\",\"Color bands\",\"Theater chase\",\"Twinkle fade\",\"Fireflies\",\"Meteor shower\",\"Ocean\",\"Neon trail\",\"Color shift\",\"Interference\"]";
    const char* id = strchr(baseTopic_, '/');
    id = id ? id + 1 : "esp32s3";
    if (discoveryStep_ == board::kChannelCount) {
        ++discoveryStep_;
        if (!pc_ || !pc_->enabled()) return;
        snprintf(topic, sizeof(topic), "homeassistant/binary_sensor/%s_pc_power/config", id);
        snprintf(payload, sizeof(payload),
            "{\"name\":\"PC Power\",\"unique_id\":\"%s_pc_power\","
            "\"state_topic\":\"%s/pc/state\",\"payload_on\":\"ON\","
            "\"payload_off\":\"OFF\",\"device_class\":\"power\","
            "\"availability_topic\":\"%s/availability\","
            "\"device\":{\"identifiers\":[\"%s\"],\"name\":\"ESP32-S3 Fan/ARGB %s\"}}",
            id, baseTopic_, baseTopic_, id, id);
        publish(topic, payload, true);
        const char* names[] = {"PC Power On", "PC Power Off", "PC Force Off"};
        const char* keys[] = {"pc_on", "pc_off", "pc_force"};
        const char* commands[] = {"ON", "OFF", "FORCE"};
        for (unsigned j = 0; j < 3; ++j) {
            snprintf(topic, sizeof(topic), "homeassistant/button/%s_%s/config", id, keys[j]);
            snprintf(payload, sizeof(payload),
                "{\"name\":\"%s\",\"unique_id\":\"%s_%s\","
                "\"command_topic\":\"%s/pc/set\",\"payload_press\":\"%s\","
                "\"availability_topic\":\"%s/availability\","
                "\"device\":{\"identifiers\":[\"%s\"],\"name\":\"ESP32-S3 Fan/ARGB %s\"}}",
                names[j], id, keys[j], baseTopic_, commands[j], baseTopic_, id, id);
            publish(topic, payload, true);
        }
        return;
    }
    if (discoveryStep_ == 9U) {
        ++discoveryStep_;
        if (!profiles_) return;
        snprintf(topic, sizeof(topic), "homeassistant/select/%s_offline_profile/config", id);
        snprintf(payload, sizeof(payload),
            "{\"name\":\"Offline cooling/ARGB profile\",\"unique_id\":\"%s_offline_profile\","
            "\"command_topic\":\"%s/profile/set\",\"state_topic\":\"%s/profile/state\","
            "\"options\":[\"Base\",\"Profile 1\",\"Profile 2\",\"Profile 3\"],"
            "\"availability_topic\":\"%s/availability\","
            "\"device\":{\"identifiers\":[\"%s\"],\"name\":\"ESP32-S3 Fan/ARGB %s\"}}",
            id,baseTopic_,baseTopic_,baseTopic_,id,id);
        publish(topic,payload,true);
        return;
    }
    if (discoveryStep_ == 10U) {
        ++discoveryStep_;
        if (!airflow_) return;
        const char* names[]={"intake","exhaust","balance","trend"};
        const char* labels[]={"Estimated Intake Airflow","Estimated Exhaust Airflow",
                              "Estimated Airflow Balance","Estimated Airflow Tendency"};
        for (unsigned i=0;i<4;++i) {
            snprintf(topic,sizeof(topic),"homeassistant/sensor/%s_airflow_%s/config",id,names[i]);
            snprintf(payload,sizeof(payload),
                "{\"name\":\"%s\",\"unique_id\":\"%s_airflow_%s\","
                "\"state_topic\":\"%s/airflow/%s\","
                "\"availability_topic\":\"%s/availability\","
                "\"device\":{\"identifiers\":[\"%s\"],\"name\":\"ESP32-S3 Fan/ARGB %s\"}}",
                labels[i],id,names[i],baseTopic_,names[i],baseTopic_,id,id);
            publish(topic,payload,true);
        }
        return;
    }
    if(discoveryStep_>=19U&&discoveryStep_<=20U) {
        const bool argb=discoveryStep_++==19U;
        const char* kind=argb?"argb":"fans";
        snprintf(topic,sizeof(topic),"homeassistant/switch/%s_all_%s/config",id,kind);
        snprintf(payload,sizeof(payload),
            "{\"name\":\"%s\",\"unique_id\":\"%s_all_%s\","
            "\"command_topic\":\"%s/all/%s/set\",\"state_topic\":\"%s/all/%s/state\","
            "\"json_attributes_topic\":\"%s/all/%s/attributes\","
            "\"availability_topic\":\"%s/availability\",\"retain\":false,\"icon\":\"mdi:%s\","
            "\"device\":{\"identifiers\":[\"%s\"]}}",
            argb?"All ARGB":"All Fans",id,kind,baseTopic_,kind,baseTopic_,kind,
            baseTopic_,kind,baseTopic_,argb?"led-strip-variant":"fan",id);
        publish(topic,payload,true);
        return;
    }
    if(discoveryStep_>=11U&&discoveryStep_<=18U) {
        const unsigned slot=discoveryStep_++-10U;
        snprintf(topic,sizeof(topic),"homeassistant/switch/%s_g%u/config",id,slot);
        snprintf(payload,sizeof(payload),
            "{\"name\":\"ARGB Group %u\",\"unique_id\":\"%s_g%u\","
            "\"command_topic\":\"%s/group/%u/set\",\"state_topic\":\"%s/group/%u/state\","
            "\"availability_topic\":\"%s/availability\",\"retain\":false,"
            "\"device\":{\"identifiers\":[\"%s\"]}}",
            slot,id,slot,baseTopic_,slot,baseTopic_,slot,baseTopic_,id);
        publish(topic,payload,true);
        snprintf(topic,sizeof(topic),"homeassistant/select/%s_g%u_effect/config",id,slot);
        snprintf(payload,sizeof(payload),
            "{\"name\":\"ARGB Group %u Effect\",\"unique_id\":\"%s_g%u_effect\","
            "\"command_topic\":\"%s/group/%u/effect/set\",\"state_topic\":\"%s/group/%u/effect\","
            "\"options\":%s,\"retain\":false,\"availability_topic\":\"%s/availability\","
            "\"device\":{\"identifiers\":[\"%s\"]}}",
            slot,id,slot,baseTopic_,slot,baseTopic_,slot,options,baseTopic_,id);
        publish(topic,payload,true);
        for(const char* field:{"brightness","speed"}) {
            const bool bright=!strcmp(field,"brightness");
            snprintf(topic,sizeof(topic),"homeassistant/number/%s_g%u_%s/config",id,slot,field);
            snprintf(payload,sizeof(payload),
                "{\"name\":\"ARGB Group %u %s\",\"unique_id\":\"%s_g%u_%s\","
                "\"command_topic\":\"%s/group/%u/%s/set\",\"state_topic\":\"%s/group/%u/%s\","
                "\"min\":%u,\"max\":%u,\"step\":1,\"mode\":\"slider\",\"retain\":false,"
                "\"availability_topic\":\"%s/availability\",\"device\":{\"identifiers\":[\"%s\"]}}",
                slot,field,id,slot,field,baseTopic_,slot,field,baseTopic_,slot,field,
                bright?0U:1U,bright?255U:10U,baseTopic_,id);
            publish(topic,payload,true);
        }
        return;
    }
    if (discoveryStep_ >= board::kChannelCount) return;
    const unsigned i = ++discoveryStep_;
    {
        snprintf(topic, sizeof(topic), "homeassistant/fan/%s_f%u/config", id, i);
        snprintf(payload, sizeof(payload),
            "{\"name\":\"Fan %u\",\"unique_id\":\"%s_f%u\","
            "\"command_topic\":\"%s/fan/%u/power/set\","
            "\"state_topic\":\"%s/fan/%u/state\","
            "\"percentage_command_topic\":\"%s/fan/%u/set\","
            "\"percentage_state_topic\":\"%s/fan/%u/pct\","
            "\"retain\":false,"
            "\"availability_topic\":\"%s/availability\","
            "\"device\":{\"identifiers\":[\"%s\"],\"name\":\"ESP32-S3 Fan/ARGB %s\",\"manufacturer\":\"DIY\"}}",
            i, id, i, baseTopic_, i, baseTopic_, i,
            baseTopic_, i, baseTopic_, i, baseTopic_, baseTopic_, id);
        publish(topic, payload, true);
        snprintf(topic, sizeof(topic), "homeassistant/sensor/%s_f%u_rpm/config", id, i);
        snprintf(payload, sizeof(payload),
            "{\"name\":\"Fan %u RPM\",\"unique_id\":\"%s_f%u_rpm\","
            "\"state_topic\":\"%s/fan/%u/rpm\",\"unit_of_measurement\":\"rpm\","
            "\"availability_topic\":\"%s/availability\","
            "\"device\":{\"identifiers\":[\"%s\"],\"name\":\"ESP32-S3 Fan/ARGB %s\"}}",
            i, id, i, baseTopic_, i, baseTopic_, baseTopic_, id);
        publish(topic, payload, true);
        snprintf(topic, sizeof(topic), "homeassistant/light/%s_l%u/config", id, i);
        snprintf(payload,sizeof(payload),
            "{\"name\":\"ARGB %u\",\"unique_id\":\"%s_l%u\","
            "\"command_topic\":\"%s/light/%u/set\",\"state_topic\":\"%s/light/%u/state\","
            "\"rgb_command_topic\":\"%s/light/%u/rgb/set\",\"rgb_state_topic\":\"%s/light/%u/rgb\","
            "\"brightness_command_topic\":\"%s/light/%u/brightness/set\","
            "\"brightness_state_topic\":\"%s/light/%u/brightness\",\"brightness_scale\":255,"
            "\"effect_command_topic\":\"%s/light/%u/effect/set\",\"effect_state_topic\":\"%s/light/%u/effect\","
            "\"effect_list\":%s,\"retain\":false,\"availability_topic\":\"%s/availability\","
            "\"device\":{\"identifiers\":[\"%s\"]}}",
            i,id,i,baseTopic_,i,baseTopic_,i,baseTopic_,i,baseTopic_,i,
            baseTopic_,i,baseTopic_,i,baseTopic_,i,baseTopic_,i,lightOptions,baseTopic_,id);
        publish(topic,payload,true);
        snprintf(topic, sizeof(topic), "homeassistant/sensor/%s_f%u_temp/config", id, i);
        snprintf(payload, sizeof(payload),
            "{\"name\":\"Fan %u Temperature\",\"unique_id\":\"%s_f%u_temp\","
            "\"state_topic\":\"%s/fan/%u/temp\","
            "\"unit_of_measurement\":\"°C\",\"device_class\":\"temperature\","
            "\"availability_topic\":\"%s/availability\","
            "\"device\":{\"identifiers\":[\"%s\"],\"name\":\"ESP32-S3 Fan/ARGB %s\"}}",
            i,id,i,baseTopic_,i,baseTopic_,id,id);
        publish(topic,payload,true);
        snprintf(topic, sizeof(topic), "homeassistant/binary_sensor/%s_f%u_fault/config", id, i);
        snprintf(payload, sizeof(payload),
            "{\"name\":\"Fan %u Fault\",\"unique_id\":\"%s_f%u_fault\","
            "\"state_topic\":\"%s/fan/%u/fault\","
            "\"payload_on\":\"ON\",\"payload_off\":\"OFF\","
            "\"device_class\":\"problem\",\"availability_topic\":\"%s/availability\","
            "\"device\":{\"identifiers\":[\"%s\"],\"name\":\"ESP32-S3 Fan/ARGB %s\"}}",
            i,id,i,baseTopic_,i,baseTopic_,id,id);
        publish(topic,payload,true);
    }
#endif
}

void MqttBridge::update(uint32_t nowMs) {
    if (transactionActive_) transactionValid();
#if defined(ARDUINO_ARCH_ESP32)
    suspended_ = false;
    configureTransport();
    if (!connected()) return;
    mqttio::Command command;
    // Commands are copied by the worker, then applied only by this task. Bound
    // each visit so a busy broker cannot monopolize fan/sensor servicing.
    for (unsigned n = 0; n < 4 && transport_.mailbox().command(command, millis()); ++n)
        applyCommand(command.topic, command.payload, command.receivedMs);
    const uint32_t connection = transport_.mailbox().connectionSerial();
    if (connection != connectionSerial_) {
        connectionSerial_ = connection;
        discoveryStep_ = 0;
        if (!discoveryEnabled_) discoveryCleanupStep_ = 0;
        lastDiscoveryMs_ = nowMs;
        lastPublishMs_ = nowMs - 2000U;
        lastAssistPublishMs_ = nowMs - 2000U;
    }
    // Retry retained discovery under queue pressure; periodic status is replaceable.
    if (nowMs - lastDiscoveryMs_ >= 300U) {
        if (!discoveryEnabled_ && discoveryCleanupStep_ < kDiscoverySteps) {
            lastDiscoveryMs_ = nowMs;
            batchAccepted_ = true;
            removeDiscovery(discoveryCleanupStep_);
            if (batchAccepted_) ++discoveryCleanupStep_;
        } else if (discoveryEnabled_ &&
            discoveryStep_ < kDiscoverySteps) {
            lastDiscoveryMs_ = nowMs;
            const uint8_t before = discoveryStep_;
            batchAccepted_ = true;
            publishDiscovery();
            if (!batchAccepted_) discoveryStep_ = before;
        }
    }
    if (pc_ && pc_->enabled() && nowMs - lastPcPublishMs_ >= 2000U) {
        lastPcPublishMs_ = nowMs;
        char topic[96];
        snprintf(topic, sizeof(topic), "%s/pc/state", baseTopic_);
        const auto state = pc_->state();
        publish(topic, state == PcPowerController::State::On ? "ON" :
                            state == PcPowerController::State::Off ? "OFF" : "unknown", true);
    }
    if (nowMs - lastAssistPublishMs_ >= 2000U) {
        lastAssistPublishMs_ = nowMs;
        char topic[96], payload[192];
        snprintf(topic,sizeof(topic),"%s/all/argb/state",baseTopic_);
        publish(topic,leds_.lightingEnabled()?"ON":"OFF",true);
        unsigned warningMask=0,activeMask=0,fanMask=0;
        for(uint8_t ch=0;ch<board::kChannelCount;++ch) {
            if(pinmap::argbEnabled(ch)&&leds_.safetyWarning(ch))warningMask|=1U<<ch;
            if(pinmap::argbEnabled(ch)&&leds_.getMode(ch)!=ArgbController::Mode::Off)activeMask|=1U<<ch;
            if(pinmap::fanEnabled(ch)&&fans_.getPercent(ch))fanMask|=1U<<ch;
        }
        snprintf(topic,sizeof(topic),"%s/all/argb/attributes",baseTopic_);
        snprintf(payload,sizeof(payload),"{\"scene_mask\":%u,\"warning_mask\":%u,\"pc_standby\":%s,\"output_enabled\":%s}",activeMask,warningMask,leds_.pcStandby()?"true":"false",leds_.lightingOutputEnabled()?"true":"false");
        publish(topic,payload,true);
        snprintf(topic,sizeof(topic),"%s/all/fans/state",baseTopic_);
        publish(topic,cooling_.masterFansEnabled()?"ON":"OFF",true);
        snprintf(topic,sizeof(topic),"%s/all/fans/attributes",baseTopic_);
        snprintf(payload,sizeof(payload),"{\"active_pwm_mask\":%u,\"all_stopped\":%s,\"safety_override\":%s,\"dc_ready\":%s,\"pc_standby\":%s}",
            fanMask,fanMask?"false":"true",!cooling_.fanOutputRequestedEnabled()&&fanMask?"true":"false",
            fans_.dcHardwareAvailable()?"true":"false",cooling_.pcStandby()?"true":"false");
        publish(topic,payload,true);
        if (profiles_) {
            snprintf(topic,sizeof(topic),"%s/profile/state",baseTopic_);
            snprintf(payload,sizeof(payload),"%s",profiles_->active()==0 ? "Base" :
                     profiles_->active()==1 ? "Profile 1" :
                     profiles_->active()==2 ? "Profile 2" : "Profile 3");
            publish(topic,payload,true);
        }
        if (airflow_) {
            const auto result=airflow_->estimate();
            snprintf(topic,sizeof(topic),"%s/airflow/trend",baseTopic_);
            publish(topic,AirflowAssistant::tendency(result),true);
            const char* metric[]={"intake","exhaust","balance"};
            for (unsigned i=0;i<3;++i) {
                snprintf(topic,sizeof(topic),"%s/airflow/%s",baseTopic_,metric[i]);
                if (!result.usable) snprintf(payload,sizeof(payload),"unknown");
                else if (i==0) snprintf(payload,sizeof(payload),"%.1f",result.intakeDeci/10.0f);
                else if (i==1) snprintf(payload,sizeof(payload),"%.1f",result.exhaustDeci/10.0f);
                else snprintf(payload,sizeof(payload),"%d",result.balancePercent);
                publish(topic,payload,true);
            }
        }
    }
    if (nowMs - lastPublishMs_ >= 250U) {
        lastPublishMs_ = nowMs;
        publishStatus(nextChannel_);
        nextChannel_ = (nextChannel_ + 1U) % board::kChannelCount;
    }
#else
    (void)nowMs;
#endif
}
