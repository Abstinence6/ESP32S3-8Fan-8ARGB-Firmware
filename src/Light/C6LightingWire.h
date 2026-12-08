#pragma once
#include "ArgbController.h"
#include "MetadataWire.h"

namespace c6lighting {
constexpr uint8_t kFirstHostSource = 25;

inline bool hostSource(const argbreaction::Config& cfg) {
    return cfg.source >= kFirstHostSource && cfg.source < kFirstHostSource + board::kChannelCount && !cfg.fallback;
}

inline void clearInputs(ArgbController& leds) {
    for (uint8_t slot = 0; slot < board::kChannelCount; ++slot)
        leds.invalidateReactiveInput(kFirstHostSource + slot);
    leds.invalidateAudioLevels();
}
enum class InputOwner { None, Usb, Lan };
inline InputOwner inputOwner = InputOwner::None;
inline uint32_t inputAt = 0;
inline void releaseInputs(ArgbController& leds, bool lan) {
    if (inputOwner != (lan ? InputOwner::Lan : InputOwner::Usb)) return;
    clearInputs(leds); inputOwner = InputOwner::None;
}
inline bool takeInputs(ArgbController& leds, bool lan, uint32_t now) {
    if (lan && inputOwner == InputOwner::Usb && now - inputAt < 2500U) return false;
    const auto owner = lan ? InputOwner::Lan : InputOwner::Usb;
    if (inputOwner != owner) clearInputs(leds);
    inputOwner = owner; inputAt = now;
    return true;
}

template<typename Next, typename End, typename Byte, typename Word>
bool run(const char* command, Stream& serial_, ArgbController& leds_, Next next, End noMore,
         Byte parseByte, Word parseU16, bool usbSession, bool lan = false) {
    const auto error = [&]() { serial_.println(F("ERR arguments")); return true; };
    const auto parseU32 = metadatawire::number;
    if (!usbSession && (!strcmp(command, "RVAL") || !strcmp(command, "AUDIO"))) {
        serial_.println(F("ERR input session"));
        return true;
    }
    if (!strcmp(command, "RGBBUDGET")) {
        uint16_t ma = 0;
        if (!parseU16(next(), board::kMaxArgbPowerBudgetMa, ma) || !noMore() ||
            !leds_.setPowerBudget(ma)) return error();
        serial_.println(F("OK BUDGET_SAVED")); return true;
    }
    if (!strcmp(command, "RVAL")) {
        uint8_t slot = 0;
        uint32_t value = 0;
        if (!parseByte(next(), board::kChannelCount, slot) || !slot ||
            !parseU32(next(), argbreaction::kMaxValue, value) || !noMore())
            return error();
        // External inputs can animate LEDs, but have no access to fan control.
        if (!takeInputs(leds_, lan, millis())) { serial_.println(F("ERR input owner")); return true; }
        leds_.setReactiveInput(static_cast<uint8_t>(kFirstHostSource + slot - 1), value, millis());
        serial_.println(F("OK RVAL")); return true;
    }
    if (!strcmp(command, "RFX?")) {
        uint8_t ch = 0;
        if (!parseByte(next(), board::kChannelCount, ch) || !ch || !noMore()) return error();
        const auto& cfg = leds_.reactive(ch-1);
        uint32_t sample = 0;
        const bool fresh = leds_.reactiveInput(cfg.source, millis(), sample) ||
            (cfg.fallback && leds_.reactiveInput(cfg.fallback, millis(), sample));
        serial_.print(F("RFX CH=")); serial_.print(ch);
        serial_.print(F(" SRC=")); serial_.print(cfg.source);
        serial_.print(F(" FALL=")); serial_.print(cfg.fallback);
        serial_.print(F(" STYLE=")); serial_.print(cfg.style);
        serial_.print(F(" LOW=")); serial_.print(cfg.low);
        serial_.print(F(" HIGH=")); serial_.print(cfg.high);
        serial_.print(F(" PATTERN=")); serial_.print(cfg.scene.pattern);
        serial_.print(F(" R1=")); serial_.print(cfg.scene.primary[0]);
        serial_.print(F(",")); serial_.print(cfg.scene.primary[1]);
        serial_.print(F(",")); serial_.print(cfg.scene.primary[2]);
        serial_.print(F(" R2=")); serial_.print(cfg.scene.secondary[0]);
        serial_.print(F(",")); serial_.print(cfg.scene.secondary[1]);
        serial_.print(F(",")); serial_.print(cfg.scene.secondary[2]);
        serial_.print(F(" SPEED=")); serial_.print(cfg.scene.speed);
        serial_.print(F(" BRIGHT=")); serial_.print(cfg.scene.brightness);
        serial_.print(F(" DIR=")); serial_.print(cfg.scene.direction);
        serial_.print(F(" BOOT=")); serial_.print(leds_.reactiveBoot(ch-1) ? 1 : 0);
        serial_.print(F(" ACTIVE=")); serial_.print(leds_.getMode(ch-1) == ArgbController::Mode::Reactive ? 1 : 0);
        serial_.print(F(" FRESH=")); serial_.print(fresh ? 1 : 0);
        serial_.print(F(" VALUE=")); serial_.print(fresh ? sample : 0);
        serial_.print(F(" SAVED=")); serial_.println(leds_.reactiveSaved(ch-1) ? 1 : 0);
        return true;
    }
    if (!strcmp(command, "RFX")) {
        char* op = next();
        if (!op) return error();
        for (char* p = op; *p; ++p)
            *p = static_cast<char>(toupper(static_cast<unsigned char>(*p)));
        if (!strcmp(op,"SAVE")) {
            uint8_t ch = 0, boot = 0;
            if (!parseByte(next(), board::kChannelCount, ch) || !ch ||
                !parseByte(next(), 1, boot) || !noMore()) return error();
            serial_.println((!boot || hostSource(leds_.reactive(ch-1))) && leds_.saveReactive(ch-1, boot != 0) ? F("OK RFX_SAVED") : F("ERR RFX NVS"));
            return true;
        }
        uint8_t ch = 0;
        if (!parseByte(next(), board::kChannelCount, ch) || !ch) return error();
        --ch;
        bool ok = false;
        if (!strcmp(op,"START") && noMore()) ok = hostSource(leds_.reactive(ch)) && leds_.startReactive(ch);
        else if (!strcmp(op,"STOP") && noMore()) ok = leds_.getMode(ch) == ArgbController::Mode::Reactive && leds_.setOff(ch);
        else if (!strcmp(op,"BOOT")) {
            uint8_t enabled = 0;
            if (!parseByte(next(), 1, enabled) || !noMore()) return error();
            ok = (!enabled || hostSource(leds_.reactive(ch))) && leds_.setReactiveBoot(ch, enabled != 0);
        } else if (!strcmp(op,"SET")) {
            argbreaction::Config cfg = {};
            if (!parseByte(next(), argbreaction::kMaxSource, cfg.source) || !cfg.source ||
                !parseByte(next(), argbreaction::kMaxSource, cfg.fallback) ||
                !parseByte(next(), 4, cfg.style) ||
                !parseU32(next(), argbreaction::kMaxValue, cfg.low) ||
                !parseU32(next(), argbreaction::kMaxValue, cfg.high) ||
                !parseByte(next(), 4, cfg.scene.pattern) ||
                !parseByte(next(), 255, cfg.scene.primary[0]) ||
                !parseByte(next(), 255, cfg.scene.primary[1]) ||
                !parseByte(next(), 255, cfg.scene.primary[2]) ||
                !parseByte(next(), 255, cfg.scene.secondary[0]) ||
                !parseByte(next(), 255, cfg.scene.secondary[1]) ||
                !parseByte(next(), 255, cfg.scene.secondary[2]) ||
                !parseByte(next(), 10, cfg.scene.speed) ||
                !parseByte(next(), 255, cfg.scene.brightness) ||
                !parseByte(next(), 1, cfg.scene.direction) || !noMore()) return error();
            ok = hostSource(cfg) && leds_.setReactive(ch, cfg);
        } else return error();
        serial_.println(ok ? F("OK RFX") : F("ERR RFX invalid"));
        return true;
    }
    if (!strcmp(command,"AUDIO")) {
        argbaudio::Levels levels={};
        if (!parseByte(next(),255,levels.bass) ||
            !parseByte(next(),255,levels.mid) ||
            !parseByte(next(),255,levels.treble) ||
            !parseByte(next(),255,levels.peak) || !noMore()) return error();
        if (!takeInputs(leds_, lan, millis())) { serial_.println(F("ERR input owner")); return true; }
        leds_.setAudioLevels(levels,millis());
        serial_.println(F("OK AUDIO")); return true;
    }
    if (!strcmp(command,"AUDIOCFG?")) {
        uint8_t ch=0;
        if (!parseByte(next(),board::kChannelCount,ch) || !ch || !noMore()) return error();
        const auto& cfg=leds_.audio(ch-1);
        serial_.print(F("AUDIOCFG CH=")); serial_.print(ch);
        serial_.print(F(" STYLE=")); serial_.print(cfg.style);
        serial_.print(F(" GAIN=")); serial_.print(cfg.gain);
        serial_.print(F(" BRIGHT=")); serial_.print(cfg.brightness);
        serial_.print(F(" R1=")); serial_.print(cfg.primary[0]); serial_.print(F(","));
        serial_.print(cfg.primary[1]); serial_.print(F(",")); serial_.print(cfg.primary[2]);
        serial_.print(F(" R2=")); serial_.print(cfg.secondary[0]); serial_.print(F(","));
        serial_.print(cfg.secondary[1]); serial_.print(F(",")); serial_.print(cfg.secondary[2]);
        serial_.print(F(" BOOT=")); serial_.print(leds_.audioBoot(ch-1)?1:0);
        serial_.print(F(" ACTIVE=")); serial_.print(leds_.getMode(ch-1)==ArgbController::Mode::Audio?1:0);
        serial_.print(F(" FRESH=")); serial_.print(leds_.audioFresh(millis())?1:0);
        serial_.print(F(" SAVED=")); serial_.println(leds_.audioSaved(ch-1) ? 1 : 0);
        return true;
    }
    if (!strcmp(command,"AUDIOCFG")) {
        char* op=next();
        if (!op) return error();
        for (char* q=op;*q;++q)
            *q=static_cast<char>(toupper(static_cast<unsigned char>(*q)));
        if (!strcmp(op,"SAVE")) {
            uint8_t ch = 0, boot = 0;
            if (!parseByte(next(), board::kChannelCount, ch) || !ch ||
                !parseByte(next(), 1, boot) || !noMore()) return error();
            serial_.println(leds_.saveAudio(ch-1, boot != 0) ? F("OK AUDIOCFG_SAVED") : F("ERR AUDIOCFG NVS"));
            return true;
        }
        uint8_t ch=0;
        if (!parseByte(next(),board::kChannelCount,ch) || !ch) return error();
        --ch;
        bool ok=false;
        if (!strcmp(op,"START") && noMore()) ok=leds_.startAudio(ch);
        else if (!strcmp(op,"STOP") && noMore()) ok=leds_.getMode(ch) == ArgbController::Mode::Audio && leds_.setOff(ch);
        else if (!strcmp(op,"BOOT")) {
            uint8_t boot=0;
            if (!parseByte(next(),1,boot)||!noMore()) return error();
            ok=leds_.setAudioBoot(ch,boot!=0);
        } else if (!strcmp(op,"SET")) {
            argbaudio::Config cfg={};
            if (!parseByte(next(),4,cfg.style) || !cfg.style ||
                !parseByte(next(),200,cfg.gain) || !cfg.gain ||
                !parseByte(next(),255,cfg.brightness) ||
                !parseByte(next(),255,cfg.primary[0]) ||
                !parseByte(next(),255,cfg.primary[1]) ||
                !parseByte(next(),255,cfg.primary[2]) ||
                !parseByte(next(),255,cfg.secondary[0]) ||
                !parseByte(next(),255,cfg.secondary[1]) ||
                !parseByte(next(),255,cfg.secondary[2]) || !noMore()) return error();
            ok=leds_.setAudio(ch,cfg);
        } else return error();
        serial_.println(ok ? F("OK AUDIOCFG") : F("ERR AUDIOCFG invalid"));
        return true;
    }
    return false;
}
}
