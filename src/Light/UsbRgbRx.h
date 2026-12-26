#pragma once

#include "ArgbController.h"

namespace lightusb {
// Match the S3 wire format and receive deadlines without pulling in its console.
class RgbRx {
public:
    void reset() { state_ = State::Text; }

    void expire(uint32_t now) {
        if (state_ == State::Text) return;
        if (now - lastByteMs_ > 300U) reset();
        // An overlong transfer cannot complete; quarantine its tail until idle.
        else if (now - startMs_ > 1000U) state_ = State::Discard;
    }

    // True means the byte belongs to binary RX and must not reach the ASCII parser.
    bool consume(uint8_t byte, bool textBoundary, uint32_t now, bool enabled, ArgbController& leds,
                 void (*accepted)(uint8_t)) {
        if (state_ == State::Text) {
            if (byte != 0xA5U || !textBoundary) return false;
            state_ = State::Sync;
            startMs_ = lastByteMs_ = now;
            crc_ = 0xFFFFU;
            return true;
        }
        lastByteMs_ = now;
        switch (state_) {
        case State::Sync:
            if (byte == 0x5AU) state_ = State::Channel;
            else if (byte != 0xA5U) state_ = State::Discard;
            break;
        case State::Channel:
            if (byte < 1 || byte > board::kChannelCount) { state_ = State::Discard; break; }
            channel_ = byte - 1U;
            updateCrc(byte);
            state_ = State::CountLo;
            break;
        case State::CountLo:
            count_ = byte;
            updateCrc(byte);
            state_ = State::CountHi;
            break;
        case State::CountHi:
            count_ |= static_cast<uint16_t>(byte) << 8U;
            if (!count_ || count_ > board::kMaxArgbPixelsPerFrame || count_ > leds.pixelCount(channel_)) {
                state_ = State::Discard;
                break;
            }
            updateCrc(byte);
            offset_ = 0;
            state_ = State::Pixels;
            break;
        case State::Pixels:
            pixels_[offset_++] = byte;
            updateCrc(byte);
            if (offset_ == count_ * 3U) state_ = State::CrcLo;
            break;
        case State::CrcLo:
            crcLo_ = byte;
            state_ = State::CrcHi;
            break;
        case State::CrcHi:
            if (enabled && (crcLo_ | (static_cast<uint16_t>(byte) << 8U)) == crc_ &&
                leds.setPixels(channel_, pixels_, count_)) {
                if(leds.pcPolicy().source!=lightpresence::Source::Light)leds.pcHeartbeat(now);
                accepted(channel_);
            }
            reset();
            break;
        case State::Discard: // Never pass rejected binary payload to the ASCII console.
        case State::Text:
            break;
        }
        return true;
    }

private:
    enum class State : uint8_t { Text, Sync, Channel, CountLo, CountHi, Pixels, CrcLo, CrcHi, Discard };

    void updateCrc(uint8_t byte) {
        crc_ ^= static_cast<uint16_t>(byte) << 8U;
        for (uint8_t i = 0; i < 8; ++i)
            crc_ = (crc_ & 0x8000U) ? static_cast<uint16_t>((crc_ << 1U) ^ 0x1021U)
                                    : static_cast<uint16_t>(crc_ << 1U);
    }

    State state_ = State::Text;
    uint32_t startMs_ = 0, lastByteMs_ = 0;
    uint16_t count_ = 0, offset_ = 0, crc_ = 0;
    uint8_t channel_ = 0, crcLo_ = 0;
    uint8_t pixels_[board::kMaxArgbPixelsPerFrame * 3U];
};
} // namespace lightusb
