#pragma once

#include <Arduino.h>
#include <Adafruit_NeoPixel.h>
#include <Preferences.h>
#include "BoardConfig.h"
#include "ArgbEffects.h"
#include "ArgbReactive.h"
#include "ArgbAudio.h"
#ifdef FANARGB_LIGHT_C6
#include "LightPcPresence.h"
#endif

// Eight RGB24 addressable outputs. Internal raw pixel buffers allow a single
// *global* approximate power budget to be applied to every output, including
// OpenRGB USB and Wi-Fi frames (there is no bypass of this limit).
class ArgbController {
public:
    enum class Mode : uint8_t { Off, Solid, Rainbow, External, Effect, Reactive, Audio };
    bool begin();
    bool setSolid(uint8_t channel, uint8_t red, uint8_t green, uint8_t blue);
    bool setOff(uint8_t channel, bool remember = true);
    // Master blackout is an output gate, not an effect or group mutation.
    void setLightingEnabled(bool enabled);
    bool lightingEnabled() const {return lightingEnabled_;}
    void setPcStandby(bool paused);
    bool pcStandby() const {return pcStandby_;}
    bool lightingOutputEnabled() const {
#ifdef FANARGB_LIGHT_C6
        return lightingEnabled_&&!pcStandby_&&!pcPresence_.paused();
#else
        return lightingEnabled_&&!pcStandby_;
#endif
    }
    bool setRainbow(uint8_t channel);
    bool setEffect(uint8_t channel, const argbeffects::Scene& config);
    bool startEffect(uint8_t channel);
    bool setEffectBoot(uint8_t channel, bool enabled);
    bool saveEffects(uint8_t channel = board::kChannelCount, bool boot = false);
    bool effectSaved(uint8_t channel) const;
    bool setGroup(uint8_t slot,const argbeffects::Group& group,uint16_t fadeMs=0);
    bool stopGroup(uint8_t slot);
    bool saveGroup(uint8_t slot,bool boot);
    const argbeffects::Group& group(uint8_t slot) const;
    uint8_t groupActiveMask(uint8_t slot) const;
    bool groupBoot(uint8_t slot) const;
    void transitionAll(uint16_t durationMs);
    void transitionMask(uint8_t mask,uint16_t durationMs);
    bool setGameScene(uint8_t slot,const argbeffects::Scene& scene,uint32_t nowMs);
    bool keepGameScene(uint8_t slot,uint32_t nowMs);
    bool clearGameScene(uint8_t slot,uint32_t nowMs);
    uint8_t groupOwner(uint8_t ch) const {return ch<board::kChannelCount?groupOwner_[ch]:0;}
    bool fullGroupActive(uint8_t slot) const;
    // Reactive rules and external inputs never change any cooling output.
    bool setReactive(uint8_t channel, const argbreaction::Config& config);
    bool startReactive(uint8_t channel);
    bool setReactiveBoot(uint8_t channel, bool enabled);
    bool saveReactive(uint8_t channel = board::kChannelCount, bool boot = false);
    bool reactiveSaved(uint8_t channel) const;
    const argbreaction::Config& reactive(uint8_t channel) const;
    bool reactiveBoot(uint8_t channel) const;
    bool reactiveActive() const;
    bool setAudio(uint8_t channel, const argbaudio::Config& config);
    bool startAudio(uint8_t channel);
    bool setAudioBoot(uint8_t channel, bool enabled);
    bool saveAudio(uint8_t channel = board::kChannelCount, bool boot = false);
    bool audioSaved(uint8_t channel) const;
    const argbaudio::Config& audio(uint8_t channel) const;
    bool audioBoot(uint8_t channel) const;
    void setAudioLevels(const argbaudio::Levels& levels, uint32_t nowMs);
    bool audioFresh(uint32_t nowMs) const;
    void invalidateAudioLevels() { audioValid_ = false; }
    bool setReactiveInput(uint8_t source, uint32_t value, uint32_t nowMs);
    void invalidateReactiveInput(uint8_t source);
    bool reactiveInput(uint8_t source, uint32_t nowMs, uint32_t& value) const;
    const argbeffects::Scene& effect(uint8_t channel) const;
    bool effectBoot(uint8_t channel) const;
    bool setPixels(uint8_t channel, const uint8_t* rgb, uint16_t count);
    bool configureStrip(uint8_t channel, uint16_t pixels, bool reversed);
    // Update count/reversal and global power budget in one NVS record.
    bool configureStripAndBudget(uint8_t channel, uint16_t pixels, bool reversed, uint16_t budgetMa);
    bool isReversed(uint8_t channel) const;
    uint16_t pixelCount(uint8_t channel) const;
    bool setBrightness(uint8_t channel, uint8_t brightness);
    bool setRuntimeBrightness(uint8_t channel,uint8_t brightness);
    bool setPowerBudget(uint16_t milliamps);
    uint16_t powerBudget() const { return powerLimitMa_; }
    uint32_t estimatedFullCurrent() const;
    uint32_t estimatedLimitedCurrent() const;
    Mode getMode(uint8_t channel) const;
    bool solidColor(uint8_t channel, uint8_t& r, uint8_t& g, uint8_t& b) const;
    uint8_t getBrightness(uint8_t channel) const;
    uint8_t getStoredBrightness(uint8_t channel) const;
    void update(uint32_t nowMs);
#ifdef FANARGB_LIGHT_C6
    // Called between render passes, after reversal, overlays and power limiting.
    uint16_t copyOutput(uint8_t* dst) const;
    bool flushLastLighting(); // also called before an intentional controller restart
    argbeffects::FanGeometry fanGeometry(uint8_t channel) const;
    bool configureFanLeds(uint8_t channel,uint16_t ring,uint16_t hub);
    void pcHeartbeat(uint32_t nowMs,lightpresence::Signal signal=lightpresence::Signal::Usb);
    const lightpresence::Policy& pcPolicy() const {return pcPresence_.policy();}
    bool setPcPolicy(const lightpresence::Policy& policy);
    void pcHostState(lightpresence::HostState state,uint32_t nowMs);
    lightpresence::HostState pcHostState() const {return pcPresence_.host();}
    uint32_t pcHostAgeMs(uint32_t nowMs) const {return pcPresence_.hostAgeMs(nowMs);}
    bool restoreExternal(uint8_t channel);
    const uint16_t* spatialDimensions() const {return spatial_.dimensions;}
    const argbeffects::SpatialGeometry& spatialGeometry(uint8_t channel) const;
    bool configureSpatialBox(uint16_t x,uint16_t y,uint16_t z);
    bool configureSpatialGeometry(uint8_t channel,const argbeffects::SpatialGeometry& geometry);
    // Content revision, not a monotonic counter. Kept outside the stable NVS ABI.
    uint32_t spatialRevision() const {return spatialChecksum(spatial_);}
    enum class SpatialApplyResult : uint8_t {Saved,Conflict,Invalid,StorageError};
    SpatialApplyResult configureSpatialLayout(uint32_t revision,const uint16_t* dimensions,
                                              const argbeffects::SpatialGeometry* channels);
    lightpresence::State pcPresenceState(uint32_t nowMs) const {return pcPresence_.state(nowMs);}
    uint32_t pcPresenceRemainingMs(uint32_t nowMs) const {return pcPresence_.remainingMs(nowMs);}
#endif
    // Temporary, non-persistent identification overlay. Never changes mode.
    bool identify(uint8_t channel, uint32_t nowMs);
    void cancelIdentification(uint8_t channel);
    // Physical pixel zero only; temporary overlay, independent of REVERSE.
    bool setFirstPixelCalibration(uint8_t channel, bool enabled, uint32_t nowMs);
    // Warning overlay has priority over all ARGB modes, including Off and OpenRGB.
    // Codes: 0=none, 1=missing temperature, 2=overtemperature, 3=TACH fault.
    void setSafetyWarning(uint8_t channel, uint8_t code);
    uint8_t safetyWarning(uint8_t channel) const;

private:
    struct Rgb {
        uint8_t r, g, b;
        Rgb(uint8_t red = 0, uint8_t green = 0, uint8_t blue = 0)
            : r(red), g(green), b(blue) {}
    };
    struct Config {
        uint32_t magic;
        uint16_t counts[board::kChannelCount];
        uint8_t reversed[board::kChannelCount];
        uint16_t budgetMa;
        uint32_t crc;
    };
    struct BrightnessConfig {
        uint32_t magic;
        uint8_t levels[board::kChannelCount];
        uint32_t crc;
    };
    struct ReactiveStore {
        uint32_t magic;
        uint8_t version;
        uint8_t boot[board::kChannelCount];
        argbreaction::Config scenes[board::kChannelCount];
        uint32_t crc;
    };
    struct Input {
        uint32_t value = 0;
        uint32_t stampMs = 0;
        bool valid = false;
    };
    struct AudioStore {
        uint32_t magic;
        uint8_t version;
        uint8_t boot[board::kChannelCount];
        argbaudio::Config configs[board::kChannelCount];
        uint8_t reserved[3];
        uint32_t crc;
    };
    struct EffectStore {
        uint32_t magic;
        uint8_t version;
        uint8_t boot[board::kChannelCount];
        argbeffects::Scene scenes[board::kChannelCount];
        uint8_t reserved[3];
        uint32_t crc;
    };
    struct GroupStore {
        uint32_t magic=0;
        argbeffects::Group groups[board::kChannelCount]={};
        uint8_t boot=0;
        uint32_t crc=0;
    };
    struct LegacyGroupStore {
        uint32_t magic=0;
        argbeffects::LegacyGroup groups[board::kChannelCount]={};
        uint8_t boot=0;
        uint32_t crc=0;
    };
#ifdef FANARGB_LIGHT_C6
    lightpresence::Watchdog pcPresence_;
    struct PolicyStore {
        uint32_t magic=0x50435031;
        uint8_t version=1,enabled=1,waitAtBoot=0,hostEvents=1,restoreStream=1,source=0;
        // v1: two zero bytes followed by timeout in ms. v2: seconds + IPv4.
        uint16_t seconds=0;
        uint32_t timeoutOrAddress=30000,crc=0;
    };
    struct SpatialStore {
        uint32_t magic=0x53503331;
        uint8_t version=1,reserved=0;
        uint16_t dimensions[3]={555,250,493};
        argbeffects::SpatialGeometry channels[board::kChannelCount]={};
        uint32_t crc=0;
    };
    static_assert(sizeof(PolicyStore)==20,"Stable PC policy record");
    static_assert(sizeof(SpatialStore)==192,"Stable XYZ record");
    static uint32_t policyChecksum(const PolicyStore&);
    static uint32_t spatialChecksum(const SpatialStore&);
    void loadSceneSettings();
    SpatialStore spatial_{};
    // Independent of Config, GroupStore and LastLighting: old firmware can
    // continue to read its original records without an ABI migration.
    struct FanLedStore {
        uint32_t magic=0;
        uint8_t version=1;
        uint8_t reserved[3]={};
        argbeffects::FanGeometry channels[board::kChannelCount]={};
        uint32_t crc=0;
    };
    static uint32_t fanLedChecksum(const FanLedStore&);
    void loadFanLeds();
    bool storeFanLeds(uint8_t ch,const argbeffects::FanGeometry& fan);
    FanLedStore fanLeds_{};
    bool fanLedsNeedSave_=false;
    // Separate automatic record: manual scene drafts and their BOOT flags remain intact.
    struct LastLighting {
        uint32_t magic = 0;
        Mode modes[board::kChannelCount] = {};
        uint8_t owners[board::kChannelCount] = {};
        uint8_t brightness[board::kChannelCount] = {};
        Rgb colors[board::kChannelCount] = {};
        argbeffects::Scene effects[board::kChannelCount] = {};
        argbeffects::Group groups[board::kChannelCount] = {};
        argbreaction::Config reactive[board::kChannelCount] = {};
        argbaudio::Config audio[board::kChannelCount] = {};
        uint32_t crc = 0;
    };
    static uint32_t lastChecksum(const LastLighting&);
    bool restoreLastLighting();
    void rememberChannel(uint8_t ch);
    void rememberGroup(uint8_t slot);
    void scheduleLastLighting();
    LastLighting lastLighting_{};
    bool restoringLast_ = true, lastDirty_ = false, lastStored_ = false;
    uint32_t lastChangeAt_ = 0;
#endif
    static uint32_t groupChecksum(const GroupStore&);
    static uint32_t legacyGroupChecksum(const LegacyGroupStore&);
    void detachGroup(uint8_t ch) {
        groupOwner_[ch]=0;
        if(!fadeArmed_[ch])fadeDuration_[ch]=0;
        fadeArmed_[ch]=false;
    }
    void drawGroup(uint8_t ch,uint32_t nowMs);
    void startFade(uint8_t ch,uint16_t durationMs,uint32_t nowMs);
    static uint32_t effectChecksum(const EffectStore& config);
    static uint32_t reactiveChecksum(const ReactiveStore& config);
    static uint32_t audioChecksum(const AudioStore& config);
    static uint32_t checksum(const Config& config);
    bool readGeometry(Config& config);
    static uint32_t brightnessChecksum(const BrightnessConfig& config);
    Rgb effectiveColor(uint8_t channel, uint16_t pixel) const;
    uint8_t effectiveBrightness(uint8_t channel, uint16_t pixel) const;
    Rgb renderedColor(uint8_t channel, uint16_t pixel, uint16_t scale) const;
    void dimLatchedOutput(uint32_t maxColorUnits);
    void render();
    void drawSolid(uint8_t channel);
    void drawReactive(uint8_t channel, uint32_t nowMs);
    void drawAudio(uint8_t channel, uint32_t nowMs);
    void markDirty(uint8_t channel);
#ifdef FANARGB_LIGHT_C6_STRIP_RMT
    bool showStrip(uint8_t channel);
    bool stripTxFailed_[board::kChannelCount] = {};
    uint32_t stripTxAt_[board::kChannelCount] = {};
#endif

