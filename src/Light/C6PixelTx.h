#pragma once
#include <driver/rmt_tx.h>

namespace c6pixel {
// Both callers run synchronously on the Light loop task. Keep the payload alive
// until teardown succeeds; if ownership is uncertain, stop both GPIO paths.
struct Result { esp_err_t error; const char* stage; };
inline bool halted = false;

inline void encodeByte(uint8_t byte, rmt_symbol_word_t* out) {
    for (unsigned i = 0; i < 8; ++i) {
        const bool one = (byte & (0x80U >> i)) != 0;
        out[i].level0 = 1;
        out[i].duration0 = one ? 8 : 4;
        out[i].level1 = 0;
        out[i].duration1 = one ? 4 : 8;
    }
}

inline void encodeLatch(rmt_symbol_word_t& out) {
    out = {};
    out.duration0 = out.duration1 = 1600; // 320 us low at 10 MHz.
}

inline Result halt(const char* stage, esp_err_t error) {
    halted = true;
    return {error, stage};
}

inline Result transmit(uint8_t pin, const rmt_symbol_word_t* symbols, size_t count, int timeoutMs) {
    if (halted) return {ESP_ERR_INVALID_STATE, "HALTED"};
    rmt_channel_handle_t channel = nullptr;
    rmt_tx_channel_config_t config{};
    config.gpio_num = static_cast<gpio_num_t>(pin);
    config.clk_src = RMT_CLK_SRC_DEFAULT;
    config.resolution_hz = 10000000;
    config.mem_block_symbols = SOC_RMT_MEM_WORDS_PER_CHANNEL;
    config.trans_queue_depth = 1;
    Result result{rmt_new_tx_channel(&config, &channel), "INIT"};
    if (result.error != ESP_OK) return result;

    rmt_encoder_handle_t encoder = nullptr;
    rmt_copy_encoder_config_t copy{};
    result = {rmt_new_copy_encoder(&copy, &encoder), "ENCODER"};
    if (result.error == ESP_OK) {
        result = {rmt_enable(channel), "ENABLE"};
        if (result.error == ESP_OK) {
            rmt_transmit_config_t tx{};
            tx.flags.queue_nonblocking = 1;
            result = {rmt_transmit(channel, encoder, symbols, count * sizeof(*symbols), &tx), "WRITE"};
            if (result.error == ESP_OK)
                result = {rmt_tx_wait_all_done(channel, timeoutMs), "WAIT"};
            const esp_err_t disabled = rmt_disable(channel);
            if (disabled != ESP_OK) return halt("DISABLE", disabled);
        }
    }
    const esp_err_t deleted = rmt_del_channel(channel);
    if (deleted != ESP_OK) return halt("RELEASE", deleted);
    if (encoder) {
        const esp_err_t released = rmt_del_encoder(encoder);
        if (released != ESP_OK) return halt("FREE_ENCODER", released);
    }
    return result;
}
} // namespace c6pixel
