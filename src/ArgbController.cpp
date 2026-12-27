#include "ArgbController.h"
#if defined(FANARGB_LIGHT_C3) || defined(FANARGB_LIGHT_C6)
#include "LightPins.h"
namespace pinmap = lightpins;
#else
#include "PinMapSettings.h"
#endif

#include <stddef.h>
#include <string.h>
#ifdef FANARGB_LIGHT_C6_STRIP_RMT
#include "Light/C6PixelTx.h"
#endif

namespace {
#if defined(FANARGB_LIGHT_C6)
constexpr const char* kArgbNamespace = "argb-c6-light";
#elif defined(FANARGB_LIGHT_C3)
constexpr const char* kArgbNamespace = "argb-c3-light";
#else
constexpr const char* kArgbNamespace = board::kLc25 ? "argb-lc25-v1" : "argb-v4";
#endif
constexpr uint32_t kArgbMagic = 0x41524734UL; // ARG4
constexpr uint32_t kBrightnessMagic = 0x42524731UL; // BRG1, separate CRC-checked NVS record
constexpr uint32_t kExternalTimeoutMs = 3000;
constexpr uint32_t kEffectMagic = 0x46584331UL; // FXC1
constexpr uint32_t kReactiveMagic = 0x52584631UL; // RXF1
constexpr uint32_t kAudioMagic = 0x41554431UL; // AUD1
constexpr uint32_t kLegacyGroupMagic=0x47525031UL;
constexpr uint32_t kGroupMagic=0x47525032UL;
#ifdef FANARGB_LIGHT_C6
constexpr uint32_t kLastMagic = 0x4c465831UL; // LFX1
constexpr uint32_t kLastSaveDelayMs = 500;
constexpr uint32_t kFanLedMagic = 0x464c4431UL; // FLD1
#endif
}

uint32_t ArgbController::checksum(const Config& config) {
    uint32_t hash = 2166136261UL;
    const uint8_t* data = reinterpret_cast<const uint8_t*>(&config);
    for (size_t i = 0; i < offsetof(Config, crc); ++i) {
        hash ^= data[i];
        hash *= 16777619UL;
    }
    return hash;
}
uint32_t ArgbController::brightnessChecksum(const BrightnessConfig& config) {
    uint32_t hash = 2166136261UL;
    const uint8_t* data = reinterpret_cast<const uint8_t*>(&config);
    for (size_t i = 0; i < offsetof(BrightnessConfig, crc); ++i) {
        hash ^= data[i];
        hash *= 16777619UL;
    }
    return hash;
}
uint32_t ArgbController::effectChecksum(const EffectStore& config) {
    uint32_t hash = 2166136261UL;
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&config);
    for (size_t i = 0; i < offsetof(EffectStore, crc); ++i) {
        hash ^= bytes[i];
        hash *= 16777619UL;
    }
    return hash;
}
uint32_t ArgbController::reactiveChecksum(const ReactiveStore& config) {
    uint32_t hash = 2166136261UL;
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&config);
    for (size_t i=0; i<offsetof(ReactiveStore, crc); ++i) {
        hash ^= bytes[i]; hash *= 16777619UL;
    }
    return hash;
}
uint32_t ArgbController::audioChecksum(const AudioStore& record) {
    const uint8_t* bytes=reinterpret_cast<const uint8_t*>(&record);
    uint32_t crc=2166136261UL;
    for (size_t i=0; i<offsetof(AudioStore,crc); ++i) {
        crc^=bytes[i]; crc*=16777619UL;
    }
    return crc;
}
bool ArgbController::readGeometry(Config& config) {
    if (storage_.getBytesLength("config") != sizeof(config) ||
        storage_.getBytes("config", &config, sizeof(config)) != sizeof(config) ||
        config.magic != kArgbMagic || config.crc != checksum(config) ||
        config.budgetMa < 100 || config.budgetMa > board::kMaxArgbPowerBudgetMa) return false;
    for (uint8_t i = 0; i < board::kChannelCount; ++i)
        if (!config.counts[i] || config.counts[i] > board::kMaxArgbPixelsPerFrame || config.reversed[i] > 1)
            return false;
    return true;
}
#ifdef FANARGB_LIGHT_C6
uint32_t ArgbController::fanLedChecksum(const FanLedStore& record) {
    static_assert(sizeof(FanLedStore)==44 && offsetof(FanLedStore,crc)==40,"C6 fan LED record v1 layout");
    const auto* bytes=reinterpret_cast<const uint8_t*>(&record);
    uint32_t crc=2166136261UL;
    for(size_t i=0;i<offsetof(FanLedStore,crc);++i) {crc^=bytes[i];crc*=16777619UL;}
    return crc;
}
void ArgbController::loadFanLeds() {
    fanLeds_=FanLedStore{};
    fanLedsNeedSave_=false;
    FanLedStore saved{};
    if(storage_.getBytesLength("fan-leds")!=sizeof(saved) ||
       storage_.getBytes("fan-leds",&saved,sizeof(saved))!=sizeof(saved) ||
       saved.magic!=kFanLedMagic || saved.version!=1 ||
       saved.reserved[0] || saved.reserved[1] || saved.reserved[2] ||
       saved.crc!=fanLedChecksum(saved)) return;
    for(const auto& fan:saved.channels) {
        const uint32_t total=static_cast<uint32_t>(fan.ring)+fan.hub;
        if(total && (total>170 || !argbeffects::validFanGeometry(fan,total))) return;
    }
    fanLeds_=saved;
    for(uint8_t ch=0;ch<board::kChannelCount;++ch) {
        auto& fan=fanLeds_.channels[ch];
        if(!fan.ring&&!fan.hub) continue;
        // Old firmware may have changed the count. Do not revive a stale
        // split, and flush the invalidation on the next explicit mutation.
        if(!fan.hub || !argbeffects::validFanGeometry(fan,pixelCount(ch))) {
            fan={};
            fanLedsNeedSave_=true;
        }
    }
}
uint16_t ArgbController::copyOutput(uint8_t* dst) const {
    uint16_t used = 0;
    dst[used++] = identifyFirstPixel_ ? identifyChannel_ + 1 : 0;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        const uint16_t count = pixelCount(ch);
#ifdef FANARGB_LIGHT_C6_STRIP_RMT
        if (stripTxFailed_[ch] || c6pixel::halted) return 0;
#endif
        dst[used++] = count;
        dst[used++] = fanGeometry(ch).ring;
        if (count) {
            memcpy(dst + used, strips_[ch].getPixels(), 3U * count);
            used += 3U * count;
        }
    }
    return used;
}
argbeffects::FanGeometry ArgbController::fanGeometry(uint8_t ch) const {
    if(ch>=board::kChannelCount) return {};
    const uint16_t count=pixelCount(ch);
    const auto& saved=fanLeds_.channels[ch];
    return argbeffects::validFanGeometry(saved,count)?saved:argbeffects::FanGeometry{count,0};
}
bool ArgbController::storeFanLeds(uint8_t ch,const argbeffects::FanGeometry& fan) {
    auto next=fanLeds_;
    const auto& previous=next.channels[ch];
    if(previous.ring==fan.ring && previous.hub==fan.hub && !fanLedsNeedSave_) return true;
    next.channels[ch]=fan;
    next.magic=kFanLedMagic;
    next.version=1;
    next.crc=fanLedChecksum(next);
    if(storage_.putBytes("fan-leds",&next,sizeof(next))!=sizeof(next)) return false;
    fanLeds_=next;
    fanLedsNeedSave_=false;
    return true;
}
bool ArgbController::configureFanLeds(uint8_t ch,uint16_t ring,uint16_t hub) {
    const argbeffects::FanGeometry fan{ring,hub};
    if(ch>=board::kChannelCount || !pinmap::argbEnabled(ch) ||
       !argbeffects::validFanGeometry(fan,pixelCount(ch))) return false;
    // Empty record entries mean all-outer at any current channel count.
    if(!storeFanLeds(ch,hub?fan:argbeffects::FanGeometry{})) return false;
    if(groupOwner_[ch]) drawGroup(ch,millis());
    return true;
}
#endif
bool ArgbController::begin() {
    lightingEnabled_=true;pcStandby_=false;
#ifdef FANARGB_LIGHT_C6
    pcPresence_.begin(millis());
    restoringLast_ = true;
    lastDirty_ = lastStored_ = false;
    lastLighting_ = LastLighting{};
    memset(groupOwner_, 0, sizeof(groupOwner_));
#endif
    if (!storage_.begin(kArgbNamespace, false)) return false;
#ifdef FANARGB_LIGHT_C6
    loadSceneSettings();
#endif
    Config config = {};
    const bool valid = readGeometry(config);
    uint32_t idleBaselineMa = 0;
    if (valid) for (uint8_t i = 0; i < board::kChannelCount; ++i) {
#ifdef FANARGB_LIGHT_C6
        if (!pinmap::argbEnabled(i)) continue;
#endif
        idleBaselineMa += config.counts[i];
    }
    // An old impossible budget cannot suppress the estimated idle current.
    powerLimitMa_ = valid
        ? (config.budgetMa < idleBaselineMa ? idleBaselineMa : config.budgetMa)
        : 2000;
    for (uint8_t i = 0; i < board::kChannelCount; ++i) {
        // Never call NeoPixel::setPin/begin/show for Octal PSRAM GPIO37.
        // A default-constructed strip retains zero pixels on disabled channel 2.
        if (pinmap::argbEnabled(i)) {
            strips_[i].updateType(NEO_GRB + NEO_KHZ800);
            strips_[i].updateLength(valid ? config.counts[i] : board::kArgbLedCounts[i]);
            strips_[i].setPin(pinmap::argbPin(i));
            strips_[i].begin();
            strips_[i].setBrightness(255);
        }
        brightness_[i] = board::kInitialArgbBrightness;
        savedBrightness_[i] = board::kInitialArgbBrightness;
        modes_[i] = Mode::Off;
        reversed_[i] = valid && config.reversed[i] != 0;
        if (pinmap::argbEnabled(i)) {
            strips_[i].clear();
#ifdef FANARGB_LIGHT_C6_STRIP_RMT
            dirty_[i] = !showStrip(i);
#else
            strips_[i].show();
#endif
        }
        latchedColorUnits_[i] = 0;
    }
#ifdef FANARGB_LIGHT_C6
    loadFanLeds();
#endif
    // Preserve legacy ARG4 geometry NVS layout. Brightness is a separate
    // atomic record, avoiding any destructive migration of strip settings.
    BrightnessConfig savedBrightness = {};
    if (storage_.getBytesLength("brightness") == sizeof(savedBrightness) &&
        storage_.getBytes("brightness", &savedBrightness, sizeof(savedBrightness)) == sizeof(savedBrightness) &&
        savedBrightness.magic == kBrightnessMagic &&
        savedBrightness.crc == brightnessChecksum(savedBrightness)) {
        for (uint8_t i = 0; i < board::kChannelCount; ++i) {
            brightness_[i] = savedBrightness.levels[i];
            savedBrightness_[i] = savedBrightness.levels[i];
        }
    }
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        effects_[ch] = argbeffects::defaults();
        savedEffects_[ch] = effects_[ch];
    }
    EffectStore stored = {};
    bool validEffects = storage_.getBytesLength("effects") == sizeof(stored) &&
        storage_.getBytes("effects", &stored, sizeof(stored)) == sizeof(stored) &&
        stored.magic == kEffectMagic && stored.version == 1 &&
        stored.crc == effectChecksum(stored);
    if (validEffects)
        for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
            if (!argbeffects::valid(stored.scenes[ch]) || stored.boot[ch] > 1)
                validEffects = false;
    if (validEffects) {
        for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
            effects_[ch] = stored.scenes[ch];
            savedEffects_[ch] = stored.scenes[ch];
            bootEffects_[ch] = stored.boot[ch] != 0;
            savedBootEffects_[ch] = bootEffects_[ch];
            if (bootEffects_[ch]) startEffect(ch);
        }
    }
    // Reactive settings have an independent CRC-checked NVS record so all
    // older FX modes, brightness, geometry and cooling profiles survive.
    for (uint8_t ch=0; ch<board::kChannelCount; ++ch) {
        reactive_[ch] = argbreaction::defaults();
        savedReactive_[ch] = reactive_[ch];
    }
    ReactiveStore reaction = {};
    bool validReaction = storage_.getBytesLength("reactive") == sizeof(reaction) &&
        storage_.getBytes("reactive", &reaction, sizeof(reaction)) == sizeof(reaction) &&
        reaction.magic == kReactiveMagic && reaction.version == 1 &&
        reaction.crc == reactiveChecksum(reaction);
    if (validReaction)
        for (uint8_t ch=0; ch<board::kChannelCount; ++ch)
            if (!argbreaction::valid(reaction.scenes[ch]) || reaction.boot[ch] > 1)
                validReaction = false;
    if (validReaction)
        for (uint8_t ch=0; ch<board::kChannelCount; ++ch) {
            reactive_[ch] = reaction.scenes[ch];
            savedReactive_[ch] = reaction.scenes[ch];
            bootReactive_[ch] = reaction.boot[ch] != 0;
            savedBootReactive_[ch] = bootReactive_[ch];
            // An explicit reactive boot opt-in takes precedence over FX boot.
            if (bootReactive_[ch]) startReactive(ch);
        }
    // A separate audio namespace entry cannot invalidate existing FX/RFX
    // scenes. Audio boot is explicitly disabled unless the user opted in.
    for (uint8_t ch=0; ch<board::kChannelCount; ++ch) {
        audio_[ch]=argbaudio::defaults();
        savedAudio_[ch]=audio_[ch];
    }
    AudioStore audioSaved={};
    bool validAudio=storage_.getBytesLength("audio") == sizeof(audioSaved) &&
        storage_.getBytes("audio",&audioSaved,sizeof(audioSaved))==sizeof(audioSaved) &&
        audioSaved.magic==kAudioMagic && audioSaved.version==1 &&
        audioSaved.crc==audioChecksum(audioSaved);
    if (validAudio)
        for (uint8_t ch=0;ch<board::kChannelCount;++ch)
            if (audioSaved.boot[ch]>1 || !argbaudio::valid(audioSaved.configs[ch]))
                validAudio=false;
    if (validAudio)
        for (uint8_t ch=0;ch<board::kChannelCount;++ch) {
            audio_[ch]=audioSaved.configs[ch];
            savedAudio_[ch]=audio_[ch];
            bootAudio_[ch]=audioSaved.boot[ch]!=0;
            savedBootAudio_[ch]=bootAudio_[ch];
            // Explicit Audio BOOT takes precedence over FX and RFX.
            if (bootAudio_[ch]) startAudio(ch);
        }
    GroupStore saved={};
    const size_t groupBytes=storage_.getBytesLength("groups");
    bool groupValid=groupBytes==sizeof(saved)&&storage_.getBytes("groups",&saved,sizeof(saved))==sizeof(saved)&&
       saved.magic==kGroupMagic&&saved.crc==groupChecksum(saved);
    if(!groupValid && groupBytes==sizeof(LegacyGroupStore)) {
        LegacyGroupStore old={};
        if(storage_.getBytes("groups",&old,sizeof(old))==sizeof(old)&&
           old.magic==kLegacyGroupMagic&&old.crc==legacyGroupChecksum(old)) {
            saved.magic=kGroupMagic; saved.boot=old.boot;
            for(uint8_t i=0;i<board::kChannelCount;++i) {
                const auto& a=old.groups[i];auto& b=saved.groups[i];
                if(a.layout>7)continue;
                b.scene=a.scene;b.count=a.count;b.layout=a.layout;b.gap=a.gap;b.reverseMask=a.reverseMask;
                memcpy(b.channels,a.channels,sizeof(b.channels));
                memcpy(b.rotation,a.rotation,sizeof(b.rotation));
            }
            // No flash writes at startup. First explicit SAVE writes v2.
            // Leave CRC zero so a first SAVE cannot be mistaken for a no-op.
            saved.crc=0;groupValid=true;
        }
    }
    if(groupValid) {
        savedGroups_=saved;
        for(uint8_t i=0;i<board::kChannelCount;++i) {
            if(!argbeffects::validGroup(saved.groups[i])) continue;
            groups_[i]=saved.groups[i];
            if(saved.boot&(1U<<i)) setGroup(i+1,groups_[i]);
        }
    }
