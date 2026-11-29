#pragma once
#include "LanOta.h"
#if FANARGB_LAN_OTA
#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>
namespace lancontrol {
constexpr size_t kPayload=1024;
class Transport {
public:
    bool begin();
    bool setKey(const char*);
    void status(Stream&) const;
    void poll(uint32_t now);
    void suspend();
    bool active() const {return phase_==2;}
    int available() const {return active()?static_cast<int>(inputSize_-inputAt_):0;}
    int read();
    int peek() const {return available()?input_[inputAt_]:-1;}
    size_t write(const uint8_t*,size_t);
private:
    bool sendPending();
    int receive(uint8_t*,size_t);
    bool queueWire(const uint8_t*,size_t);
    bool proof(uint8_t direction,const uint8_t* data,size_t n,uint8_t* result) const;
    bool validPayload(const uint8_t*,size_t) const;
    void drop();
    Preferences storage_;
    WiFiServer server_{8766};
    WiFiClient client_;
    uint8_t key_[32]={},nonce_[32]={};
    bool ready_=false,keyed_=false,listening_=false,failed_=false;
    uint8_t phase_=0;
    uint32_t lastActivity_=0,rxSeq_=0,txSeq_=0;
    uint8_t rx_[6+kPayload+32]={};
    size_t rxSize_=0,rxNeed_=32;
    uint8_t input_[kPayload]={};
    size_t inputSize_=0,inputAt_=0;
    uint8_t out_[16384]={};
    size_t outSize_=0;
    uint8_t wire_[6+kPayload+32]={};
    size_t wireSize_=0,wireAt_=0;
};
Transport& transport();
class ControlStream : public Stream {
public:
    explicit ControlStream(Stream& usb):usb_(usb){}
    int available() override {return transport().active()?transport().available():usb_.available();}
    int read() override {return transport().active()?transport().read():usb_.read();}
    int peek() override {return transport().active()?transport().peek():usb_.peek();}
    void flush() override {if(!transport().active()) usb_.flush();}
    size_t write(uint8_t b) override {return write(&b,1);}
    size_t write(const uint8_t* b,size_t n) override {return transport().active()?transport().write(b,n):usb_.write(b,n);}
    void discardUsb() {for(unsigned n=0;n<1024&&usb_.available()>0;++n) usb_.read();}
private:
    Stream& usb_;
};
}
#endif
