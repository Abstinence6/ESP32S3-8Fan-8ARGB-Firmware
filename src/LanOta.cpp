#include "LanOta.h"
#if FANARGB_LAN_OTA
#include "PinMapSettings.h"
#include <esp_system.h>
#include <mbedtls/md.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

namespace lanota {
namespace {
#if FANARGB_LC25_BOARD
#if FAN_DC_PWM_VALIDATED
constexpr char kTarget[] = "FANARGB-OTA-V1:N16R8-LC25-DC";
#else
constexpr char kTarget[] = "FANARGB-OTA-V1:N16R8-LC25-LOCKED";
#endif
#elif FANARGB_N16R8_PROTOTYPE
#if FAN_DC_PWM_VALIDATED
constexpr char kTarget[] = "FANARGB-OTA-V1:N16R8-PROTO2-DC";
#else
constexpr char kTarget[] = "FANARGB-OTA-V1:N16R8-PROTO2-LOCKED";
#endif
#elif FAN_DC_PWM_VALIDATED
constexpr char kTarget[] = "FANARGB-OTA-V1:N16R8-R2-DC";
#else
constexpr char kTarget[] = "FANARGB-OTA-V1:N16R8-R2-LOCKED";
#endif
constexpr uint32_t kMaxImage = 4U * 1024U * 1024U;
constexpr uint32_t kNonceLifetime = 30000;
constexpr uint32_t kIdleLimit = 10000;
constexpr uint32_t kTransferLimit = 180000;
struct Rollback { uint32_t address; uint8_t digest[32]; };

int hexValue(char c) {
    return c >= '0' && c <= '9' ? c-'0' :
           c >= 'a' && c <= 'f' ? c-'a'+10 :
           c >= 'A' && c <= 'F' ? c-'A'+10 : -1;
}
bool decode(const char* hex, uint8_t* out, size_t n) {
    if (!hex || strlen(hex) != n*2) return false;
    for (size_t i=0; i<n; ++i) {
        int a=hexValue(hex[2*i]), b=hexValue(hex[2*i+1]);
        if (a<0 || b<0) return false;
        out[i]=static_cast<uint8_t>((a<<4)|b);
    }
    return true;
}
void encode(const uint8_t* in, size_t n, char* out) {
    const char digits[]="0123456789abcdef";
    for (size_t i=0; i<n; ++i) {
        out[2*i]=digits[in[i]>>4];
        out[2*i+1]=digits[in[i]&15];
    }
    out[2*n]=0;
}
bool equal(const uint8_t* a, const uint8_t* b, size_t n) {
    uint8_t diff=0;
    for (size_t i=0; i<n; ++i) diff |= a[i]^b[i];
    return diff==0;
}
bool decimal(const char* s, size_t& value) {
    if (!s || !*s) return false;
    value=0;
    for (;*s;++s) {
        if (*s<'0' || *s>'9' || value>kMaxImage/10U) return false;
        value=value*10U+(*s-'0');
        if (value>kMaxImage) return false;
    }
    return true;
}
const esp_partition_t* otherSlot() {
    const auto* current=esp_ota_get_running_partition();
    const auto* a=esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, nullptr);
    const auto* b=esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, nullptr);
    if (!current || !a || !b || a->size!=b->size) return nullptr;
    if (current->address==a->address) return b;
    if (current->address==b->address) return a;
    return nullptr;
}
bool safeToStart(FanController& fans, CoolingController& cooling, PcPowerController& pc) {
    if (cooling.calibrationActive() || pc.busy() ||
        pc.state()==PcPowerController::State::On || !fans.pwmFrequency()) return false;
    cooling.abortBenchmarkLease();
    for (uint8_t ch=0; ch<board::kChannelCount; ++ch)
        if (pinmap::fanEnabled(ch) &&
            (!fans.setPercent(ch,100) || fans.getPercent(ch)!=100)) return false;
    return true;
}
} // namespace

const char* targetMarker() { return kTarget; }
Service& service() { static Service value; return value; }