#ifdef FANARGB_LIGHT_C6
    if (!restoreLastLighting()) {
        lastLighting_.magic = kLastMagic;
        // Seed the in-memory baseline from legacy manual boot state, without writing flash.
        restoringLast_ = false;
        for (uint8_t slot = 1; slot <= board::kChannelCount; ++slot)
            if (groupActiveMask(slot)) rememberGroup(slot);
        for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) rememberChannel(ch);
        lastDirty_ = false;
    }
    restoringLast_ = false;
#endif
    previousFrameMs_ = millis();
    return true;
}
#ifdef FANARGB_LIGHT_C6
uint32_t ArgbController::lastChecksum(const LastLighting& record) {
    uint32_t hash = 2166136261UL;
    const auto* bytes = reinterpret_cast<const uint8_t*>(&record);
    for (size_t i = 0; i < offsetof(LastLighting, crc); ++i) {
        hash ^= bytes[i]; hash *= 16777619UL;
    }
    return hash;
}
void ArgbController::scheduleLastLighting() {
    lastDirty_ = true;
    lastChangeAt_ = millis();
}
void ArgbController::rememberChannel(uint8_t ch) {
    if (restoringLast_ || ch >= board::kChannelCount || modes_[ch] == Mode::External) return;
    const uint32_t before = lastChecksum(lastLighting_);
    auto& last = lastLighting_;
    last.modes[ch] = modes_[ch];
    last.owners[ch] = groupOwner_[ch];
    last.brightness[ch] = brightness_[ch];
    switch (modes_[ch]) {
    case Mode::Solid: last.colors[ch] = colors_[ch]; break;
    case Mode::Effect: if (!groupOwner_[ch]) last.effects[ch] = effects_[ch]; break;
    case Mode::Reactive: last.reactive[ch] = reactive_[ch]; break;
    case Mode::Audio: last.audio[ch] = audio_[ch]; break;
    default: break;
    }
    if (lastChecksum(last) != before) scheduleLastLighting();
}
void ArgbController::rememberGroup(uint8_t slot) {
    if (restoringLast_) return;
    auto& saved = lastLighting_.groups[slot-1];
    if (memcmp(&saved, &groups_[slot-1], sizeof(saved)) != 0) {
        saved = groups_[slot-1];
        scheduleLastLighting();
    }
    // A new group replaces the previous membership, even if an external stream
    // temporarily detached a zone from the old runtime group.
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        if (groupOwner_[ch] == slot) rememberChannel(ch);
        else if (lastLighting_.owners[ch] == slot) {
            lastLighting_.owners[ch] = 0;
            lastLighting_.modes[ch] = Mode::Off;
            scheduleLastLighting();
        }
    }
}
bool ArgbController::flushLastLighting() {
    if (!lastDirty_ || restoringLast_) return true;
    const uint32_t crc = lastChecksum(lastLighting_);
    if (lastStored_ && lastLighting_.crc == crc) {
        lastDirty_ = false; return true;
    }
    lastLighting_.crc = crc;
    if (storage_.putBytes("last-lighting", &lastLighting_, sizeof(lastLighting_)) != sizeof(lastLighting_)) {
        // A failed commit is not considered saved. Retry after the debounce interval.
        lastStored_ = false;
        lastChangeAt_ = millis();
        return false;
    }
    lastStored_ = true;
    lastDirty_ = false;
    return true;
}
bool ArgbController::restoreLastLighting() {
    LastLighting saved{};
    if (storage_.getBytesLength("last-lighting") != sizeof(saved) ||
        storage_.getBytes("last-lighting", &saved, sizeof(saved)) != sizeof(saved) ||
        saved.magic != kLastMagic || saved.crc != lastChecksum(saved)) return false;
    // Validate the entire snapshot before changing any outputs.
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        const auto mode = saved.modes[ch];
        const uint8_t owner = saved.owners[ch];
        if (mode > Mode::Audio || mode == Mode::External ||
            owner > board::kChannelCount || (owner && mode != Mode::Effect)) return false;
        if (owner) {
            const auto& group = saved.groups[owner-1];
            if (!argbeffects::validGroup(group)) return false;
            bool member = false;
            for (uint8_t i = 0; i < group.count; ++i) member |= group.channels[i] == ch + 1;
            if (!member) return false;
        } else if ((mode == Mode::Effect && !argbeffects::valid(saved.effects[ch])) ||
                   (mode == Mode::Reactive && !argbreaction::valid(saved.reactive[ch])) ||
                   (mode == Mode::Audio && !argbaudio::valid(saved.audio[ch]))) return false;
    }
    // Automatic state wins over old manual BOOT flags, but does not overwrite them.
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        if (pinmap::argbEnabled(ch)) setOff(ch, false);
    for (uint8_t slot = 1; slot <= board::kChannelCount; ++slot) {
        auto group = saved.groups[slot-1];
        if (!argbeffects::validGroup(group)) continue;
        uint8_t count = 0, mask = 0;
        for (uint8_t i = 0; i < group.count; ++i) {
            const uint8_t ch = group.channels[i]-1;
            if (saved.owners[ch] == slot && pinmap::argbEnabled(ch)) {
                group.channels[count++] = ch+1;
                mask |= 1U << ch;
            }
        }
        group.count = count;
        group.reverseMask &= mask;
        if (count) setGroup(slot, group);
    }
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        if (!pinmap::argbEnabled(ch)) continue;
        if (!saved.owners[ch]) switch (saved.modes[ch]) {
        case Mode::Solid: setSolid(ch, saved.colors[ch].r, saved.colors[ch].g, saved.colors[ch].b); break;
        case Mode::Rainbow: setRainbow(ch); break;
        case Mode::Effect: setEffect(ch, saved.effects[ch]); break;
        case Mode::Reactive: setReactive(ch, saved.reactive[ch]); break;
        case Mode::Audio: setAudio(ch, saved.audio[ch]); break;
        default: break;
        }
        if (saved.modes[ch] != Mode::Off) {
            brightness_[ch] = saved.brightness[ch];
            markDirty(ch);
        }
    }
    lastLighting_ = saved;
    lastStored_ = true;
    return true;
}
#endif
#ifdef FANARGB_LIGHT_C6
uint32_t ArgbController::policyChecksum(const PolicyStore& p) {
    uint32_t h=2166136261UL;const auto* b=reinterpret_cast<const uint8_t*>(&p);
    for(size_t i=0;i<offsetof(PolicyStore,crc);++i){h^=b[i];h*=16777619UL;}return h;
}
uint32_t ArgbController::spatialChecksum(const SpatialStore& p) {
    uint32_t h=2166136261UL;const auto* b=reinterpret_cast<const uint8_t*>(&p);
    for(size_t i=0;i<offsetof(SpatialStore,crc);++i){h^=b[i];h*=16777619UL;}return h;
}
void ArgbController::loadSceneSettings() {
    PolicyStore record{};lightpresence::Policy policy{};
    if(storage_.getBytesLength("pc-policy")==sizeof(record)&&
       storage_.getBytes("pc-policy",&record,sizeof(record))==sizeof(record)&&
       record.magic==0x50435031&&(record.version==1||record.version==2)&&record.enabled<=1&&record.waitAtBoot<=1&&
       record.hostEvents<=1&&record.restoreStream<=1&&(record.version==2||(!record.source&&!record.seconds))&&
       record.crc==policyChecksum(record)) {
        lightpresence::Policy loaded{bool(record.enabled),record.version==1?record.timeoutOrAddress:record.seconds*1000U,
            bool(record.waitAtBoot),bool(record.hostEvents),bool(record.restoreStream),
            lightpresence::Source(record.source),record.version==1?0U:record.timeoutOrAddress};
        if(lightpresence::valid(loaded))policy=loaded;
    }
    pcPresence_.configure(policy,millis());pcPresence_.begin(millis());
    spatial_=SpatialStore{};
    SpatialStore geometry{};
    if(storage_.getBytesLength("spatial3d")!=sizeof(geometry)||
       storage_.getBytes("spatial3d",&geometry,sizeof(geometry))!=sizeof(geometry)||
       geometry.magic!=spatial_.magic||geometry.version!=1||geometry.reserved||
       geometry.crc!=spatialChecksum(geometry)||!argbeffects::validSpatialDimensions(geometry.dimensions))return;
    const argbeffects::SpatialGeometry empty{};
    for(const auto& g:geometry.channels)
        if(g.kind?!argbeffects::validSpatialGeometry(g):memcmp(&g,&empty,sizeof(g)))return;
    spatial_=geometry;
}
bool ArgbController::setPcPolicy(const lightpresence::Policy& p) {
    if(!lightpresence::valid(p))return false;
    const auto& old=pcPolicy();
    if(p.enabled==old.enabled&&p.timeoutMs==old.timeoutMs&&p.waitAtBoot==old.waitAtBoot&&
       p.hostEvents==old.hostEvents&&p.restoreStream==old.restoreStream&&p.source==old.source&&p.address==old.address)return true;
    PolicyStore value{};value.enabled=p.enabled;value.timeoutOrAddress=p.timeoutMs;value.waitAtBoot=p.waitAtBoot;
    value.hostEvents=p.hostEvents;value.restoreStream=p.restoreStream;
    if(p.source!=lightpresence::Source::Light) {
        value.version=2;value.source=uint8_t(p.source);value.seconds=p.timeoutMs/1000U;value.timeoutOrAddress=p.address;
    }
    value.crc=policyChecksum(value);
    if(storage_.putBytes("pc-policy",&value,sizeof(value))!=sizeof(value))return false;
    pcPresence_.configure(p,millis());
    if(pcPresence_.paused()&&identifyChannel_<board::kChannelCount)cancelIdentification(identifyChannel_);
    for(uint8_t ch=0;ch<board::kChannelCount;++ch)markDirty(ch);
    return true;
}
void ArgbController::pcHostState(lightpresence::HostState state,uint32_t nowMs) {
    // AWAKE renews presence before update() can observe an elapsed timeout.
    if(pcPresence_.state(nowMs)==lightpresence::State::Absent&&identifyChannel_<board::kChannelCount)
        cancelIdentification(identifyChannel_);
    pcPresence_.host(state,nowMs);
    if(pcPresence_.paused()&&identifyChannel_<board::kChannelCount)cancelIdentification(identifyChannel_);
    for(uint8_t ch=0;ch<board::kChannelCount;++ch)markDirty(ch);
}
const argbeffects::SpatialGeometry& ArgbController::spatialGeometry(uint8_t ch) const {
    static const argbeffects::SpatialGeometry empty{};
    return ch<board::kChannelCount?spatial_.channels[ch]:empty;
}
bool ArgbController::configureSpatialBox(uint16_t x,uint16_t y,uint16_t z) {
    const uint16_t dimensions[3]={x,y,z};
    if(!argbeffects::validSpatialDimensions(dimensions))return false;
    if(!memcmp(spatial_.dimensions,dimensions,sizeof(dimensions)))return true;
    auto next=spatial_;memcpy(next.dimensions,dimensions,sizeof(dimensions));next.crc=spatialChecksum(next);
    if(storage_.putBytes("spatial3d",&next,sizeof(next))!=sizeof(next))return false;
    spatial_=next;for(uint8_t ch=0;ch<board::kChannelCount;++ch)markDirty(ch);return true;
}
bool ArgbController::configureSpatialGeometry(uint8_t ch,const argbeffects::SpatialGeometry& geometry) {
    if(ch>=board::kChannelCount||!pinmap::argbEnabled(ch)||!argbeffects::validSpatialGeometry(geometry))return false;
    if(!memcmp(&spatial_.channels[ch],&geometry,sizeof(geometry)))return true;
    auto next=spatial_;next.channels[ch]=geometry;next.crc=spatialChecksum(next);
    if(storage_.putBytes("spatial3d",&next,sizeof(next))!=sizeof(next))return false;
    spatial_=next;markDirty(ch);return true;
}
ArgbController::SpatialApplyResult ArgbController::configureSpatialLayout(
        uint32_t revision,const uint16_t* dimensions,const argbeffects::SpatialGeometry* channels) {
    if(revision!=spatialRevision())return SpatialApplyResult::Conflict;
    if(!argbeffects::validSpatialDimensions(dimensions)||!channels)return SpatialApplyResult::Invalid;
    const argbeffects::SpatialGeometry empty{};
    for(uint8_t ch=0;ch<board::kChannelCount;++ch) {
        const auto& g=channels[ch];
        if(g.kind?!argbeffects::validSpatialGeometry(g):memcmp(&g,&empty,sizeof(g)))return SpatialApplyResult::Invalid;
        if(!pinmap::argbEnabled(ch)&&memcmp(&g,&spatial_.channels[ch],sizeof(g)))return SpatialApplyResult::Invalid;
        // Removing an active group's coordinate system would invalidate its scene.
        const auto owner=groupOwner_[ch];
        if(!g.kind&&owner&&argbeffects::spatial3D(groups_[owner-1].layout))return SpatialApplyResult::Invalid;
    }
    auto next=spatial_;
    memcpy(next.dimensions,dimensions,sizeof(next.dimensions));
    memcpy(next.channels,channels,sizeof(next.channels));
    next.crc=spatialChecksum(next);
    if(!memcmp(next.dimensions,spatial_.dimensions,sizeof(next.dimensions))&&
       !memcmp(next.channels,spatial_.channels,sizeof(next.channels)))return SpatialApplyResult::Saved;
    if(next.crc==revision)return SpatialApplyResult::Invalid; // changed content must have a different CAS token
    // One NVS blob commit precedes every runtime change. No partial layout is exposed.
    if(storage_.putBytes("spatial3d",&next,sizeof(next))!=sizeof(next))return SpatialApplyResult::StorageError;
    spatial_=next;
    for(uint8_t ch=0;ch<board::kChannelCount;++ch)markDirty(ch);
    return SpatialApplyResult::Saved;
}
bool ArgbController::restoreExternal(uint8_t ch) {
    if(ch>=board::kChannelCount||!pinmap::argbEnabled(ch)||modes_[ch]!=Mode::External)return false;
    if(!pcPolicy().restoreStream)return setOff(ch,false);
    const bool wasRestoring=restoringLast_;restoringLast_=true;
    const auto& last=lastLighting_;
    const uint8_t owner=last.owners[ch];
    bool restored=false;
    if(owner&&owner<=board::kChannelCount&&last.modes[ch]==Mode::Effect) {
        const auto& saved=last.groups[owner-1];
        bool member=false;
        for(uint8_t i=0;i<saved.count&&i<board::kChannelCount;++i)member|=saved.channels[i]==ch+1;
        if(member&&argbeffects::validGroup(saved)&&
           (!argbeffects::spatial3D(saved.layout)||argbeffects::validSpatialGeometry(spatial_.channels[ch]))) {
            // Restore only this expired member. Other live stream owners stay untouched.
            groups_[owner-1]=saved;groupOwner_[ch]=owner;modes_[ch]=Mode::Effect;
            fadeDuration_[ch]=0;fadeArmed_[ch]=false;drawGroup(ch,millis());restored=true;
        }
    } else switch(last.modes[ch]) {
        case Mode::Solid:restored=setSolid(ch,last.colors[ch].r,last.colors[ch].g,last.colors[ch].b);break;
        case Mode::Rainbow:restored=setRainbow(ch);break;
        case Mode::Effect:restored=setEffect(ch,last.effects[ch]);break;
        case Mode::Reactive:restored=setReactive(ch,last.reactive[ch]);break;
        case Mode::Audio:restored=setAudio(ch,last.audio[ch]);break;
        default:restored=setOff(ch,false);break;
    }
    if(!restored)setOff(ch,false);
    if(modes_[ch]!=Mode::Off)brightness_[ch]=last.brightness[ch];
    restoringLast_=wasRestoring;markDirty(ch);return restored;
}
#endif
uint32_t ArgbController::groupChecksum(const GroupStore& record) {
    uint32_t hash=2166136261UL;
    const auto* p=reinterpret_cast<const uint8_t*>(&record);
    for(size_t i=0;i<offsetof(GroupStore,crc);++i) {hash^=p[i];hash*=16777619UL;}
    return hash;
}
uint32_t ArgbController::legacyGroupChecksum(const LegacyGroupStore& record) {
    uint32_t hash=2166136261UL;
    const auto* p=reinterpret_cast<const uint8_t*>(&record);
    for(size_t i=0;i<offsetof(LegacyGroupStore,crc);++i) {hash^=p[i];hash*=16777619UL;}
    return hash;
}
const argbeffects::Group& ArgbController::group(uint8_t slot) const {
    static const argbeffects::Group empty={};
    return slot>=1&&slot<=board::kChannelCount?groups_[slot-1]:empty;
}
bool ArgbController::groupBoot(uint8_t slot) const {
    return slot>=1&&slot<=board::kChannelCount&&(savedGroups_.boot&(1U<<(slot-1)));
}
uint8_t ArgbController::groupActiveMask(uint8_t slot) const {
    uint8_t mask=0;
    if(!slot||slot>board::kChannelCount) return 0;
    for(uint8_t ch=0;ch<board::kChannelCount;++ch) if(groupOwner_[ch]==slot) mask|=1U<<ch;
    return mask;
}
void ArgbController::drawGroup(uint8_t ch,uint32_t nowMs) {
    uint16_t counts[board::kChannelCount]={};
    for(uint8_t i=0;i<board::kChannelCount;++i) counts[i]=pixelCount(i);
    const uint8_t slot=groupOwner_[ch]-1;
    auto g=groups_[slot];
    if(gameActive_[slot])g.scene=gameScenes_[slot];
#ifdef FANARGB_LIGHT_C6
    argbeffects::FanGeometry fans[board::kChannelCount]={};
    fans[ch]=fanGeometry(ch);
    argbeffects::renderGroup(g,counts,ch+1,nowMs,frame_[ch],fans,spatial_.channels,spatial_.dimensions);
#else
    argbeffects::renderGroup(g,counts,ch+1,nowMs,frame_[ch]);
#endif
    markDirty(ch);
}
bool ArgbController::setGroup(uint8_t slot,const argbeffects::Group& request,uint16_t fadeMs) {
    if(!slot||slot>board::kChannelCount||fadeMs>10000||!argbeffects::validGroup(request)) return false;
    const auto g=request;
    uint8_t mask=0;
    for(uint8_t i=0;i<g.count;++i) {
        const uint8_t ch=g.channels[i]-1;
        if(!pinmap::argbEnabled(ch)||(groupOwner_[ch]&&groupOwner_[ch]!=slot)) return false;
#ifdef FANARGB_LIGHT_C6
        if(argbeffects::spatial3D(g.layout)&&!argbeffects::validSpatialGeometry(spatial_.channels[ch]))return false;
#endif
        mask|=1U<<ch;
    }
    const uint32_t now=millis();
    gameActive_[slot-1]=false;
    for(uint8_t ch=0;ch<board::kChannelCount;++ch) {
        if(groupOwner_[ch]==slot&&!(mask&(1U<<ch))) {startFade(ch,fadeMs,now);fadeArmed_[ch]=fadeMs!=0;setOff(ch);}
        if(mask&(1U<<ch)) {
            startFade(ch,fadeMs,now);
            // Keep independent FX drafts separate from grouped scenes.
            modes_[ch]=Mode::Effect;brightness_[ch]=g.scene.brightness;groupOwner_[ch]=slot;
        }
    }
    groups_[slot-1]=g;
    for(uint8_t ch=0;ch<board::kChannelCount;++ch) if(groupOwner_[ch]==slot) drawGroup(ch,now);
#ifdef FANARGB_LIGHT_C6
    rememberGroup(slot);
#endif
    return true;
}
bool ArgbController::stopGroup(uint8_t slot) {
    if(!slot||slot>board::kChannelCount) return false;
    gameActive_[slot-1]=false;
    for(uint8_t ch=0;ch<board::kChannelCount;++ch) if(groupOwner_[ch]==slot) {
        fadeDuration_[ch]=0;setOff(ch);
    }
#ifdef FANARGB_LIGHT_C6
    // Also forget group members currently owned by a temporary external stream.
    if (!restoringLast_) for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        if (lastLighting_.owners[ch] == slot) {
            lastLighting_.owners[ch] = 0;
            lastLighting_.modes[ch] = Mode::Off;
            scheduleLastLighting();
        }
#endif
    return true;
}
bool ArgbController::saveGroup(uint8_t slot,bool boot) {
    if(!slot||slot>board::kChannelCount||!argbeffects::validGroup(groups_[slot-1])) return false;
    GroupStore next=savedGroups_;
    next.magic=kGroupMagic; next.groups[slot-1]=groups_[slot-1];
    if(boot) next.boot|=1U<<(slot-1);
    else next.boot&=static_cast<uint8_t>(~(1U<<(slot-1)));
    uint8_t used=0;
    for(uint8_t j=0;j<board::kChannelCount;++j) {
        if(!(next.boot&(1U<<j))) continue;
        const auto& g=next.groups[j];
        if(!argbeffects::validGroup(g)) return false;
        for(uint8_t i=0;i<g.count;++i) {
            const uint8_t ch=g.channels[i]-1;
            if(!pinmap::argbEnabled(ch)||(used&(1U<<ch))) return false;
            used|=1U<<ch;
        }
    }
    next.crc=groupChecksum(next);
    if(!memcmp(&next,&savedGroups_,sizeof(next))) return true;
    if(storage_.putBytes("groups",&next,sizeof(next))!=sizeof(next)) return false;
    savedGroups_=next;return true;
}
bool ArgbController::fullGroupActive(uint8_t slot) const {
    if(!slot||slot>board::kChannelCount||!argbeffects::validGroup(groups_[slot-1]))return false;
    const auto& g=groups_[slot-1];
    uint8_t mask=0;for(uint8_t i=0;i<g.count;++i)mask|=1U<<(g.channels[i]-1);
    return groupActiveMask(slot)==mask;
}
bool ArgbController::setGameScene(uint8_t slot,const argbeffects::Scene& scene,uint32_t now) {
    if(!fullGroupActive(slot)||!argbeffects::valid(scene))return false;
    const uint8_t index=slot-1;
    if(gameActive_[index]&&!memcmp(&gameScenes_[index],&scene,sizeof(scene))) {
        gameRefresh_[index]=now;return true;
    }
    gameScenes_[index]=scene;gameActive_[index]=true;gameRefresh_[index]=now;
    for(uint8_t ch=0;ch<board::kChannelCount;++ch)if(groupOwner_[ch]==slot) {
        startFade(ch,350,now);brightness_[ch]=scene.brightness;drawGroup(ch,now);
    }
    return true;
}
bool ArgbController::keepGameScene(uint8_t slot,uint32_t now) {
    if(!fullGroupActive(slot)||!gameActive_[slot-1]||now-gameRefresh_[slot-1]>8000U)return false;
    gameRefresh_[slot-1]=now;return true;
}
bool ArgbController::clearGameScene(uint8_t slot,uint32_t now) {
    if(!slot||slot>board::kChannelCount)return false;
    if(!gameActive_[slot-1])return true;
    gameActive_[slot-1]=false;
    for(uint8_t ch=0;ch<board::kChannelCount;++ch)if(groupOwner_[ch]==slot) {
        startFade(ch,500,now);brightness_[ch]=groups_[slot-1].scene.brightness;drawGroup(ch,now);
    }
    return true;
}
void ArgbController::startFade(uint8_t ch,uint16_t duration,uint32_t now) {
    fadeArmed_[ch]=false;
    if(!duration) {fadeDuration_[ch]=0;return;}
    for(uint16_t i=0;i<pixelCount(ch)*3U;++i) {
        const uint8_t target=static_cast<uint16_t>(frame_[ch][i])*brightness_[ch]/255U;
        fadeFrom_[ch][i]=fadeDuration_[ch]?argbeffects::blend(fadeFrom_[ch][i],target,fadeWeight_[ch]):target;
    }
    fadeStart_[ch]=now;fadeDuration_[ch]=duration;fadeWeight_[ch]=0;markDirty(ch);
}
void ArgbController::transitionAll(uint16_t duration) {transitionMask(255,duration);}
void ArgbController::transitionMask(uint8_t mask,uint16_t duration) {
    const uint32_t now=millis();
    for(uint8_t ch=0;ch<board::kChannelCount;++ch)
        if(pinmap::argbEnabled(ch)&&(mask&(1U<<ch))) {
            startFade(ch,duration,now);fadeArmed_[ch]=duration!=0;
        }
}
void ArgbController::setLightingEnabled(bool enabled) {
    if(lightingEnabled_==enabled)return;
    lightingEnabled_=enabled;
    for(uint8_t ch=0;ch<board::kChannelCount;++ch)markDirty(ch);
}
void ArgbController::setPcStandby(bool paused) {
    if(pcStandby_==paused)return;
    pcStandby_=paused;
    for(uint8_t ch=0;ch<board::kChannelCount;++ch)markDirty(ch);
}
#ifdef FANARGB_LIGHT_C6
void ArgbController::pcHeartbeat(uint32_t nowMs,lightpresence::Signal signal) {
    if(!pcPresence_.accepts(signal))return;
    // A packet can arrive before update() observes an elapsed timeout.
    const bool wasAbsent=pcPresence_.state(nowMs)==lightpresence::State::Absent;
    if(wasAbsent && identifyChannel_<board::kChannelCount) cancelIdentification(identifyChannel_);
    pcPresence_.heartbeat(nowMs,signal);
    if(wasAbsent)
        for(uint8_t ch=0;ch<board::kChannelCount;++ch)markDirty(ch);
}
#endif
void ArgbController::markDirty(uint8_t ch) {
    if (pinmap::argbEnabled(ch)) dirty_[ch] = true;
}
bool ArgbController::identify(uint8_t ch, uint32_t nowMs) {
#ifdef FANARGB_LIGHT_C6
    if(pcStandby_ || pcPresence_.state(nowMs)==lightpresence::State::Absent) return false;
#endif
    if (!pinmap::argbEnabled(ch) || !pixelCount(ch)) return false;
    if (identifyChannel_ < board::kChannelCount) markDirty(identifyChannel_);
    identifyChannel_ = ch;
    identifyStartMs_ = nowMs;
    identifyOn_ = true;
    identifyFirstPixel_ = false;
    markDirty(ch);
    return true;
}
void ArgbController::cancelIdentification(uint8_t ch) {
    if (ch >= board::kChannelCount || identifyChannel_ != ch) return;
    identifyChannel_ = board::kChannelCount;
    identifyOn_ = identifyFirstPixel_ = false;
    markDirty(ch);
}
bool ArgbController::setFirstPixelCalibration(uint8_t ch, bool enabled, uint32_t nowMs) {
    if (!pinmap::argbEnabled(ch) || !pixelCount(ch)) return false;
    if (!enabled) {
        // Idempotent stop; a delayed STOP for another channel cannot cancel a new test.
        if (identifyFirstPixel_) cancelIdentification(ch);
        return true;
    }
    if (!lightingOutputEnabled() || !identify(ch, nowMs)) return false;
    identifyFirstPixel_ = true;
    return true;
}
void ArgbController::setSafetyWarning(uint8_t ch, uint8_t code) {
    if (!pinmap::argbEnabled(ch) || code > 3 || safetyWarnings_[ch] == code) return;
    safetyWarnings_[ch] = code;
    markDirty(ch);
}
uint8_t ArgbController::safetyWarning(uint8_t ch) const {
    return ch < board::kChannelCount ? safetyWarnings_[ch] : 0;
}
ArgbController::Rgb ArgbController::effectiveColor(uint8_t ch, uint16_t pixel) const {
#ifdef FANARGB_LIGHT_C6
    if(pcPresence_.paused()) return Rgb();
#endif
    // A non-destructive override on only the first three LEDs: original scene
    // buffers remain intact and can immediately resume when the fault clears.
    if (safetyWarnings_[ch] && warningOn_ && pixel < 3U) {
        if (safetyWarnings_[ch] == 1) return Rgb(255, 95, 0);   // missing sensor
        if (safetyWarnings_[ch] == 2) return Rgb(255, 0, 0);    // thermal
        return Rgb(255, 0, 120);                                // TACH / stall
    }
    if (!lightingOutputEnabled()) return Rgb();
    if (ch == identifyChannel_) {
        // render() reverses logical indices; select physical DIN pixel zero
        // even when the configured strip direction is reversed.
        const bool first = reversed_[ch] ? pixel + 1U == pixelCount(ch) : pixel == 0;
        return identifyOn_ && (!identifyFirstPixel_ || first) ? Rgb(255,255,255) : Rgb();
    }
    const uint16_t index = pixel * 3U;
    if(fadeDuration_[ch]) {
        uint8_t rgb[3];
        for(uint8_t k=0;k<3;++k) {
            const uint8_t target=static_cast<uint16_t>(frame_[ch][index+k])*brightness_[ch]/255U;
            rgb[k]=argbeffects::blend(fadeFrom_[ch][index+k],target,fadeWeight_[ch]);
        }
        return Rgb(rgb[0],rgb[1],rgb[2]);
    }
    return Rgb(frame_[ch][index], frame_[ch][index + 1], frame_[ch][index + 2]);
}
uint8_t ArgbController::effectiveBrightness(uint8_t ch, uint16_t pixel) const {
#ifdef FANARGB_LIGHT_C6
    if(pcPresence_.paused()) return 0;
#endif
    // Even an intentionally-off zone can warn. Limit indicator brightness,
    // and apply the SAME global power budget as the underlying RGB scene.
    if (safetyWarnings_[ch] && warningOn_ && pixel < 3U) return 64;
    if (!lightingOutputEnabled()) return 0;
    if (ch == identifyChannel_) return 64; // still subject to global power budget
    return fadeDuration_[ch]?255:brightness_[ch];
}
ArgbController::Rgb ArgbController::renderedColor(uint8_t ch, uint16_t pixel,
                                                 uint16_t scale) const {
    const Rgb color = effectiveColor(ch, pixel);
    const uint32_t multiplier = static_cast<uint32_t>(effectiveBrightness(ch, pixel)) * scale;
    return Rgb(static_cast<uint32_t>(color.r) * multiplier / (255U * 255U),
               static_cast<uint32_t>(color.g) * multiplier / (255U * 255U),
               static_cast<uint32_t>(color.b) * multiplier / (255U * 255U));
}

