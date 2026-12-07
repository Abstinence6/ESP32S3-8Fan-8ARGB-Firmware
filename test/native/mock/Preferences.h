#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

class Preferences {
public:
    bool begin(const char* namespaceName, bool) {
        if (openFailAfter() == 0) { openFailAfter() = SIZE_MAX; return false; }
        if (openFailAfter() != SIZE_MAX) --openFailAfter();
        prefix_ = namespaceName;
        return true;
    }
    bool isKey(const char* key) const { return values().count(prefix_ + "/" + key) != 0; }
    size_t getBytesLength(const char* key) const {
        auto found = values().find(prefix_ + "/" + key);
        return found != values().end() ? found->second.size() : 0;
    }
    size_t getBytes(const char* key, void* dest, size_t maxlen) const {
        auto found = values().find(prefix_ + "/" + key);
        if (found == values().end() || found->second.size() > maxlen) return 0;
        std::memcpy(dest, found->second.data(), found->second.size());
        return found->second.size();
    }
    size_t putBytes(const char* key, const void* src, size_t size) {
        if (failAfter() == 0) { failAfter() = SIZE_MAX; return 0; }
        if (failAfter() != SIZE_MAX) --failAfter();
        const auto* b = static_cast<const uint8_t*>(src);
        values()[prefix_ + "/" + key] = std::vector<uint8_t>(b, b + size);
        ++writes();
        return size;
    }
    static size_t writeCount() { return writes(); }
    static void failNextWrite() { failAfter() = 0; }
    static void failWriteAfter(size_t successfulWrites) { failAfter() = successfulWrites; }
    static void failNextOpen() { failOpenAfter(0); }
    static void failOpenAfter(size_t successfulOpens) { openFailAfter() = successfulOpens; }
    static void reset() { values().clear(); writes() = 0; failAfter() = openFailAfter() = SIZE_MAX; }
private:
    static size_t& writes() { static size_t count = 0; return count; }
    static size_t& failAfter() { static size_t count = SIZE_MAX; return count; }
    static size_t& openFailAfter() { static size_t count = SIZE_MAX; return count; }
    static std::map<std::string, std::vector<uint8_t>>& values() {
        static std::map<std::string, std::vector<uint8_t>> memory;
        return memory;
    }
    std::string prefix_;
};
