#pragma once
#include <stdint.h>
#include <math.h>
namespace argbeffects {
enum class Pattern : uint8_t { Gradient=1, Wave, Breathe, Chase, Comet, Scanner, RainbowDrift, Plasma, Fire, Sparkle, Rain, GradientFlow, Ripple, Starfield, ColorWipe, Lava, Aurora, Noise,
    DualComet, Collision, PulseTrain, ColorBands, TheaterChase, TwinkleFade,
    Fireflies, MeteorShower, Ocean, NeonTrail, ColorShift, Interference };
constexpr uint8_t kPatternCount=30;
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
        case Pattern::DualComet: {
            const uint8_t tail=static_cast<uint8_t>(tick-p);
            const uint8_t d=tail&127U;
            mix=(tail&128U)?255:0; intensity=d<42U?255U-d*247U/42U:8U; break;
        }
        case Pattern::Collision: {
            const uint8_t a=triangle(static_cast<uint8_t>(tick))/2U,b=255U-a;
            const uint8_t da=p>a?p-a:a-p,db=p>b?p-b:b-p;
            const uint8_t d=da<db?da:db;
            mix=da<=db?0:255; intensity=d<32U?255U-d*247U/32U:8U; break;
        }
        case Pattern::PulseTrain: {
            const uint8_t w=triangle(static_cast<uint8_t>(p*3U-tick));
            mix=triangle(static_cast<uint8_t>(p+tick/4U));
            intensity=16U+static_cast<uint32_t>(w)*w*239U/65025U; break;
        }
        case Pattern::ColorBands:
            mix=triangle(static_cast<uint8_t>(p*3U-tick))>=128U?255:0; break;
        case Pattern::TheaterChase: {
            const bool lit=(pos+tick/8U)%3U==0;
            mix=lit?0:255; intensity=lit?255:12; break;
        }
        case Pattern::TwinkleFade: {
            const uint32_t epoch=tick/64U;
            mix=noise(pos+epoch*2053U);
            intensity=noise(pos+epoch*4099U)<64U?
                12U+triangle(static_cast<uint8_t>((tick%64U)*4U))*243U/255U:8U;
            break;
        }
        case Pattern::Fireflies: {
            const uint8_t h=noise(pos+1337U),w=triangle(static_cast<uint8_t>(h+tick/2U));
            mix=static_cast<uint8_t>(h*3U);
            intensity=h<80U?8U+static_cast<uint32_t>(w)*w*247U/65025U:8U; break;
        }
        case Pattern::MeteorShower: {
            const uint8_t d=static_cast<uint8_t>(tick*2U-p)%85U;
            mix=d<32U?d*255U/32U:255U; intensity=d<32U?255U-d*247U/32U:8U; break;
        }
        case Pattern::Ocean:
            mix=(wave+triangle(static_cast<uint8_t>(p*2U+tick/2U)))/2U;
            intensity=80U+triangle(static_cast<uint8_t>(p-tick/3U))*175U/255U; break;
        case Pattern::NeonTrail: {
            const uint8_t z=static_cast<uint8_t>(p-tick);
            const uint16_t d=z<256U-z?z:256U-z;
            mix=triangle(static_cast<uint8_t>(p+tick/2U));
            intensity=d<12U?255U:d<64U?12U+(64U-d)*160U/52U:12U; break;
        }
        case Pattern::ColorShift: mix=triangle(static_cast<uint8_t>(tick/2U)); break;
        case Pattern::Interference: {
            const uint8_t a=triangle(static_cast<uint8_t>(p*2U+tick));
            const uint8_t b=triangle(static_cast<uint8_t>(p*3U-tick));
            mix=a>b?a-b:b-a; intensity=32U+static_cast<uint32_t>(a)*b*223U/65025U; break;
        }
    }
    for(uint8_t k=0;k<3;++k) dest[k]=static_cast<uint16_t>(blend(s.primary[k],s.secondary[k],mix))*intensity/255U;
}
inline void render(const Scene& s,uint16_t count,uint32_t nowMs,uint8_t* dest) {
    if (!valid(s)||!dest||!count||count>170) return;
    for(uint16_t i=0;i<count;++i) sample(s,i,count,nowMs,dest+i*3U);
}
// IDs 0..7 are permanent. The new ring mappings ignore virtual gaps;
// spatial mappings use one common 555 x 493 case coordinate system.
enum class Layout : uint8_t { Strip, Mirror, Offset, Sequential, Alternate, Opposite, CenterOut, EdgeIn,
    RingStep, RingAlternate, RingCenterOut, SpatialX, SpatialY, SpatialDiagonal,
    SpatialAntiDiagonal, SpatialRadial, SpatialAngular, SpatialDiamond, SpatialGrid,
    SpatialSpiral, SpatialCross, SpatialCorner, SpatialChecker, SpatialOrbit, SpatialRotatingPlane };