uint32_t ArgbController::estimatedFullCurrent() const {
    uint32_t total = 0;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        const uint16_t count = strips_[ch].numPixels();
        total += count; // ~1 mA idle per pixel (estimate, depends on LED model)
        for (uint16_t i = 0; i < count; ++i) {
            const Rgb color = effectiveColor(ch, i);
            const uint32_t channels = static_cast<uint32_t>(color.r) + color.g + color.b;
            total += channels * effectiveBrightness(ch, i) * 20U / (255U * 255U);
        }
    }
    return total;
}
uint32_t ArgbController::estimatedLimitedCurrent() const {
    // Estimate only; this is not a measurement or a substitute for a fuse.
    uint32_t baseline = 0;
    if (board::kLc25) {
        uint64_t latched = 0;
        for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
            baseline += strips_[ch].numPixels();
            latched += latchedColorUnits_[ch];
        }
        // Report transmitted bytes, not a new scene still awaiting show().
        return baseline + static_cast<uint32_t>((latched * 20U + 254U) / 255U);
    }
    uint64_t weightedColor = 0;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        const uint16_t count = strips_[ch].numPixels();
        baseline += count;
        for (uint16_t i = 0; i < count; ++i) {
            const Rgb color = effectiveColor(ch, i);
            weightedColor += static_cast<uint64_t>(color.r + color.g + color.b) *
                             effectiveBrightness(ch, i) * 20U;
        }
    }
    return baseline + static_cast<uint32_t>(weightedColor * lastScale_ /
        (255ULL * 255ULL * 255ULL));
}
#ifdef FANARGB_LIGHT_C6_STRIP_RMT
bool ArgbController::showStrip(uint8_t ch) {
    if (c6pixel::halted) return false;
    const size_t bytes = strips_[ch].numPixels() * 3U;
    if (!bytes) return true;
    // Reuse one buffer across logical outputs. Adafruit remains the GRB buffer,
    // not the TX driver: its empty constructor never initializes the TX mutex.
    static rmt_symbol_word_t symbols[board::kMaxArgbPixelsPerFrame * 24U + 1U];
    const uint8_t* grb = strips_[ch].getPixels();
    for (size_t i = 0; i < bytes; ++i) c6pixel::encodeByte(grb[i], symbols + 8U * i);
    c6pixel::encodeLatch(symbols[8U * bytes]);
    // 28.8 us/pixel plus 320 us reset; allow scheduler headroom even at 170 px.
    const int timeoutMs = 4 + (bytes * 8U * 12U + 9999U) / 10000U;
    const auto result = c6pixel::transmit(pinmap::argbPin(ch), symbols, 8U * bytes + 1U, timeoutMs);
    stripTxAt_[ch] = millis();
    stripTxFailed_[ch] = result.error != ESP_OK;
    return !stripTxFailed_[ch];
}
#endif

