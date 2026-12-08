#pragma once
#include <stdint.h>

// Persist only explicit PERSIST commands; legacy ON/OFF remains boot-scoped.
namespace receiver_settings {
template<class Store> bool load(Store& store, bool ready, const char* key) {
    return ready && store.getUChar(key, 0) == 1;
}
template<class Store> bool save(Store& store, bool ready, const char* key, bool enabled) {
    const uint8_t value = enabled ? 1 : 0;
    if (!ready) return false;
    if (store.getUChar(key, 0xff) != value && store.putUChar(key, value) != 1) return false;
    return store.getUChar(key, 0xff) == value;
}
}