bool Service::begin() {
    // An older board's rollback record must not select its incompatible image.
    ready_=otherSlot()!=nullptr && storage_.begin(board::kLc25 ? "lan-ota-lc25" :
        board::kN16R8Prototype ? "lan-ota-proto2" : "lan-ota-v1", false);
    if (!ready_) return false;
    keyed_=storage_.getBytesLength("key")==sizeof(key_) &&
        storage_.getBytes("key",key_,sizeof(key_))==sizeof(key_);
    // A zero key is the persisted disabled state.
    bool nonzero=false;
    for (uint8_t b:key_) nonzero|=b!=0;
    keyed_=keyed_ && nonzero;
    return true;
}

bool Service::setKey(const char* value) {
    if (!ready_ || uploading_ || rebooting_ || !value) return false;
    uint8_t candidate[32]={};
    if (strcmp(value,"OFF")!=0) {
        if (!decode(value,candidate,sizeof(candidate))) return false;
        bool nonzero=false;
        for (uint8_t b:candidate) nonzero|=b!=0;
        if (!nonzero) return false;
    }
    if (storage_.putBytes("key",candidate,sizeof(candidate))!=sizeof(candidate)) return false;
    memcpy(key_,candidate,sizeof(key_));
    keyed_=strcmp(value,"OFF")!=0;
    nonce_[0]=0;
    client_.stop();
    headerSize_=0;
    if (listening_) { server_.end(); listening_=false; }
    return true;
}
void Service::status(Stream& out) const {
    out.print(F("OTA READY=")); out.print(ready_?1:0);
    out.print(F(" ENABLED=")); out.print(keyed_?1:0);
    out.print(F(" TARGET=")); out.print(kTarget);
    out.print(F(" IP="));
    if (WiFi.status()==WL_CONNECTED) out.print(WiFi.localIP().toString().c_str());
    else out.print("-");
    out.print(F(" PORT=8765 ACTIVE="));
    const auto* running=esp_ota_get_running_partition();
    out.println(running ? running->address : 0U);
}

void Service::respond(const char* status, const char* body, const char* type) {
    if (client_.connected()) {
        client_.printf("HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %u\r\nConnection: close\r\nCache-Control: no-store\r\n\r\n",
                       status,type,static_cast<unsigned>(strlen(body)));
        client_.print(body);
    }
    client_.stop();
    headerSize_=0;
}
void Service::abortUpload(const char* body) {
    if (uploading_) {
        esp_ota_abort(handle_);
        mbedtls_sha256_free(&sha_);
    }
    uploading_=false;
    destination_=nullptr;
    respond("400 Bad Request",body);
}
bool Service::selectBoot(const esp_partition_t* partition) {
    // Record the actual currently running image, not an arbitrary old slot.
    // A subsequent failed transfer cannot make an unverified slot rollbackable.
    const auto* current=esp_ota_get_running_partition();
    Rollback record={};
    if (!current || !partition || current->address==partition->address) return false;
    record.address=current->address;
    if (esp_partition_get_sha256(current,record.digest)!=ESP_OK) return false;
    if (storage_.putBytes("previous",&record,sizeof(record))!=sizeof(record)) return false;
    return esp_ota_set_boot_partition(partition)==ESP_OK;
}
bool Service::rollback(FanController& fans, CoolingController& cooling,
                       PcPowerController& pc, uint32_t now) {
    Rollback record={};
    const auto* previous=otherSlot();
    uint8_t digest[32]={};
    if (!previous || storage_.getBytesLength("previous")!=sizeof(record) ||
        storage_.getBytes("previous",&record,sizeof(record))!=sizeof(record) ||
        record.address!=previous->address ||
        esp_partition_get_sha256(previous,digest)!=ESP_OK ||
        !equal(record.digest,digest,sizeof(digest)) ||
        !safeToStart(fans,cooling,pc) || !selectBoot(previous)) return false;
    respond("200 OK","ROLLBACK_ACCEPTED");
    rebooting_=true; rebootMs_=now;
    return true;
}