void ArgbController::render() {
#ifdef FANARGB_LIGHT_C6_STRIP_RMT
    if (c6pixel::halted) return;
#endif
    uint32_t baseline = 0;
    uint64_t requestedColor = 0;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        const uint16_t count = strips_[ch].numPixels();
        baseline += count;
        for (uint16_t i = 0; i < count; ++i) {
            const Rgb color = effectiveColor(ch, i);
            requestedColor += static_cast<uint64_t>(color.r + color.g + color.b) *
                              effectiveBrightness(ch, i) * 20U;
        }
    }
    const uint32_t allowance = powerLimitMa_ > baseline ? powerLimitMa_ - baseline : 0;
    // RequestedColor is in units of mA * 255 * 255 (RGB channels assume 20 mA max).
    const uint64_t desired = requestedColor;
    const uint64_t maxColor = static_cast<uint64_t>(allowance) * 255U * 255U;
    const uint16_t scale = desired > maxColor && desired
        ? static_cast<uint16_t>(maxColor * 255U / desired) : 255;
    if (lastScale_ != scale) {
        for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) markDirty(ch);
        lastScale_ = scale;
    }
    for (uint8_t n = 0; n < board::kChannelCount; ++n) {
        const uint8_t ch = (renderCursor_ + n) % board::kChannelCount;
        if (!pinmap::argbEnabled(ch) || !dirty_[ch]) continue;
#ifdef FANARGB_LIGHT_C6_STRIP_RMT
        if (stripTxFailed_[ch] && millis() - stripTxAt_[ch] < 250U) continue;
#endif
        dirty_[ch] = false;
        renderCursor_ = (ch + 1) % board::kChannelCount;
        const uint16_t count = strips_[ch].numPixels();
        uint32_t targetUnits = 0;
        uint32_t availableUnits = 0;
        if (board::kLc25) {
            uint32_t otherLatched = 0;
            for (uint8_t i = 0; i < board::kChannelCount; ++i)
                if (i != ch) otherLatched += latchedColorUnits_[i];
            const uint32_t maxUnits = allowance * 255U / 20U;
            availableUnits = maxUnits > otherLatched ? maxUnits - otherLatched : 0;
            for (uint16_t i = 0; i < count; ++i) {
                const Rgb color = renderedColor(ch, i, scale);
                targetUnits += static_cast<uint32_t>(color.r) + color.g + color.b;
            }
        }
        const bool capped = board::kLc25 && targetUnits > availableUnits;
        uint32_t emittedUnits = 0;
        for (uint16_t i = 0; i < count; ++i) {
            Rgb color = renderedColor(ch, i, scale);
            if (capped) {
                color.r = static_cast<uint64_t>(color.r) * availableUnits / targetUnits;
                color.g = static_cast<uint64_t>(color.g) * availableUnits / targetUnits;
                color.b = static_cast<uint64_t>(color.b) * availableUnits / targetUnits;
            }
            emittedUnits += static_cast<uint32_t>(color.r) + color.g + color.b;
            const uint16_t idx = reversed_[ch] ? count - i - 1 : i;
            strips_[ch].setPixelColor(idx, strips_[ch].Color(color.r,color.g,color.b));
        }
#ifdef FANARGB_LIGHT_C6_STRIP_RMT
        dirty_[ch] = !showStrip(ch);
#else
        strips_[ch].show();
#endif
        if (board::kLc25) {
            latchedColorUnits_[ch] = emittedUnits;
            // Retry after other strips release their old current allocation.
            // The round-robin cursor still advances on every transmission.
            if (capped) markDirty(ch);
        }
        break; // Give the control loop a chance to run between strip transfers.
    }
}

