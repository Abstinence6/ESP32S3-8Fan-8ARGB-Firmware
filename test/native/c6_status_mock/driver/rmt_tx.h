#pragma once
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>
#include "esp_err.h"

using gpio_num_t = int;
constexpr esp_err_t ESP_ERR_NOT_FOUND = 261, ESP_ERR_TIMEOUT = 263, ESP_ERR_INVALID_STATE = 259;
constexpr int RMT_CLK_SRC_DEFAULT = 0;
constexpr int SOC_RMT_MEM_WORDS_PER_CHANNEL = 48;
struct rmt_symbol_word_t { unsigned duration0, level0, duration1, level1; };
struct rmt_tx_channel_config_t {
    gpio_num_t gpio_num;
    int clk_src;
    uint32_t resolution_hz;
    size_t mem_block_symbols, trans_queue_depth;
};
struct rmt_copy_encoder_config_t {};
struct rmt_transmit_config_t { int loop_count; struct { bool eot_level, queue_nonblocking; } flags; };
using rmt_channel_handle_t = int*;
using rmt_encoder_handle_t = int*;

namespace status_mock {
inline int channel, encoder;
inline bool allocated, enabled, encoderAllocated, failRelease;
inline unsigned initFailures, waitFailures, attempts;
inline unsigned stripInitFailures, stripWaitFailures, stripWriteFailures, stripAttempts;
inline bool stripFailRelease;
inline int pin;
inline uint32_t pending;
inline std::vector<uint8_t> stripPending;
inline std::map<int, std::vector<uint8_t>> stripFrames;
inline void (*observeRmtWrite)(int pin, const std::vector<uint8_t>& bytes);
}
inline esp_err_t rmt_new_tx_channel(const rmt_tx_channel_config_t* config, rmt_channel_handle_t* handle) {
    using namespace status_mock;
    pin = config->gpio_num;
    assert((pin == 8 || (pin >= 0 && pin <= 3) || (pin >= 18 && pin <= 23)) &&
           config->clk_src == RMT_CLK_SRC_DEFAULT && config->resolution_hz == 10000000 &&
           config->mem_block_symbols == 48 && config->trans_queue_depth == 1 && !allocated);
    auto& failures = pin == 8 ? initFailures : stripInitFailures;
    ++(pin == 8 ? attempts : stripAttempts);
    if (failures) { --failures; return ESP_ERR_NOT_FOUND; }
    allocated = true;
    *handle = &channel;
    return ESP_OK;
}
inline esp_err_t rmt_new_copy_encoder(const rmt_copy_encoder_config_t*, rmt_encoder_handle_t* handle) {
    using namespace status_mock;
    assert(allocated && !encoderAllocated);
    encoderAllocated = true;
    *handle = &encoder;
    return ESP_OK;
}
inline esp_err_t rmt_enable(rmt_channel_handle_t handle) {
    assert(handle == &status_mock::channel && status_mock::allocated && !status_mock::enabled);
    status_mock::enabled = true;
    return ESP_OK;
}
inline esp_err_t rmt_transmit(rmt_channel_handle_t handle, rmt_encoder_handle_t encoder,
                              const void* payload, size_t bytes, const rmt_transmit_config_t* cfg) {
    using namespace status_mock;
    assert(handle == &channel && encoder == &status_mock::encoder && enabled && cfg->flags.queue_nonblocking &&
           !cfg->flags.eot_level && !cfg->loop_count && bytes % sizeof(rmt_symbol_word_t) == 0);
    const size_t bits = bytes / sizeof(rmt_symbol_word_t) - 1;
    assert(bits && bits % 24 == 0 && (pin == 8 ? bits == 24 : bits <= 170 * 24));
    if (pin != 8 && stripWriteFailures) { --stripWriteFailures; return ESP_FAIL; }
    const auto* symbols = static_cast<const rmt_symbol_word_t*>(payload);
    stripPending.assign(bits / 8, 0);
    for (size_t i = 0; i < bits; ++i) {
        const auto s = symbols[i];
        assert(s.level0 && !s.level1 && ((s.duration0 == 8 && s.duration1 == 4) || (s.duration0 == 4 && s.duration1 == 8)));
        stripPending[i / 8] = (stripPending[i / 8] << 1) | (s.duration0 == 8);
    }
    assert(!symbols[bits].level0 && !symbols[bits].level1 && symbols[bits].duration0 == 1600 && symbols[bits].duration1 == 1600);
    return ESP_OK;
}
inline esp_err_t rmt_tx_wait_all_done(rmt_channel_handle_t handle, int timeout_ms) {
    using namespace status_mock;
    const auto durationUs = stripPending.size() * 8 * 12 / 10 + 320;
    assert(handle == &channel && enabled && timeout_ms >= 2 && timeout_ms <= 20 &&
           size_t(timeout_ms * 1000) > durationUs);
    auto& failures = pin == 8 ? waitFailures : stripWaitFailures;
    if (failures) { --failures; return ESP_ERR_TIMEOUT; }
    if (pin == 8) pending = (uint32_t(stripPending[0]) << 16) | (uint32_t(stripPending[1]) << 8) | stripPending[2];
    else stripFrames[pin] = stripPending;
    if (observeRmtWrite) observeRmtWrite(pin, stripPending);
    return ESP_OK;
}
inline esp_err_t rmt_disable(rmt_channel_handle_t handle) {
    assert(handle == &status_mock::channel && status_mock::enabled);
    status_mock::enabled = false;
    return ESP_OK;
}
inline esp_err_t rmt_del_channel(rmt_channel_handle_t handle) {
    assert(handle == &status_mock::channel && status_mock::allocated && !status_mock::enabled);
    if (status_mock::pin == 8 ? status_mock::failRelease : status_mock::stripFailRelease)
        return ESP_ERR_INVALID_STATE;
    status_mock::allocated = false;
    return ESP_OK;
}
inline esp_err_t rmt_del_encoder(rmt_encoder_handle_t handle) {
    assert(handle == &status_mock::encoder && !status_mock::allocated && status_mock::encoderAllocated);
    status_mock::encoderAllocated = false;
    return ESP_OK;
}
