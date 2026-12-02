#pragma once
#include <atomic>
#include <cstddef>

namespace taskmailbox {
// Fixed-copy SPSC queue. Each end has exactly one task owner. Publishing the
// index after the copy prevents the consumer seeing a partially written item.
template<class T, std::size_t Capacity> class Queue {
public:
    bool push(const T& value) {
        const unsigned at = write_.load(std::memory_order_relaxed);
        const unsigned next = (at + 1U) % (Capacity + 1U);
        if (next == read_.load(std::memory_order_acquire)) return false;
        data_[at] = value;
        write_.store(next, std::memory_order_release);
        return true;
    }
    bool pop(T& value) {
        const unsigned at = read_.load(std::memory_order_relaxed);
        if (at == write_.load(std::memory_order_acquire)) return false;
        value = data_[at];
        read_.store((at + 1U) % (Capacity + 1U), std::memory_order_release);
        return true;
    }
private:
    T data_[Capacity + 1] = {};
    std::atomic<unsigned> read_{0}, write_{0};
};
}