void ArgbController::dimLatchedOutput(uint32_t maxColorUnits) {
    uint64_t total = 0;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        total += latchedColorUnits_[ch];
    if (total <= maxColorUnits) return;
    // Configuration-only transition: monotonically reduce existing output
    // before publishing a smaller allowance. The scene buffers stay intact.
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        if (!latchedColorUnits_[ch]) continue;
        uint32_t emitted = 0;
        for (uint16_t i = 0; i < strips_[ch].numPixels(); ++i) {
            const uint32_t old = strips_[ch].getPixelColor(i);
            const uint8_t r = static_cast<uint64_t>((old >> 16) & 255U) * maxColorUnits / total;
            const uint8_t g = static_cast<uint64_t>((old >> 8) & 255U) * maxColorUnits / total;
            const uint8_t b = static_cast<uint64_t>(old & 255U) * maxColorUnits / total;
            emitted += static_cast<uint32_t>(r) + g + b;
            strips_[ch].setPixelColor(i, strips_[ch].Color(r,g,b));
        }
        strips_[ch].show();
        latchedColorUnits_[ch] = emitted;
        markDirty(ch);
    }
}

void ArgbController::drawSolid(uint8_t ch) {
    for (uint16_t i = 0; i < strips_[ch].numPixels(); ++i) {
        const uint16_t n = i * 3U;
        frame_[ch][n] = colors_[ch].r;
        frame_[ch][n+1] = colors_[ch].g;
        frame_[ch][n+2] = colors_[ch].b;
    }
    markDirty(ch);
    // LED output deferred to update() so fan control/serial input get priority.
}
bool ArgbController::solidColor(uint8_t ch, uint8_t& r,
                                uint8_t& g, uint8_t& b) const {
    if (!pinmap::argbEnabled(ch)) return false;
    r = colors_[ch].r; g = colors_[ch].g; b = colors_[ch].b;
    return true;
}

