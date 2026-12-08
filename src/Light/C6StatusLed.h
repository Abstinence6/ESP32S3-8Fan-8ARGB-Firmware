#pragma once
#include <Arduino.h>
#include "C6PixelTx.h"
#include "C6Network.h"
#include "LightPins.h"

class C6StatusLed {
    static constexpr uint8_t kBoardPin = 8;
    static constexpr unsigned kBootDelayMs = 150, kBootEndMs = 650;
    static constexpr unsigned kMinFrameMs = 200, kRetryMs = 1000, kRefreshMs = 5000;
    static_assert(!lightpins::allowed(kBoardPin), "Onboard strap GPIO must remain reserved from ARGB");
#ifdef ARDUINO_ARCH_ESP32
    static_assert(PIN_RGB_LED == kBoardPin && RGB_BUILTIN_LED_COLOR_ORDER == LED_COLOR_ORDER_RGB,
                  "Expected the Waveshare ESP32-C6-Zero GPIO8 RGB pin variant");
    static_assert(SOC_RMT_TX_CANDIDATES_PER_GROUP >= 2 && SOC_RMT_MEM_WORDS_PER_CHANNEL > 25,
                  "Status LED requires a second TX channel and one memory block");
#endif
public:
    void begin(uint32_t now, int pin = kBoardPin) {
        pin_ = pin;
        bootAt_ = phaseAt_ = now;
        booting_ = true;
        attempted_ = false;
        state_ = lightnet::IndicatorState::Offline;
    }

    void update(uint32_t now, lightnet::IndicatorState state) {
        using State = lightnet::IndicatorState;
        const uint32_t bootElapsed = now - bootAt_;
        if (pin_ < 0 || fatal_ || (booting_ && bootElapsed < kBootDelayMs)) return;
        const uint32_t elapsed = now - lastAttempt_;
        if (attempted_ && elapsed < (lastResult_ == ESP_OK ? kMinFrameMs : kRetryMs)) return;
        if (booting_ && bootElapsed >= kBootEndMs) booting_ = false;
        if (state != state_) {
            state_ = state;
            phaseAt_ = now;
        }
        uint32_t color = 0x101010; // Firmware loop ready, Wi-Fi off.
        if (booting_ && state != State::OtaActive) color = 0x002020;
        else switch (state) {
        case State::Offline: break;
        case State::WifiConnecting: color = (now - phaseAt_) % 1200U < 350U ? 0x201000 : 0; break;
        case State::WifiOnline: color = 0x000020; break;
        case State::MqttOnline: color = 0x002000; break;
        case State::OtaActive: color = 0x200020; break;
        }
        if (attempted_ && lastResult_ == ESP_OK && color == sentColor_ && elapsed < kRefreshMs) return;
        lastAttempt_ = now;
        attempted_ = true;
        ++attempts_;
        lastResult_ = transmit(color);
        if (lastResult_ == ESP_OK) {
            sentColor_ = color;
            ++successes_;
        } else {
            ++failures_;
            lastFailure_ = lastResult_;
            failureStage_ = stage_;
        }
    }

    void printStatus(Stream& out) const {
        out.print(F("STATUS_LED GPIO=")); out.print(pin_); out.print(F(" TX="));
        out.print(pin_ < 0 ? "DISABLED" : !attempted_ ? "WAIT" : fatal_ ? "HALTED" : lastResult_ == ESP_OK ? "OK" : "ERROR");
        out.print(F(" ATTEMPTS=")); out.print(attempts_);
        out.print(F(" OK=")); out.print(successes_);
        out.print(F(" FAIL=")); out.print(failures_);
        out.print(F(" LAST_FAIL_STAGE=")); out.print(failureStage_);
        out.print(F(" LAST_FAIL_ERR=")); out.println(lastFailure_);
    }

private:
    esp_err_t transmit(uint32_t color) {
        if (c6pixel::halted) {
            fatal_ = true;
            stage_ = "HALTED";
            return ESP_ERR_INVALID_STATE;
        }
        for (unsigned i = 0; i < 3; ++i)
            c6pixel::encodeByte(color >> (16U - i * 8U), symbols_ + i * 8U);
        c6pixel::encodeLatch(symbols_[24]);
        const auto result = c6pixel::transmit(static_cast<uint8_t>(pin_), symbols_, 25, 2);
        stage_ = result.stage;
        fatal_ = c6pixel::halted;
        return result.error;
    }

    int pin_ = kBoardPin;
    rmt_symbol_word_t symbols_[25]{};
    lightnet::IndicatorState state_ = lightnet::IndicatorState::Offline;
    bool booting_ = false, attempted_ = false, fatal_ = false;
    uint32_t bootAt_ = 0, phaseAt_ = 0, lastAttempt_ = 0, sentColor_ = 0;
    uint32_t attempts_ = 0, successes_ = 0, failures_ = 0;
    esp_err_t lastResult_ = ESP_OK, lastFailure_ = ESP_OK;
    const char* stage_ = "NONE";
    const char* failureStage_ = "NONE";
};