constexpr uint8_t kMaxLayout=24, kFirstSpatialLayout=11;
constexpr uint16_t kCaseWidth=555,kCaseHeight=493;
constexpr float kRingRadius=24.0f;
constexpr float kHubRadius=kRingRadius*0.18f/0.86f;
struct FanGeometry { uint16_t ring=0,hub=0; };
inline bool validFanGeometry(const FanGeometry& fan,uint16_t count) {
    return count>=1 && count<=170 && fan.ring<=170 && fan.hub<=170 &&
           static_cast<uint32_t>(fan.ring)+fan.hub==count;
}
// Physical order is outer LEDs followed by hub LEDs. Rotation is quantized
// independently to each partition's LED count; group reversal reverses only
// that partition. Channel REVERSE remains the controller's output mapping.
// The returned offset uses the case plane: zero at the top, clockwise, Y down.
inline bool fanSpatialPoint(uint16_t led,uint16_t count,const FanGeometry& fan,
                            uint16_t rotation,bool reverse,float& x,float& y) {
    if(!validFanGeometry(fan,count)||led>=count||rotation>359) return false;
    const bool hub=led>=fan.ring;
    const uint16_t n=hub?fan.hub:fan.ring;
    const uint16_t local=hub?led-fan.ring:led;
    const uint16_t shift=static_cast<uint32_t>(rotation)*n/360U;
    const uint16_t rotated=(local+shift)%n;
    const uint16_t index=reverse?n-rotated-1U:rotated;
    constexpr float tau=6.28318530718f;
    const float angle=tau*index/n,radius=hub?kHubRadius:kRingRadius;
    x=radius*sinf(angle);y=-radius*cosf(angle);
    return true;
}
inline bool spatial(uint8_t layout) { return layout>=kFirstSpatialLayout && layout<=kMaxLayout; }
// The old NVS ABI is intentionally kept separately for migration.
struct LegacyGroup {
    Scene scene={};
    uint8_t count=0;
    uint8_t channels[8]={};
    uint8_t layout=0, gap=0, reverseMask=0;
    uint16_t rotation[8]={};
};
struct Group {
    Scene scene={};
    uint8_t count=0;
    uint8_t channels[8]={}; // animation order, 1 based
    uint8_t layout=0, gap=0, reverseMask=0;
    uint16_t rotation[8]={}; // degrees indexed by physical channel
    uint16_t xy[8][2]={}; // ring centers, case units, indexed by channel
};
inline bool validGroup(const Group& g) {
    if(!valid(g.scene)||!g.count||g.count>8||g.layout>kMaxLayout||g.gap>64) return false;
    uint8_t mask=0;
    for(uint8_t i=0;i<g.count;++i) {
        const uint8_t ch=g.channels[i];
        if(!ch||ch>8||(mask&(1U<<(ch-1)))) return false;
        mask|=1U<<(ch-1);
    }
    for(uint8_t i=0;i<8;++i) {
        if(g.rotation[i]>359) return false;
        if(spatial(g.layout) && (g.xy[i][0]<40||g.xy[i][0]>kCaseWidth-40||
                                 g.xy[i][1]<40||g.xy[i][1]>kCaseHeight-40)) return false;
    }
    return (g.reverseMask&static_cast<uint8_t>(~mask))==0;
}
// Geometry of one actual LED; zero is the top of the ring, clockwise.
// Local index already incorporates channel rotation and group reversal.
inline uint16_t spatialIndex(uint8_t layout,float x,float y,float cs=1.0f,float sn=0.0f) {
    constexpr float halfW=kCaseWidth/2.0f,halfH=kCaseHeight/2.0f;
    constexpr float tau=6.28318530718f;
    const float dx=x-halfW,dy=y-halfH;
    float u=0.0f;
    switch(static_cast<Layout>(layout)) {
        case Layout::SpatialX: u=x/kCaseWidth; break;
        case Layout::SpatialY: u=y/kCaseHeight; break;
        case Layout::SpatialDiagonal: u=(x+y)/(kCaseWidth+kCaseHeight); break;
        case Layout::SpatialAntiDiagonal: u=(kCaseWidth-x+y)/(kCaseWidth+kCaseHeight); break;
        case Layout::SpatialRadial: u=sqrtf(dx*dx+dy*dy)/sqrtf(halfW*halfW+halfH*halfH); break;
        case Layout::SpatialAngular: u=atan2f(dx,-dy)/tau; if(u<0)u+=1.0f; break;
        case Layout::SpatialDiamond: u=(fabsf(dx)/halfW+fabsf(dy)/halfH)/2.0f; break;
        case Layout::SpatialGrid: {
            // Continuous two-axis grid, not an alternating channel ID.
            const float a=x*3.0f/kCaseWidth,b=y*3.0f/kCaseHeight;
            u=(1.0f-fabsf(2.0f*(a-floorf(a))-1.0f))*
              (1.0f-fabsf(2.0f*(b-floorf(b))-1.0f)); break;
        }
        case Layout::SpatialSpiral: {
            const float a=atan2f(dx,-dy)/tau;
            const float r=sqrtf(dx*dx+dy*dy)/sqrtf(halfW*halfW+halfH*halfH);
            u=a+1.5f*r;u-=floorf(u);break;
        }
        case Layout::SpatialCross: {
            const float a=fabsf(dx)/halfW,b=fabsf(dy)/halfH;
            u=a<b?a:b;break;
        }
        case Layout::SpatialCorner:
            u=sqrtf(x*x+y*y)/sqrtf(static_cast<float>(kCaseWidth)*kCaseWidth+
                                   static_cast<float>(kCaseHeight)*kCaseHeight);break;
        case Layout::SpatialChecker: {
            const uint8_t col=static_cast<uint8_t>(x*4.0f/kCaseWidth);
            const uint8_t row=static_cast<uint8_t>(y*4.0f/kCaseHeight);
            u=(col+row)%2U?1.0f:0.0f;break;
        }
        case Layout::SpatialOrbit: {
            const float a=dx-halfW*0.65f*cs,b=dy-halfH*0.65f*sn;
            u=sqrtf(a*a+b*b)/(1.65f*sqrtf(halfW*halfW+halfH*halfH));break;
        }
        case Layout::SpatialRotatingPlane:
            u=0.5f+(dx*cs+dy*sn)/(2.0f*sqrtf(halfW*halfW+halfH*halfH));break;
        default: break;
    }
    if(u<0)u=0; else if(u>1)u=1;
    return static_cast<uint16_t>(u*255.0f+0.5f);
}
inline uint16_t ringIndex(uint8_t layout,uint8_t index,uint8_t count) {
    if(count<=1)return 0;
    const uint16_t p=static_cast<uint16_t>(index)*255U/(count-1U);
    if(layout==static_cast<uint8_t>(Layout::RingAlternate))return index%2?255:0;
    if(layout==static_cast<uint8_t>(Layout::RingCenterOut))return p>=128?2U*p-255U:255U-2U*p;
    return p;
}
inline void renderGroup(const Group& g,const uint16_t* counts,uint8_t ch,uint32_t nowMs,uint8_t* dest,
                        const FanGeometry* fans=nullptr) {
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
    if(g.layout>=static_cast<uint8_t>(Layout::RingStep) && !spatial(g.layout)) {
        uint8_t rgb[3]={};
        sample(g.scene,ringIndex(g.layout,index,g.count),256,nowMs,rgb);
        for(uint16_t i=0;i<n;++i)for(uint8_t k=0;k<3;++k)dest[i*3U+k]=rgb[k];
        return;
    }
    if(spatial(g.layout)) {
        constexpr float tau=6.28318530718f;
        const bool reverse=(g.reverseMask&(1U<<(ch-1)))!=0;
        const uint16_t start=reverse?n-shift-1U:shift;
        const float a=tau*start/n,step=(reverse?-tau:tau)/n;
        float sx=sinf(a),cy=cosf(a);
        const float ds=sinf(step),dc=cosf(step);
        // Compute moving-field orientation once per channel, not per LED.
        float cs=1.0f,sn=0.0f;
        if(g.layout>=static_cast<uint8_t>(Layout::SpatialOrbit)) {
            const uint32_t tick=(nowMs/40U)*g.scene.speed;
            const float angle=(g.scene.direction?-tau:tau)*(tick%1024U)/1024.0f;
            cs=cosf(angle);sn=sinf(angle);
        }
        if(fans&&fans[ch-1].hub&&validFanGeometry(fans[ch-1],n)) {
            const auto& fan=fans[ch-1];
            // Two recurrences keep trigonometry outside the per-LED loop.
            // The all-outer path below retains its exact historical math.
            for(uint8_t part=0;part<2;++part) {
                const uint16_t size=part?fan.hub:fan.ring;
                if(!size) continue;
                const uint16_t offset=part?fan.ring:0;
                const uint16_t turn=static_cast<uint32_t>(g.rotation[ch-1])*size/360U;
                const uint16_t first=reverse?size-turn-1U:turn;
                const float angle=tau*first/size,delta=(reverse?-tau:tau)/size;
                const float dsPart=sinf(delta),dcPart=cosf(delta),radius=part?kHubRadius:kRingRadius;
                float sxPart=sinf(angle),cyPart=cosf(angle);
                for(uint16_t i=0;i<size;++i) {
                    const float x=g.xy[ch-1][0]+radius*sxPart;
                    const float y=g.xy[ch-1][1]-radius*cyPart;
                    sample(g.scene,spatialIndex(g.layout,x,y,cs,sn),256,nowMs,dest+(offset+i)*3U);
                    const float nextS=sxPart*dcPart+cyPart*dsPart;
                    cyPart=cyPart*dcPart-sxPart*dsPart;sxPart=nextS;
                }
            }
            return;
        }
        for(uint16_t i=0;i<n;++i) {
            const float x=g.xy[ch-1][0]+kRingRadius*sx;
            const float y=g.xy[ch-1][1]-kRingRadius*cy;
            sample(g.scene,spatialIndex(g.layout,x,y,cs,sn),256,nowMs,dest+i*3U);
            const float nextS=sx*dc+cy*ds;
            cy=cy*dc-sx*ds;sx=nextS;
        }
        return;
    }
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
            default: return; // the additional layouts were handled above
        }
        sample(g.scene,p,length,nowMs,dest+i*3U);
    }
}
}