bool ArgbController::setSolid(uint8_t ch, uint8_t r, uint8_t g, uint8_t b) {
    if (!pinmap::argbEnabled(ch)) return false;
    if (modes_[ch] == Mode::External || modes_[ch] == Mode::Effect ||
        modes_[ch] == Mode::Reactive || modes_[ch] == Mode::Audio)
        brightness_[ch] = savedBrightness_[ch];
    detachGroup(ch);
    modes_[ch] = Mode::Solid;
    colors_[ch].r = r; colors_[ch].g = g; colors_[ch].b = b;
    drawSolid(ch);
#ifdef FANARGB_LIGHT_C6
    rememberChannel(ch);
#endif
    return true;
}
bool ArgbController::setOff(uint8_t ch, bool remember) {
#ifndef FANARGB_LIGHT_C6
    (void)remember;
#endif
    if (!pinmap::argbEnabled(ch)) return false;
    if (modes_[ch] == Mode::External || modes_[ch] == Mode::Effect ||
        modes_[ch] == Mode::Reactive || modes_[ch] == Mode::Audio)
        brightness_[ch] = savedBrightness_[ch];
    detachGroup(ch);
    modes_[ch] = Mode::Off;
    memset(frame_[ch], 0, sizeof(frame_[ch]));
    markDirty(ch);
#ifdef FANARGB_LIGHT_C6
    if (remember) rememberChannel(ch);
#endif
    // LED output deferred to update() so fan control/serial input get priority.
    return true;
}
bool ArgbController::setRainbow(uint8_t ch) {
    if (!pinmap::argbEnabled(ch)) return false;
    if (modes_[ch] == Mode::External || modes_[ch] == Mode::Effect ||
        modes_[ch] == Mode::Reactive || modes_[ch] == Mode::Audio)
        brightness_[ch] = savedBrightness_[ch];
    detachGroup(ch);
    modes_[ch] = Mode::Rainbow;
#ifdef FANARGB_LIGHT_C6
    rememberChannel(ch);
#endif
    return true;
}
bool ArgbController::setEffect(uint8_t ch, const argbeffects::Scene& config) {
    if (!pinmap::argbEnabled(ch) || !argbeffects::valid(config)) return false;
    detachGroup(ch);
    effects_[ch] = config;
    modes_[ch] = Mode::Effect;
    brightness_[ch] = config.brightness;
    argbeffects::render(config, strips_[ch].numPixels(), millis(), frame_[ch]);
    markDirty(ch);
#ifdef FANARGB_LIGHT_C6
    rememberChannel(ch);
#endif
    return true;
}
bool ArgbController::startEffect(uint8_t ch) {
    return ch < board::kChannelCount && setEffect(ch, effects_[ch]);
}
bool ArgbController::setEffectBoot(uint8_t ch, bool enabled) {
    if (!pinmap::argbEnabled(ch)) return false;
    if (!pinmap::argbEnabled(ch)) return false;
    bootEffects_[ch] = enabled;
    return true;
}
const argbeffects::Scene& ArgbController::effect(uint8_t ch) const {
    static const argbeffects::Scene factory = argbeffects::defaults();
    return ch < board::kChannelCount ? effects_[ch] : factory;
}
bool ArgbController::effectBoot(uint8_t ch) const {
    return ch < board::kChannelCount && bootEffects_[ch];
}
bool ArgbController::effectSaved(uint8_t ch) const {
    return ch < board::kChannelCount && bootEffects_[ch] == savedBootEffects_[ch] &&
           memcmp(&effects_[ch], &savedEffects_[ch], sizeof(effects_[ch])) == 0;
}
bool ArgbController::saveEffects(uint8_t target, bool boot) {
    const bool all = target == board::kChannelCount;
    if (!all && !pinmap::argbEnabled(target)) return false;
    EffectStore stored = {};
    stored.magic = kEffectMagic;
    stored.version = 1;
    bool changed = false;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        const bool selected = all || ch == target;
        stored.scenes[ch] = selected ? effects_[ch] : savedEffects_[ch];
        stored.boot[ch] = all ? bootEffects_[ch] : selected ? boot : savedBootEffects_[ch];
        if (selected && (stored.boot[ch] != savedBootEffects_[ch] ||
            memcmp(&effects_[ch], &savedEffects_[ch], sizeof(effects_[ch])))) changed = true;
    }
    if (changed) {
        stored.crc = effectChecksum(stored);
        if (storage_.putBytes("effects", &stored, sizeof(stored)) != sizeof(stored)) return false;
    }
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        if (!all && ch != target) continue;
        savedEffects_[ch] = effects_[ch];
        bootEffects_[ch] = savedBootEffects_[ch] = stored.boot[ch];
    }
    return true;
}
bool ArgbController::setAudio(uint8_t ch, const argbaudio::Config& cfg) {
    if (!pinmap::argbEnabled(ch) || !argbaudio::valid(cfg)) return false;
    detachGroup(ch);
    audio_[ch]=cfg;
    modes_[ch]=Mode::Audio;
    brightness_[ch]=cfg.brightness;
    drawAudio(ch,millis());
#ifdef FANARGB_LIGHT_C6
    rememberChannel(ch);
#endif
    return true;
}
bool ArgbController::startAudio(uint8_t ch) {
    return ch<board::kChannelCount && setAudio(ch,audio_[ch]);
}
bool ArgbController::setAudioBoot(uint8_t ch, bool enabled) {
    if (!pinmap::argbEnabled(ch)) return false;
    if (ch>=board::kChannelCount) return false;
    bootAudio_[ch]=enabled;
    return true;
}
const argbaudio::Config& ArgbController::audio(uint8_t ch) const {
    static const argbaudio::Config fallback=argbaudio::defaults();
    return ch<board::kChannelCount ? audio_[ch] : fallback;
}
bool ArgbController::audioBoot(uint8_t ch) const {
    return ch<board::kChannelCount && bootAudio_[ch];
}
void ArgbController::setAudioLevels(const argbaudio::Levels& levels,uint32_t nowMs) {
    audioLevels_=levels; audioStampMs_=nowMs; audioValid_=true;
}
bool ArgbController::audioFresh(uint32_t nowMs) const {
    return audioValid_ && nowMs-audioStampMs_<=argbaudio::kFreshMs;
}
void ArgbController::drawAudio(uint8_t ch,uint32_t nowMs) {
    argbaudio::render(audio_[ch],audioLevels_,audioFresh(nowMs),
                      strips_[ch].numPixels(),nowMs,frame_[ch]);
    markDirty(ch);
}
bool ArgbController::audioSaved(uint8_t ch) const {
    return ch < board::kChannelCount && bootAudio_[ch] == savedBootAudio_[ch] &&
           memcmp(&audio_[ch], &savedAudio_[ch], sizeof(audio_[ch])) == 0;
}
bool ArgbController::saveAudio(uint8_t target, bool boot) {
    const bool all = target == board::kChannelCount;
    if (!all && !pinmap::argbEnabled(target)) return false;
    AudioStore stored = {};
    stored.magic = kAudioMagic;
    stored.version = 1;
    bool changed = false;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        const bool selected = all || ch == target;
        stored.configs[ch] = selected ? audio_[ch] : savedAudio_[ch];
        stored.boot[ch] = all ? bootAudio_[ch] : selected ? boot : savedBootAudio_[ch];
        if (selected && (stored.boot[ch] != savedBootAudio_[ch] ||
            memcmp(&audio_[ch], &savedAudio_[ch], sizeof(audio_[ch])))) changed = true;
    }
    if (changed) {
        stored.crc = audioChecksum(stored);
        if (storage_.putBytes("audio", &stored, sizeof(stored)) != sizeof(stored)) return false;
    }
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        if (!all && ch != target) continue;
        savedAudio_[ch] = audio_[ch];
        bootAudio_[ch] = savedBootAudio_[ch] = stored.boot[ch];
    }
    return true;
}
bool ArgbController::setReactiveInput(uint8_t source, uint32_t value, uint32_t nowMs) {
    if (source == 0 || source > argbreaction::kMaxSource || value > argbreaction::kMaxValue)
        return false;
    inputs_[source].value = value;
    inputs_[source].stampMs = nowMs;
    inputs_[source].valid = true;
    return true;
}
void ArgbController::invalidateReactiveInput(uint8_t source) {
    if (source && source <= argbreaction::kMaxSource) inputs_[source].valid = false;
}
bool ArgbController::reactiveInput(uint8_t source, uint32_t nowMs, uint32_t& out) const {
    if (!source || source > argbreaction::kMaxSource ||
        !inputs_[source].valid || nowMs - inputs_[source].stampMs > argbreaction::kFreshMs)
        return false;
    out = inputs_[source].value;
    return true;
}
void ArgbController::drawReactive(uint8_t ch, uint32_t nowMs) {
    uint32_t value = 0;
    const auto& cfg = reactive_[ch];
    bool valid = reactiveInput(cfg.source, nowMs, value);
    if (!valid && cfg.fallback)
        valid = reactiveInput(cfg.fallback, nowMs, value);
    argbreaction::render(cfg, strips_[ch].numPixels(), nowMs, value, valid, frame_[ch]);
    markDirty(ch);
}
bool ArgbController::setReactive(uint8_t ch, const argbreaction::Config& cfg) {
    if (!pinmap::argbEnabled(ch) || !argbreaction::valid(cfg)) return false;
    detachGroup(ch);
    reactive_[ch] = cfg;
    modes_[ch] = Mode::Reactive;
    brightness_[ch] = cfg.scene.brightness;
    drawReactive(ch, millis());
#ifdef FANARGB_LIGHT_C6
    rememberChannel(ch);
#endif
    return true;
}
bool ArgbController::startReactive(uint8_t ch) {
    return ch < board::kChannelCount && setReactive(ch, reactive_[ch]);
}
bool ArgbController::setReactiveBoot(uint8_t ch, bool enabled) {
    if (!pinmap::argbEnabled(ch)) return false;
    if (!pinmap::argbEnabled(ch)) return false;
    bootReactive_[ch] = enabled;
    return true;
}
const argbreaction::Config& ArgbController::reactive(uint8_t ch) const {
    static const argbreaction::Config factory = argbreaction::defaults();
    return ch < board::kChannelCount ? reactive_[ch] : factory;
}
bool ArgbController::reactiveBoot(uint8_t ch) const {
    return ch < board::kChannelCount && bootReactive_[ch];
}
bool ArgbController::reactiveActive() const {
    for (uint8_t ch=0; ch<board::kChannelCount; ++ch)
        if (modes_[ch] == Mode::Reactive) return true;
    return false;
}
bool ArgbController::reactiveSaved(uint8_t ch) const {
    return ch < board::kChannelCount && bootReactive_[ch] == savedBootReactive_[ch] &&
           memcmp(&reactive_[ch], &savedReactive_[ch], sizeof(reactive_[ch])) == 0;
}
bool ArgbController::saveReactive(uint8_t target, bool boot) {
    const bool all = target == board::kChannelCount;
    if (!all && !pinmap::argbEnabled(target)) return false;
    ReactiveStore stored = {};
    stored.magic = kReactiveMagic;
    stored.version = 1;
    bool changed = false;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        const bool selected = all || ch == target;
        stored.scenes[ch] = selected ? reactive_[ch] : savedReactive_[ch];
        stored.boot[ch] = all ? bootReactive_[ch] : selected ? boot : savedBootReactive_[ch];
        if (selected && (stored.boot[ch] != savedBootReactive_[ch] ||
            memcmp(&reactive_[ch], &savedReactive_[ch], sizeof(reactive_[ch])))) changed = true;
    }
    if (changed) {
        stored.crc = reactiveChecksum(stored);
        if (storage_.putBytes("reactive", &stored, sizeof(stored)) != sizeof(stored)) return false;
    }
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        if (!all && ch != target) continue;
        savedReactive_[ch] = reactive_[ch];
        bootReactive_[ch] = savedBootReactive_[ch] = stored.boot[ch];
    }
    return true;
}
bool ArgbController::setPixels(uint8_t ch, const uint8_t* rgb, uint16_t count) {
    if (!pinmap::argbEnabled(ch) || !rgb || !count ||
        count > board::kMaxArgbPixelsPerFrame || count > strips_[ch].numPixels()) return false;
    if (modes_[ch] != Mode::External) brightness_[ch]=255;
    fadeArmed_[ch]=false;fadeDuration_[ch]=0;
    detachGroup(ch);
    modes_[ch] = Mode::External;
    lastExternalFrameMs_[ch] = millis();
    memcpy(frame_[ch], rgb, count * 3U);
    memset(frame_[ch] + count * 3U, 0, (strips_[ch].numPixels() - count) * 3U);
    markDirty(ch);
#ifdef FANARGB_LIGHT_C6
    // USB and direct LAN receivers call only after frame/session/lease checks.
    // Rejected or disabled traffic, queries and MQTT cannot renew this lease.
    // USB-specific modes are renewed by the validated USB receiver below its parser.
    if(pcPolicy().source==lightpresence::Source::Light)pcHeartbeat(lastExternalFrameMs_[ch]);
#endif
    // LED output deferred to update() so fan control/serial input get priority.
    return true;
}
bool ArgbController::configureStrip(uint8_t ch, uint16_t count, bool reversed) {
    if (!pinmap::argbEnabled(ch)) return false;
    return configureStripAndBudget(ch, count, reversed, powerLimitMa_);
}
bool ArgbController::configureStripAndBudget(uint8_t ch, uint16_t count,
                                             bool reversed, uint16_t budgetMa) {
    if (!pinmap::argbEnabled(ch) || count == 0 ||
        count > board::kMaxArgbPixelsPerFrame ||
        budgetMa < 100 || budgetMa > board::kMaxArgbPowerBudgetMa) return false;
    uint32_t idleBaselineMa = count;
    for (uint8_t i = 0; i < board::kChannelCount; ++i)
        if (i != ch) idleBaselineMa += strips_[i].numPixels();
    if (budgetMa < idleBaselineMa) return false;

    const bool geometryChanged = strips_[ch].numPixels() != count ||
                                 reversed_[ch] != reversed;
    const bool budgetChanged = powerLimitMa_ != budgetMa;
    if (!geometryChanged && !budgetChanged) return true; // preserve scene; no flash wear

    Config config = {};
    config.magic = kArgbMagic;
    config.budgetMa = budgetMa;
    for (uint8_t i = 0; i < board::kChannelCount; ++i) {
        // An inactive N16R8 ARGB2 has zero runtime pixels, but the
        // persisted NVS geometry schema requires nonzero slot counts.
        config.counts[i] = !pinmap::argbEnabled(i) ? board::kArgbLedCounts[i] :
            (i == ch) ? count : strips_[i].numPixels();
        config.reversed[i] = (i == ch) ? reversed : reversed_[i];
    }
    config.crc = checksum(config);
#ifdef FANARGB_LIGHT_C6
    // Invalidate the old split before publishing a different strip count.
    // If the following Config write fails, the old count remains valid with
    // all LEDs on the outer ring; a stale split can never return after A-B-A.
    if (strips_[ch].numPixels()!=count && !storeFanLeds(ch,{})) return false;
#endif
    if (storage_.putBytes("config", &config, sizeof(config)) != sizeof(config))
        return false; // count, reversal and budget remain unchanged

    if (board::kLc25) {
        // Increases may precede a larger idle baseline. Decreases become
        // active only after all retained output fits the new allowance.
        if (budgetMa > powerLimitMa_) powerLimitMa_ = budgetMa;
        if (geometryChanged) {
            // Address the old full length before resize, so truncated pixels
            // cannot keep a bright frame that is no longer accounted for.
            strips_[ch].clear();
            strips_[ch].show();
            latchedColorUnits_[ch] = 0;
        }
        dimLatchedOutput((budgetMa - idleBaselineMa) * 255U / 20U);
    }
    if (geometryChanged) {
        detachGroup(ch);fadeDuration_[ch]=0;
        strips_[ch].updateLength(count);
        reversed_[ch] = reversed;
        memset(frame_[ch], 0, sizeof(frame_[ch]));
        modes_[ch] = Mode::Off;
        markDirty(ch);
        if (board::kLc25) {
            strips_[ch].clear();
            strips_[ch].show();
        }
    }
    if (budgetChanged) {
        powerLimitMa_ = budgetMa;
        for (uint8_t i = 0; i < board::kChannelCount; ++i) markDirty(i);
    }
    return true;
}
bool ArgbController::setPowerBudget(uint16_t ma) {
#ifdef FANARGB_LIGHT_C6
    uint32_t idleMa = 0;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) idleMa += strips_[ch].numPixels();
    if (ma < 100 || ma < idleMa || ma > board::kMaxArgbPowerBudgetMa) return false;
    if (ma == powerLimitMa_) return true;
    Config config = {};
    if (!readGeometry(config)) {
        config = {};
        config.magic = kArgbMagic;
        for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) config.counts[ch] = board::kArgbLedCounts[ch];
    }
    config.budgetMa = ma;
    config.crc = checksum(config);
    if (storage_.putBytes("config", &config, sizeof(config)) != sizeof(config)) return false;
    powerLimitMa_ = ma;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) markDirty(ch);
    return true;
