#pragma once
#include <stdint.h>

namespace fanpwm {
constexpr uint8_t kAuto = 255;
struct Floors {
    uint8_t start;
    uint8_t run;
    constexpr Floors(uint8_t s = kAuto, uint8_t r = kAuto) : start(s), run(r) {}
    bool manual() const { return start != kAuto || run != kAuto; }
};
inline bool valid(const Floors& f) {
    return (f.start <= 100 || f.start == kAuto) &&
           (f.run <= 100 || f.run == kAuto) &&
           (f.start == kAuto || f.run == kAuto || f.start >= f.run);
}
inline Floors resolve(const Floors& f, bool learned, uint8_t learnedStart, uint8_t learnedRun) {
    Floors out{f.start == kAuto ? (learned ? learnedStart : uint8_t(0)) : f.start,
               f.run == kAuto ? (learned ? learnedRun : uint8_t(0)) : f.run};
    if (out.start < out.run) out.start = out.run;
    return out;
}
inline void encode(const Floors& f, uint8_t (&record)[5]) {
    record[0] = 1;
    record[1] = f.start; record[2] = f.run;
    record[3] = static_cast<uint8_t>(f.start ^ 0xffU);
    record[4] = static_cast<uint8_t>(f.run ^ 0xffU);
}
inline bool decode(const uint8_t (&record)[5], Floors& f) {
    const Floors candidate{record[1], record[2]};
    if (record[0] != 1 || record[3] != static_cast<uint8_t>(record[1] ^ 0xffU) ||
        record[4] != static_cast<uint8_t>(record[2] ^ 0xffU) || !valid(candidate)) return false;
    f = candidate;
    return true;
}
}
