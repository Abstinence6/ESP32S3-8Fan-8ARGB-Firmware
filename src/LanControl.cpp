#include "LanControl.h"
#if FANARGB_LAN_OTA
#include <sys/socket.h>
#include <errno.h>
#include <ctype.h>
#include <string.h>
namespace lancontrol {
namespace {
// Protocol version 2 deliberately has no shared secret or authentication.
constexpr char kHello[]="FANARGB-LAN-2\n";
uint32_t seq(const uint8_t* p){return (static_cast<uint32_t>(p[0])<<24U)|(static_cast<uint32_t>(p[1])<<16U)|(static_cast<uint32_t>(p[2])<<8U)|p[3];}
void header(uint8_t* p,size_t n,uint32_t c){
    p[0]=static_cast<uint8_t>(n>>8U);p[1]=static_cast<uint8_t>(n);
    p[2]=c>>24U;p[3]=c>>16U;p[4]=c>>8U;p[5]=c;
}
}
Transport& transport(){static Transport t;return t;}
bool Transport::begin(){
    ready_=storage_.begin("lan-control-v2",false);
    if(!ready_)return false;
    // The new LAN API starts automatically when Wi-Fi is connected.
    // A new explicit USB OFF persists across reboot. Legacy keys are ignored.
    uint8_t value=1;
    const size_t size=storage_.getBytesLength("enabled");
    if(size!=0&&(size!=sizeof(value)||
       storage_.getBytes("enabled",&value,sizeof(value))!=sizeof(value)||value>1)){
        ready_=false;return false;
    }
    enabled_=value!=0;
    return true;
}
bool Transport::setEnabled(bool enabled){
    if(!ready_||active())return false;
    const uint8_t value=enabled?1:0;
    if(storage_.putBytes("enabled",&value,sizeof(value))!=sizeof(value))return false;
    enabled_=enabled;suspend();return true;
}
void Transport::status(Stream& out) const{
    out.print(F("LAN READY="));out.print(ready_?1:0);
    out.print(F(" ENABLED="));out.print(enabled_?1:0);
    out.print(F(" AUTH=0 API=2"));
    out.print(F(" ACTIVE="));out.print(active()?1:0);
    out.print(F(" IP="));
    if(WiFi.status()==WL_CONNECTED)out.print(WiFi.localIP().toString().c_str());else out.print("-");
    out.println(F(" PORT=8766"));
}
void Transport::drop(){
    client_.stop();phase_=0;failed_=false;inputSize_=inputAt_=outSize_=wireSize_=wireAt_=rxSize_=0;
    rxNeed_=0;rxSeq_=txSeq_=0;
}
void Transport::suspend(){drop();if(listening_){server_.end();listening_=false;}}
bool Transport::queueWire(const uint8_t* b,size_t n){
    if(wireSize_!=wireAt_||n>sizeof(wire_))return false;
    memcpy(wire_,b,n);wireSize_=n;wireAt_=0;return true;
}
bool Transport::sendPending(){
    if(wireAt_==wireSize_)return true;
    int n=::send(client_.fd(),wire_+wireAt_,wireSize_-wireAt_,MSG_DONTWAIT);
    if(n<0){if(errno==EAGAIN||errno==EWOULDBLOCK)return true;return false;}
    if(n==0)return false;
    wireAt_+=static_cast<size_t>(n);return true;
}
int Transport::receive(uint8_t* dest,size_t n){
    int got=::recv(client_.fd(),dest,n,MSG_DONTWAIT);
    if(got<0&&(errno==EAGAIN||errno==EWOULDBLOCK))return 0;
    return got>0?got:-1;
}
bool Transport::validPayload(const uint8_t* b,size_t n)const{
    if(n>=7&&b[0]==0xa5&&b[1]==0x5a){
        const uint16_t count=b[3]|(static_cast<uint16_t>(b[4])<<8U);
        return b[2]>=1&&b[2]<=8&&count>=1&&count<=170&&n==7U+3U*count;
    }
    if(n<2||n>240||b[n-1]!='\n')return false;
    char line[240]={};
    for(size_t i=0;i<n-1;++i){
        if(b[i]<32||b[i]>126)return false;
        line[i]=static_cast<char>(toupper(b[i]));
    }
    char* start=line;while(*start==' ')++start;
    char* second=strchr(start,' ');
    if(second){*second++=0;while(*second==' ')++second;}
    // Pump commissioning is physical USB only; allow read-only PUMP?.
    if(!strcmp(start,"LAN")||!strcmp(start,"OTA")||!strcmp(start,"WEB")||!strcmp(start,"PUMP"))return false;
    if(!strcmp(start,"WIFI"))return second&&(!strcmp(second,"STATUS")||!strcmp(second,"CONFIG?"));
    if(!strcmp(start,"MQTT"))return second&&!strcmp(second,"CONFIG?");
    return *start!=0;
}
int Transport::read(){return available()?input_[inputAt_++]:-1;}
size_t Transport::write(const uint8_t* b,size_t n){
    if(!active()||failed_||!b||n>sizeof(out_)-outSize_){failed_=true;return 0;}
    memcpy(out_+outSize_,b,n);outSize_+=n;return n;
}
void Transport::poll(uint32_t now){
    if(!ready_||!enabled_||WiFi.status()!=WL_CONNECTED){if(phase_||listening_)suspend();return;}
    if(!listening_){server_.begin();listening_=true;}
    if(!phase_){
        client_=server_.available();if(!client_)return;
        // A version greeting is not a password. Wait for the matching
        // client greeting before handing ownership of the console to LAN.
        if(!queueWire(reinterpret_cast<const uint8_t*>(kHello),sizeof(kHello)-1)){drop();return;}
        phase_=1;lastActivity_=now;rxNeed_=sizeof(kHello)-1;rxSize_=0;
    }
    if(failed_||now-lastActivity_>(phase_==1?5000U:20000U)||!sendPending()){drop();return;}
    if(phase_==1){
        if(wireAt_!=wireSize_)return;
        const int n=receive(rx_+rxSize_,rxNeed_-rxSize_);
        if(n<0){drop();return;}rxSize_+=n;
        if(rxSize_!=rxNeed_)return;
        if(memcmp(rx_,kHello,sizeof(kHello)-1)!=0){drop();return;}
        phase_=2;lastActivity_=now;rxSize_=0;rxNeed_=6;return;
    }
    if(wireAt_==wireSize_&&outSize_){
        if(txSeq_==UINT32_MAX){drop();return;}
        const size_t n=outSize_>kPayload?kPayload:outSize_;
        header(wire_,n,++txSeq_);memcpy(wire_+6,out_,n);
        wireAt_=0;wireSize_=6+n;memmove(out_,out_+n,outSize_-n);outSize_-=n;
    }
    if(inputAt_!=inputSize_)return;
    const int n=receive(rx_+rxSize_,rxNeed_-rxSize_);
    if(n<0){drop();return;}rxSize_+=n;
    if(rxSize_!=rxNeed_)return;
    if(rxNeed_==6){
        const size_t len=(static_cast<size_t>(rx_[0])<<8U)|rx_[1];
        if(!len||len>kPayload||rxSeq_==UINT32_MAX||seq(rx_+2)!=rxSeq_+1){drop();return;}
        rxNeed_=6+len;return;
    }
    const size_t len=rxNeed_-6;
    if(!validPayload(rx_+6,len)){drop();return;}
    memcpy(input_,rx_+6,len);inputSize_=len;inputAt_=0;
    ++rxSeq_;rxSize_=0;rxNeed_=6;lastActivity_=now;
}
}
#endif