#else
    return configureStripAndBudget(0, strips_[0].numPixels(), reversed_[0], ma);
#endif
}
bool ArgbController::isReversed(uint8_t ch) const { return ch < board::kChannelCount && reversed_[ch]; }
uint16_t ArgbController::pixelCount(uint8_t ch) const { return ch < board::kChannelCount ? strips_[ch].numPixels() : 0; }
bool ArgbController::setRuntimeBrightness(uint8_t ch,uint8_t value) {
    if(!pinmap::argbEnabled(ch)||groupOwner_[ch])return false;
    if(modes_[ch]==Mode::External||modes_[ch]==Mode::Reactive||modes_[ch]==Mode::Audio)return false;
    if(modes_[ch]==Mode::Effect)effects_[ch].brightness=value;
    brightness_[ch]=value;markDirty(ch);
#ifdef FANARGB_LIGHT_C6
    if (modes_[ch] != Mode::Off) rememberChannel(ch);
#endif
    return true;
}
bool ArgbController::setBrightness(uint8_t ch, uint8_t value) {
    if (!pinmap::argbEnabled(ch)) return false;
    if (!pinmap::argbEnabled(ch)) return false;
    if (savedBrightness_[ch] != value) {
        BrightnessConfig updated = {};
        updated.magic = kBrightnessMagic;
        for (uint8_t i = 0; i < board::kChannelCount; ++i)
            updated.levels[i] = savedBrightness_[i];
        updated.levels[ch] = value;
        updated.crc = brightnessChecksum(updated);
        // NVS failure cannot claim success or alter RAM; raw RGB frames
        // never trigger these writes, avoiding flash wear.
        if (storage_.putBytes("brightness", &updated, sizeof(updated)) != sizeof(updated))
            return false;
        savedBrightness_[ch] = value;
    }
    brightness_[ch] = value;
    markDirty(ch);
#ifdef FANARGB_LIGHT_C6
    if (modes_[ch] != Mode::Off) rememberChannel(ch);
#endif
    // LED output deferred to update() so fan control/serial input get priority.
    return true;
}
ArgbController::Mode ArgbController::getMode(uint8_t ch) const { return ch < board::kChannelCount ? modes_[ch] : Mode::Off; }
uint8_t ArgbController::getBrightness(uint8_t ch) const { return ch < board::kChannelCount ? brightness_[ch] : 0; }
uint8_t ArgbController::getStoredBrightness(uint8_t ch) const {
    return ch < board::kChannelCount ? savedBrightness_[ch] : 0;
}
void ArgbController::update(uint32_t nowMs) {
#ifdef FANARGB_LIGHT_C6
    const bool wasAbsent=pcPresence_.paused();
    pcPresence_.poll(nowMs);
    if(!wasAbsent && pcPresence_.paused()) {
        // Volatile output gating does not modify scene state or other gates.
        if(identifyChannel_<board::kChannelCount) cancelIdentification(identifyChannel_);
        for(uint8_t ch=0;ch<board::kChannelCount;++ch)markDirty(ch);
    }
    if (lastDirty_ && nowMs - lastChangeAt_ >= kLastSaveDelayMs) flushLastLighting();
#endif
    if (identifyChannel_ < board::kChannelCount) {
        const uint8_t ch = identifyChannel_;
        const uint32_t elapsed = nowMs - identifyStartMs_;
        if (elapsed >= (identifyFirstPixel_ ? 60000U : 1500U)) {
            identifyChannel_ = board::kChannelCount;
            identifyOn_ = identifyFirstPixel_ = false;
            markDirty(ch);
        } else {
            const bool on = identifyFirstPixel_ || (elapsed / 250U) % 2U == 0;
            if (on != identifyOn_) {
                identifyOn_ = on;
                markDirty(ch);
            }
        }
    }
    for(uint8_t slot=1;slot<=board::kChannelCount;++slot)
        if(gameActive_[slot-1]&&(nowMs-gameRefresh_[slot-1]>8000U||!fullGroupActive(slot)))
            clearGameScene(slot,nowMs);
    const bool pulse = (nowMs / 500U) % 2U == 0;
    if (pulse != warningOn_) {
        warningOn_ = pulse;
        for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
            if (safetyWarnings_[ch]) markDirty(ch);
    }
    // External frames and Serial commands only mark dirty; no LED show() inside
    // those handlers can monopolize the USB/TACH control loop.
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch)
        if (modes_[ch] == Mode::External && nowMs - lastExternalFrameMs_[ch] > kExternalTimeoutMs)
