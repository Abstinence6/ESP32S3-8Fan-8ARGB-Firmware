#pragma once
#include <Preferences.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// A portable, opaque desktop metadata snapshot. It never participates in
// cooling, GPIO configuration, PWM, effects or protection decisions.
class PortableMetadata {
public:
    enum class Owner : uint8_t { Console, Web, Lan };
    static constexpr uint16_t Capacity = 4096;
    static constexpr uint16_t ChunkSize = 96;
    static constexpr uint32_t TimeoutMs = 15000;
    static uint32_t crc32(const uint8_t* data, size_t size) {
        uint32_t crc = 0xffffffffU;
        for (size_t i=0;i<size;++i) {
            crc ^= data[i];
            for (uint8_t b=0;b<8;++b)
                crc = (crc>>1U) ^ ((crc&1U) ? 0xedb88320U : 0U);
        }
        return crc ^ 0xffffffffU;
    }
    bool begin() {
        cancel();
        saved_.size=0;saved_.crc=0;
        ready_=storage_.begin("case-meta-v1",false);
        if (!ready_) return false;
        const size_t n=storage_.getBytesLength("snapshot");
        if (!n) return true;
        if (n<HeaderSize || n>sizeof(saved_) ||
            storage_.getBytes("snapshot",&saved_,n)!=n ||
            saved_.magic!=Magic || saved_.version!=1 ||
            !saved_.size || saved_.size>Capacity || n!=HeaderSize+saved_.size ||
            !saved_.crc || crc32(saved_.data,saved_.size)!=saved_.crc) {
            ready_=false;saved_.size=0;saved_.crc=0;
        }
        return ready_;
    }
    bool ready() const { return ready_; }
    uint16_t size() const { return saved_.size; }
    uint32_t crc() const { return saved_.crc; }
    const uint8_t* data() const { return saved_.data; }
    void cancel() { active_=false;received_=0; }
    void cancelOwner(Owner owner) { if(active_ && owner_==owner)cancel(); }
    void expire(uint32_t now) {
        if (active_ && now-last_>TimeoutMs) cancel();
    }
    bool start(uint32_t base,uint16_t size,uint32_t crc,uint32_t now,Owner owner=Owner::Console) {
        expire(now);
        if (!ready_ || active_ || base!=saved_.crc || !size || size>Capacity || !crc) return false;
        staged_.magic=Magic;staged_.version=1;staged_.size=size;staged_.crc=crc;
        received_=0;last_=now;active_=true;owner_=owner;return true;
    }
    bool append(uint32_t crc,uint16_t offset,const uint8_t* bytes,uint16_t n,uint32_t now,Owner owner=Owner::Console) {
        expire(now);
        if (!active_ || owner_!=owner || crc!=staged_.crc || offset!=received_ ||
            !bytes || !n || n>ChunkSize || n>staged_.size-received_) return false;
        memcpy(staged_.data+received_,bytes,n);
        received_+=n;last_=now;return true;
    }
    bool commit(uint32_t crc,uint32_t now,Owner owner=Owner::Console) {
        expire(now);
        if (!active_ || owner_!=owner || crc!=staged_.crc) return false;
        if (received_!=staged_.size || crc32(staged_.data,staged_.size)!=crc) {
            cancel();return false;
        }
        // A single NVS blob replacement; no flash writes during staging.
        // Do not update the in-memory authoritative record on NVS failure.
        const bool same=saved_.size==staged_.size && saved_.crc==crc &&
            memcmp(saved_.data,staged_.data,staged_.size)==0;
        const size_t n=HeaderSize+staged_.size;
        if (!same && storage_.putBytes("snapshot",&staged_,n)!=n) {
            cancel();return false;
        }
        memcpy(&saved_,&staged_,n);cancel();return true;
    }
    void cancel(uint32_t crc,Owner owner=Owner::Console) { if (active_ && owner_==owner && staged_.crc==crc) cancel(); }
private:
    static constexpr uint32_t Magic=0x3141544dU; // MTA1
    struct Record {
        uint32_t magic=Magic;
        uint16_t version=1,size=0;
        uint32_t crc=0;
        uint8_t data[Capacity]={};
    };
    static constexpr size_t HeaderSize=offsetof(Record,data);
    static_assert(HeaderSize==12,"Unexpected metadata header layout");
    Preferences storage_;
    Record saved_,staged_;
    uint16_t received_=0;
    uint32_t last_=0;
    bool ready_=false,active_=false;
    Owner owner_=Owner::Console;
};
