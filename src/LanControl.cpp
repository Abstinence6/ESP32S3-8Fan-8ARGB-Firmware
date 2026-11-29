#include "LanControl.h"
#if FANARGB_LAN_OTA
#include <esp_system.h>
#include <mbedtls/md.h>
#include <sys/socket.h>
#include <errno.h>
#include <ctype.h>
#include <string.h>
namespace lancontrol {
namespace {
constexpr char kHello[]="FANARGB-LAN-1\n";
int hex(char c){return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;}
bool equal(const uint8_t* a,const uint8_t* b,size_t n){uint8_t d=0;for(size_t i=0;i<n;++i)d|=a[i]^b[i];return d==0;}
uint32_t seq(const uint8_t* p){return (static_cast<uint32_t>(p[0])<<24U)|(static_cast<uint32_t>(p[1])<<16U)|(static_cast<uint32_t>(p[2])<<8U)|p[3];}
void header(uint8_t* p,size_t n,uint32_t c){
    p[0]=static_cast<uint8_t>(n>>8U);p[1]=static_cast<uint8_t>(n);
    p[2]=c>>24U;p[3]=c>>16U;p[4]=c>>8U;p[5]=c;
}
}
Transport& transport(){static Transport t;return t;}
bool Transport::begin(){
    ready_=storage_.begin("lan-control-v1",false);
    if(!ready_)return false;
    keyed_=storage_.getBytesLength("key")==32&&storage_.getBytes("key",key_,32)==32;
    uint8_t any=0;for(auto b:key_)any|=b;
    keyed_=keyed_&&any!=0;return true;
}
bool Transport::setKey(const char* value){
    if(!ready_||active()||!value)return false;
    uint8_t candidate[32]={},any=0;
    if(strcmp(value,"OFF")) {
        if(strlen(value)!=64)return false;
        for(size_t i=0;i<32;++i){
            int a=hex(value[2*i]),b=hex(value[2*i+1]);if(a<0||b<0)return false;
            candidate[i]=static_cast<uint8_t>((a<<4)|b);any|=candidate[i];
        }
        if(!any)return false;
    }
    if(storage_.putBytes("key",candidate,32)!=32)return false;
    memcpy(key_,candidate,32);keyed_=any!=0;suspend();return true;
}
void Transport::status(Stream& out) const{
    out.print(F("LAN READY="));out.print(ready_?1:0);
    out.print(F(" ENABLED="));out.print(keyed_?1:0);
    out.print(F(" ACTIVE="));out.print(active()?1:0);
    out.print(F(" IP="));
    if(WiFi.status()==WL_CONNECTED)out.print(WiFi.localIP().toString().c_str());else out.print("-");
    out.println(F(" PORT=8766"));
}
void Transport::drop(){
    client_.stop();phase_=0;failed_=false;inputSize_=inputAt_=outSize_=wireSize_=wireAt_=rxSize_=0;
    rxNeed_=32;rxSeq_=txSeq_=0;memset(nonce_,0,sizeof(nonce_));
}
void Transport::suspend(){drop();if(listening_){server_.end();listening_=false;}}
bool Transport::proof(uint8_t direction,const uint8_t* data,size_t n,uint8_t* result)const{
    if(n>6+kPayload)return false;
    uint8_t msg[32+1+6+kPayload];
    memcpy(msg,nonce_,32);msg[32]=direction;
    if(n)memcpy(msg+33,data,n);
    const auto* info=mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    return info&&mbedtls_md_hmac(info,key_,32,msg,33+n,result)==0;
}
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
    if(!strcmp(start,"LAN")||!strcmp(start,"OTA"))return false;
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
    if(!ready_||!keyed_||WiFi.status()!=WL_CONNECTED){if(phase_||listening_)suspend();return;}
    if(!listening_){server_.begin();listening_=true;}
    if(!phase_){
        client_=server_.available();if(!client_)return;
        esp_fill_random(nonce_,32);uint8_t hello[sizeof(kHello)-1+32];
        memcpy(hello,kHello,sizeof(kHello)-1);memcpy(hello+sizeof(kHello)-1,nonce_,32);
        queueWire(hello,sizeof(hello));phase_=1;lastActivity_=now;rxNeed_=32;rxSize_=0;
    }
    if(failed_||now-lastActivity_>(phase_==1?5000U:20000U)||!sendPending()){drop();return;}
    if(phase_==1){
        if(wireAt_!=wireSize_)return;
        const int n=receive(rx_+rxSize_,32-rxSize_);
        if(n<0){drop();return;}rxSize_+=n;
        if(rxSize_<32)return;
        uint8_t expected[32],answer[32];
        if(!proof('C',nullptr,0,expected)||!equal(expected,rx_,32)||!proof('S',nullptr,0,answer)||!queueWire(answer,32)){drop();return;}
        phase_=2;lastActivity_=now;rxSize_=0;rxNeed_=6;return;
    }
    if(wireAt_==wireSize_&&outSize_){
        if(txSeq_==UINT32_MAX){drop();return;}
        const size_t n=outSize_>kPayload?kPayload:outSize_;
        header(wire_,n,++txSeq_);memcpy(wire_+6,out_,n);
        if(!proof(2,wire_,n+6,wire_+6+n)){drop();return;}
        wireAt_=0;wireSize_=6+n+32;memmove(out_,out_+n,outSize_-n);outSize_-=n;
    }
    if(inputAt_!=inputSize_)return;
    const int n=receive(rx_+rxSize_,rxNeed_-rxSize_);
    if(n<0){drop();return;}rxSize_+=n;
    if(rxSize_!=rxNeed_)return;
    if(rxNeed_==6){
        const size_t len=(static_cast<size_t>(rx_[0])<<8U)|rx_[1];
        if(!len||len>kPayload||rxSeq_==UINT32_MAX||seq(rx_+2)!=rxSeq_+1){drop();return;}
        rxNeed_=6+len+32;return;
    }
    const size_t len=rxNeed_-38;
    uint8_t expected[32];
    if(!proof(1,rx_,6+len,expected)||!equal(expected,rx_+6+len,32)||!validPayload(rx_+6,len)){drop();return;}
    memcpy(input_,rx_+6,len);inputSize_=len;inputAt_=0;
    ++rxSeq_;rxSize_=0;rxNeed_=6;lastActivity_=now;
}
}
#endif