#ifdef FANARGB_LIGHT_C6
            restoreExternal(ch);
#else
            setOff(ch, false);
#endif
    if (nowMs - previousFrameMs_ >= board::kArgbFrameMs) {
        previousFrameMs_ = nowMs;
        for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
            if(fadeDuration_[ch]) {
                const uint32_t elapsed=nowMs-fadeStart_[ch];
                if(elapsed>=fadeDuration_[ch]) {fadeDuration_[ch]=0;fadeWeight_[ch]=255;fadeArmed_[ch]=false;}
                else fadeWeight_[ch]=elapsed*255UL/fadeDuration_[ch];
                markDirty(ch);
            }
            if(groupOwner_[ch]) {drawGroup(ch,nowMs);continue;}
            if (modes_[ch] == Mode::Audio) {
                drawAudio(ch,nowMs);
                continue;
            }
            if (modes_[ch] == Mode::Reactive) {
                drawReactive(ch, nowMs);
                continue;
            }
            if (modes_[ch] == Mode::Effect) {
                if (effects_[ch].pattern != static_cast<uint8_t>(argbeffects::Pattern::Gradient)) {
                    argbeffects::render(effects_[ch], strips_[ch].numPixels(), nowMs, frame_[ch]);
                    markDirty(ch);
                }
                continue;
            }
            if (modes_[ch] != Mode::Rainbow) continue;
            const uint16_t count = strips_[ch].numPixels();
            for (uint16_t pixel = 0; pixel < count; ++pixel) {
                const uint16_t hue = static_cast<uint16_t>(
                    rainbowHue_ + (static_cast<uint32_t>(pixel) * 65536UL) / count);
                const uint32_t color = Adafruit_NeoPixel::gamma32(Adafruit_NeoPixel::ColorHSV(hue));
                const uint16_t n = pixel * 3U;
                frame_[ch][n] = static_cast<uint8_t>(color >> 16U);
                frame_[ch][n+1] = static_cast<uint8_t>(color >> 8U);
                frame_[ch][n+2] = static_cast<uint8_t>(color);
            }
            markDirty(ch);
        }
        rainbowHue_ += 192;
    }
    // Max one strip per ~6 ms visit, while rainbow animation keeps its
    // previous 40 ms cadence. The ESP controls cooling before reaching here.
    if (nowMs - previousRenderMs_ >= 6U) {
        previousRenderMs_ = nowMs;
        render();
    }
}