bool Service::startRequest(FanController& fans, CoolingController& cooling,
                           PcPowerController& pc, uint32_t now) {
    header_[headerSize_]=0;
    char* save=nullptr;
    char* line=strtok_r(header_,"\r\n",&save);
    if (!line) { respond("400 Bad Request","INVALID_REQUEST"); return false; }
    if (!strcmp(line,"GET /ota/challenge HTTP/1.1") ||
        !strcmp(line,"GET /ota/challenge HTTP/1.0")) {
        uint8_t random[32];
        esp_fill_random(random,sizeof(random));
        encode(random,sizeof(random),nonce_);
        nonceMs_=now;
        char body[240];
        snprintf(body,sizeof(body),"{\"nonce\":\"%s\",\"target\":\"%s\",\"max\":%u}",
                 nonce_,kTarget,static_cast<unsigned>(otherSlot()?otherSlot()->size:0));
        respond("200 OK",body,"application/json");
        return false;
    }
    if (!strcmp(line,"GET / HTTP/1.1") || !strcmp(line,"GET / HTTP/1.0")) {
        respond("200 OK","FanARGB LAN OTA: use FanARGBControl Service > Wi-Fi OTA. Authentication required.");
        return false;
    }
    const bool revert=!strcmp(line,"POST /ota/rollback HTTP/1.1");
    if (!revert && strcmp(line,"POST /ota/upload HTTP/1.1")!=0) {
        respond("404 Not Found","NOT_FOUND"); return false;
    }
    const char *length=nullptr,*nonce=nullptr,*sha=nullptr,*mac=nullptr;
    bool bad=false;
    while ((line=strtok_r(nullptr,"\r\n",&save))) {
        char* colon=strchr(line,':');
        if (!colon) { bad=true; break; }
        *colon++=0;
        while (*colon==' ' || *colon=='\t') ++colon;
        const char** field=nullptr;
        if (!strcasecmp(line,"Content-Length")) field=&length;
        else if (!strcasecmp(line,"X-OTA-Nonce")) field=&nonce;
        else if (!strcasecmp(line,"X-OTA-SHA256")) field=&sha;
        else if (!strcasecmp(line,"X-OTA-MAC")) field=&mac;
        else if (!strcasecmp(line,"Transfer-Encoding") || !strcasecmp(line,"Expect")) {
            bad=true; break;
        }
        if (field) { if (*field) { bad=true; break; } *field=colon; }
    }
    size_t size=0;
    uint8_t claimed[32]={}, signature[32]={}, computed[32]={};
    if (bad || !decimal(length,size) || !nonce || !nonce_[0] ||
        strlen(nonce)!=64 || strcmp(nonce,nonce_) || now-nonceMs_>kNonceLifetime ||
        !decode(sha,claimed,32) || !decode(mac,signature,32) ||
        (revert?size!=0:size<1024)) {
        respond("403 Forbidden","AUTH_OR_LENGTH"); return false;
    }
    char canonical[320];
    const int n=snprintf(canonical,sizeof(canonical),"FANARGB-OTA-1\n%s\n%s\n%s\n%u\n%s",
                       nonce,revert?"rollback":"upload",kTarget,static_cast<unsigned>(size),sha);
    const auto* md=mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (!md || n<0 || static_cast<size_t>(n)>=sizeof(canonical) ||
        mbedtls_md_hmac(md,key_,sizeof(key_),reinterpret_cast<const uint8_t*>(canonical),
                        static_cast<size_t>(n),computed)!=0 ||
        !equal(signature,computed,32)) {
        respond("403 Forbidden","AUTH_FAILED"); return false;
    }
    nonce_[0]=0; // one use, even if the authenticated request is rejected
    if (revert) {
        uint8_t zero[32]={};
        if (!equal(claimed,zero,sizeof(zero))) {
            respond("400 Bad Request","ROLLBACK_HASH"); return false;
        }
        if (!rollback(fans,cooling,pc,now)) respond("409 Conflict","NO_SAFE_ROLLBACK");
        return rebooting_;
    }
    destination_=otherSlot();
    if (!destination_ || size>destination_->size || !safeToStart(fans,cooling,pc)) {
        respond("409 Conflict","NOT_SAFE_OR_NO_SLOT"); return false;
    }
    // Do not erase/overwrite the running partition or NVS. Sequential erase
    // avoids a single long full-slot erase in the watchdog-controlled loop.
    if (esp_ota_begin(destination_,OTA_WITH_SEQUENTIAL_WRITES,&handle_)!=ESP_OK) {
        respond("500 Internal Server Error","OTA_BEGIN_FAILED"); return false;
    }
    expected_=size; received_=0; markerMatch_=0; markerFound_=false;
    memcpy(expectedHash_,claimed,sizeof(claimed));
    mbedtls_sha256_init(&sha_);
    if (mbedtls_sha256_starts_ret(&sha_,0)!=0) {
        esp_ota_abort(handle_); mbedtls_sha256_free(&sha_);
        respond("500 Internal Server Error","SHA_INIT_FAILED"); return false;
    }
    uploading_=true; startedMs_=activityMs_=now;
    return true;
}

