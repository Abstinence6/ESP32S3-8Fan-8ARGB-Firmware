#pragma once
#include "ArgbEffects.h"
#include <string.h>
namespace argbeffects {
inline const char* patternName(uint8_t id) {
    static const char* const names[]={"Gradient", "Wave", "Breathe", "Chase", "Comet", "Scanner", "Rainbow drift", "Plasma", "Fire", "Sparkle", "Rain", "Gradient flow", "Ripple", "Starfield", "Color wipe", "Lava", "Aurora", "Noise", "Dual comet", "Collision", "Pulse train", "Color bands", "Theater chase", "Twinkle fade", "Fireflies", "Meteor shower", "Ocean", "Neon trail", "Color shift", "Interference"};
    static_assert(sizeof(names)/sizeof(names[0])==kPatternCount,"Update MQTT catalog");
    return id>=1&&id<=kPatternCount?names[id-1]:"unknown";
}
inline uint8_t patternId(const char* name) {
    if(!name)return 0;
    for(uint8_t i=1;i<=kPatternCount;++i)if(!strcmp(name,patternName(i)))return i;
    return 0;
}
}