    Adafruit_NeoPixel strips_[board::kChannelCount];
    Preferences storage_;
    Mode modes_[board::kChannelCount] = {};
    Rgb colors_[board::kChannelCount] = {};
    uint8_t brightness_[board::kChannelCount] = {};
    uint8_t savedBrightness_[board::kChannelCount] = {};
    argbeffects::Scene effects_[board::kChannelCount] = {};
    argbeffects::Scene savedEffects_[board::kChannelCount] = {};
    bool bootEffects_[board::kChannelCount] = {};
    bool savedBootEffects_[board::kChannelCount] = {};
    argbreaction::Config reactive_[board::kChannelCount] = {};
    argbreaction::Config savedReactive_[board::kChannelCount] = {};
    bool bootReactive_[board::kChannelCount] = {};
    bool savedBootReactive_[board::kChannelCount] = {};
    argbaudio::Config audio_[board::kChannelCount] = {};
    argbaudio::Config savedAudio_[board::kChannelCount] = {};
    bool bootAudio_[board::kChannelCount] = {};
    bool savedBootAudio_[board::kChannelCount] = {};
    argbaudio::Levels audioLevels_ = {};
    uint32_t audioStampMs_ = 0;
    bool audioValid_ = false;
    Input inputs_[argbreaction::kMaxSource+1] = {};
    uint8_t safetyWarnings_[board::kChannelCount] = {};
    bool warningOn_ = false;
    bool lightingEnabled_ = true;
    bool pcStandby_ = false;
    uint8_t identifyChannel_ = board::kChannelCount;
    uint32_t identifyStartMs_ = 0;
    bool identifyOn_ = false;
    bool identifyFirstPixel_ = false;
    bool reversed_[board::kChannelCount] = {};
    bool dirty_[board::kChannelCount] = {};
    uint8_t frame_[board::kChannelCount][board::kMaxArgbPixelsPerFrame * 3] = {};
    GroupStore savedGroups_={};
    argbeffects::Group groups_[board::kChannelCount]={};
    uint8_t groupOwner_[board::kChannelCount]={};
    argbeffects::Scene gameScenes_[board::kChannelCount]={};
    bool gameActive_[board::kChannelCount]={};
    uint32_t gameRefresh_[board::kChannelCount]={};
    uint8_t fadeFrom_[board::kChannelCount][board::kMaxArgbPixelsPerFrame*3]={};
    uint32_t fadeStart_[board::kChannelCount]={};
    uint16_t fadeDuration_[board::kChannelCount]={};
    bool fadeArmed_[board::kChannelCount]={};
    uint8_t fadeWeight_[board::kChannelCount]={};
    uint16_t powerLimitMa_ = 2000;
    uint16_t lastScale_ = 255;
    // Sum of the RGB bytes last transmitted on each strip, before /255 *20 mA.
    uint32_t latchedColorUnits_[board::kChannelCount] = {};
    uint32_t previousFrameMs_ = 0;
    uint8_t renderCursor_ = 0;
    uint32_t previousRenderMs_ = 0;
    uint32_t lastExternalFrameMs_[board::kChannelCount] = {};
    uint16_t rainbowHue_ = 0;
};