bool Service::poll(FanController& fans, CoolingController& cooling,
                   PcPowerController& pc, uint32_t now) {
    if (rebooting_) {
        if (now-rebootMs_>=300U) esp_restart();
        return true;
    }
    if (!ready_ || !keyed_ || WiFi.status()!=WL_CONNECTED) {
        if (uploading_) abortUpload("LINK_LOST");
        else client_.stop();
        if (listening_) { server_.end(); listening_=false; }
        nonce_[0]=0; headerSize_=0;
        return false;
    }
    if (!listening_) { server_.begin(); listening_=true; }
    if (!uploading_ && !client_.connected() && !client_.available()) {
        client_.stop();
        client_=server_.available();
        headerSize_=0; startedMs_=activityMs_=now;
        if (!client_) return false;
    }
    if (now-activityMs_>kIdleLimit || now-startedMs_>kTransferLimit) {
        if (uploading_) abortUpload("TIMEOUT");
        else respond("408 Request Timeout","TIMEOUT");
        return false;
    }
    if (!uploading_) {
        // Bounded nonblocking header processing; normal cooling runs between polls.
        while (client_.available() && headerSize_<sizeof(header_)-1) {
            int value=client_.read();
            if (value<0) break;
            if (value==0) { respond("400 Bad Request","INVALID_HEADER"); return false; }
            header_[headerSize_++]=static_cast<char>(value);
            activityMs_=now;
            if (headerSize_>=4 && !memcmp(header_+headerSize_-4,"\r\n\r\n",4))
                return startRequest(fans,cooling,pc,now);
        }
        if (headerSize_>=sizeof(header_)-1) respond("431 Request Header Fields Too Large","HEADER_LIMIT");
        return false;
    }
    if (pc.busy() || pc.state()==PcPowerController::State::On) {
        abortUpload("PC_RUNNING"); return false;
    }
    if (!client_.connected() && !client_.available()) {
        abortUpload("INCOMPLETE"); return false;
    }
    uint8_t block[4096];
    size_t wanted=expected_-received_;
    if (wanted>sizeof(block)) wanted=sizeof(block);
    const int available=client_.available();
    if (available<=0) return true;
    if (wanted>static_cast<size_t>(available)) wanted=static_cast<size_t>(available);
    const int got=client_.read(block,wanted);
    if (got<=0) return true;
    const size_t count=static_cast<size_t>(got);
    if (mbedtls_sha256_update_ret(&sha_,block,count)!=0 ||
        esp_ota_write(handle_,block,count)!=ESP_OK) {
        abortUpload("WRITE_FAILED"); return false;
    }
    // Check the build target marker, including its terminator. This protects
    // against accidental wrong-board images; HMAC is the authorization.
    for (size_t i=0; i<count && !markerFound_; ++i) {
        if (block[i]==static_cast<uint8_t>(kTarget[markerMatch_])) {
            if (++markerMatch_==sizeof(kTarget)) markerFound_=true;
        } else markerMatch_=block[i]==static_cast<uint8_t>(kTarget[0])?1:0;
    }
    received_+=count; activityMs_=now;
    if (received_!=expected_) return true;
    uint8_t digest[32]={};
    if (mbedtls_sha256_finish_ret(&sha_,digest)!=0 ||
        !equal(digest,expectedHash_,32) || !markerFound_) {
        abortUpload("HASH_OR_TARGET_MISMATCH"); return false;
    }
    mbedtls_sha256_free(&sha_);
    uploading_=false;
    // esp_ota_end checks the image; only after this and SHA verification can
    // the new slot become bootable. Keep NVS and old application untouched.
    if (esp_ota_end(handle_)!=ESP_OK || !selectBoot(destination_)) {
        respond("500 Internal Server Error","IMAGE_OR_BOOT_FAILED"); return false;
    }
    respond("200 OK","UPDATE_ACCEPTED");
    rebooting_=true; rebootMs_=now;
    return true;
}
} // namespace lanota
#endif
