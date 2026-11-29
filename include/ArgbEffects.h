#pragma once
#include <stdint.h>
namespace argbeffects {
enum class Pattern : uint8_t { Gradient=1, Wave, Breathe, Chase, Comet, Scanner, RainbowDrift, Plasma, Fire, Sparkle, Rain, GradientFlow, Ripple, Starfield, ColorWipe, Lava, Aurora, Noise };
constexpr uint8_t kPatternCount=18;
constexpr uint16_t kMaxVirtualPixels=8U*170U+7U*64U;
struct Scene {
    uint8_t pattern=1;
    uint8_t primary[3]={20,160,255};
    uint8_t secondary[3]={255,50,140};
    uint8_t speed=3;
    uint8_t brightness=64;
    uint8_t direction=0;
};
inline Scene defaults() { return Scene{}; }
inline bool valid(const Scene& s) {
    return s.pattern>=1 && s.pattern<=kPatternCount && s.speed>=1 && s.speed<=10 && s.direction<=1;
}
inline uint8_t blend(uint8_t a,uint8_t b,uint8_t w) {
    return static_cast<uint8_t>((static_cast<uint16_t>(a)*(255U-w)+static_cast<uint16_t>(b)*w+127U)/255U);
}
inline uint8_t triangle(uint8_t p) { return p<128U?p*2U:(255U-p)*2U; }
inline uint8_t noise(uint32_t x) {
    x^=x>>16U; x*=0x7feb352dUL; x^=x>>15U; x*=0x846ca68bUL; x^=x>>16U; return static_cast<uint8_t>(x);
}
inline void sample(const Scene& s,uint16_t pos,uint16_t total,uint32_t nowMs,uint8_t* dest) {
    if (!valid(s)||!dest||!total||total>kMaxVirtualPixels||pos>=total) return;
    if(s.direction) pos=total-1U-pos;
    const uint32_t tick=(nowMs/40U)*s.speed;
    const uint8_t p=pos*255UL/(total>1?total-1:1);
    const uint8_t phase=static_cast<uint8_t>(tick+pos*256UL/total);
    const uint8_t wave=triangle(phase);
    const uint16_t head=(tick/3U)%total;
    const uint16_t dist=pos>head?pos-head:head-pos;
    const uint16_t wrapped=dist<total-dist?dist:total-dist;
    const uint16_t width=total<6?1:total/6;
    uint8_t mix=p,intensity=255;
    switch(static_cast<Pattern>(s.pattern)) {
        case Pattern::Gradient: break;
        case Pattern::Wave: mix=wave; break;
        case Pattern::Breathe: intensity=24U+triangle(static_cast<uint8_t>(tick))*231U/255U; break;
        case Pattern::Chase: mix=0; intensity=wrapped>=width?0:255U-wrapped*255U/width; break;
        case Pattern::Comet: {
            const uint16_t tail=(head+total-pos)%total;
            mix=tail>=width?255:tail*255U/width;
            intensity=tail>=width?0:255U-tail*255U/width; break;
        }
        case Pattern::Scanner: {
            const uint16_t scan=triangle(static_cast<uint8_t>(tick))*static_cast<uint32_t>(total-1)/255U;
            const uint16_t d=pos>scan?pos-scan:scan-pos;
            mix=0; intensity=d>=width?0:255U-d*255U/width; break;
        }
        case Pattern::RainbowDrift:
            for(uint8_t k=0;k<3;++k) dest[k]=triangle(static_cast<uint8_t>(phase+k*85U));
            return;
        case Pattern::Plasma: mix=(wave+triangle(static_cast<uint8_t>(tick/2U+p*3U)))/2U; break;
        case Pattern::Fire: mix=(wave+noise(pos+tick/5U*4099U))/2U; intensity=120U+mix*135U/255U; break;
        case Pattern::Sparkle: mix=noise(pos+tick/8U*4099U); intensity=mix>225?255:22; break;
        case Pattern::Rain: mix=0; intensity=triangle(static_cast<uint8_t>(p*7U-tick*3U))>195?220:20; break;
        case Pattern::GradientFlow: mix=triangle(static_cast<uint8_t>(p+tick)); break;
        case Pattern::Ripple: mix=triangle(static_cast<uint8_t>((p<128?128-p:p-128)*4U-tick)); break;
        case Pattern::Starfield: mix=noise(pos+tick/18U*2053U); intensity=mix>244?255:8; break;
        case Pattern::ColorWipe: mix=p<triangle(static_cast<uint8_t>(tick))?0:255; break;
        case Pattern::Lava: mix=triangle(static_cast<uint8_t>(p*2U+tick/2U+wave/3U)); break;
        case Pattern::Aurora: mix=wave; intensity=90U+triangle(static_cast<uint8_t>(p*2U-tick/3U))*165U/255U; break;
        case Pattern::Noise: mix=noise(pos/3U+tick/12U*4099U); break;
    }
    for(uint8_t k=0;k<3;++k) dest[k]=static_cast<uint16_t>(blend(s.primary[k],s.secondary[k],mix))*intensity/255U;
}
inline void render(const Scene& s,uint16_t count,uint32_t nowMs,uint8_t* dest) {
    if (!valid(s)||!dest||!count||count>170) return;
    for(uint16_t i=0;i<count;++i) sample(s,i,count,nowMs,dest+i*3U);
}
enum class Layout : uint8_t { Strip, Mirror, Offset, Sequential, Alternate, Opposite, CenterOut, EdgeIn };
struct Group {
    Scene scene={};
    uint8_t count=0;
    uint8_t channels[8]={}; // animation order, 1 based
    uint8_t layout=0, gap=0, reverseMask=0;
    uint16_t rotation[8]={}; // degrees indexed by physical channel
};
inline bool validGroup(const Group& g) {
    if(!valid(g.scene)||!g.count||g.count>8||g.layout>7||g.gap>64) return false;
    uint8_t mask=0;
    for(uint8_t i=0;i<g.count;++i) {
        const uint8_t ch=g.channels[i];
        if(!ch||ch>8||(mask&(1U<<(ch-1)))) return false;
        mask|=1U<<(ch-1);
    }
    for(uint8_t i=0;i<8;++i) if(g.rotation[i]>359) return false;
    return (g.reverseMask&static_cast<uint8_t>(~mask))==0;
}
inline void renderGroup(const Group& g,const uint16_t* counts,uint8_t ch,uint32_t nowMs,uint8_t* dest) {
    if(!validGroup(g)||!counts||!dest||!ch||ch>8) return;
    uint16_t total=0,offset=0,longest=1; uint8_t index=8;
    for(uint8_t j=0;j<g.count;++j) {
        const uint16_t n=counts[g.channels[j]-1];
        if(!n||n>170) return;
        if(g.channels[j]==ch) { offset=total; index=j; }
        if(n>longest) longest=n;
        total+=n; if(j+1<g.count) total+=g.gap;
    }
    if(index==8||total>kMaxVirtualPixels) return;
    const uint16_t n=counts[ch-1];
    const uint16_t shift=static_cast<uint32_t>(g.rotation[ch-1])*n/360U;
    for(uint16_t i=0;i<n;++i) {
        const uint16_t rotated=(i+shift)%n;
        const uint16_t local=(g.reverseMask&(1U<<(ch-1)))?n-rotated-1:rotated;
        uint16_t p=offset+local,length=total;
        switch(static_cast<Layout>(g.layout)) {
            case Layout::Strip: break;
            case Layout::Mirror: p=local; length=n; break;
            case Layout::Offset: length=longest; p=(local+static_cast<uint32_t>(index)*length/g.count)%length; break;
            case Layout::Sequential: p=offset+n/2; break;
            case Layout::Alternate: p=index%2?n-local-1:local; length=n; break;
            case Layout::Opposite: p=index>=(g.count+1U)/2U?offset+n-local-1:offset+local; break;
            case Layout::CenterOut: p=static_cast<uint16_t>(p*2U>=total-1U?p*2U-(total-1U):(total-1U)-p*2U); break;
            case Layout::EdgeIn: p=total-1U-static_cast<uint16_t>(p*2U>=total-1U?p*2U-(total-1U):(total-1U)-p*2U); break;
        }
        sample(g.scene,p,length,nowMs,dest+i*3U);
    }
}
}
