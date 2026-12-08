#include "C6LanAuth.h"
#include <Arduino.h>
#include <Preferences.h>
#include <cstring>
#include <cstdio>
#if defined(ARDUINO_ARCH_ESP32) || defined(FANARGB_TEST_C6_AUTH)
#define LIGHT_LAN_CRYPTO 1
#include <mbedtls/base64.h>
#include <mbedtls/gcm.h>
#include <mbedtls/hkdf.h>
#include <mbedtls/sha256.h>
#ifdef ARDUINO_ARCH_ESP32
#include <esp_random.h>
#else
#include <sys/random.h>
#endif
#endif

namespace lightlan {
namespace {
struct Record { uint32_t version = 0x4c413101; uint8_t key[32] = {}; uint32_t crc = 0; };
Preferences store;
Record record;
bool ready, paired, usable;
char keyId[17] = "-";
uint32_t generation;

void wipe(void* memory, size_t count) {
    volatile uint8_t* p = static_cast<volatile uint8_t*>(memory);
    while (count--) *p++ = 0;
}
uint32_t checksum(const Record& value) {
    const auto* p = reinterpret_cast<const uint8_t*>(&value);
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < offsetof(Record, crc); ++i) {
        crc ^= p[i];
        for (unsigned bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1U)));
    }
    return ~crc;
}
bool nonzero(const uint8_t* bytes, size_t count) {
    uint8_t value = 0;
    while (count--) value |= *bytes++;
    return value != 0;
}
[[maybe_unused]] void hex(const uint8_t* bytes, size_t count, char* out) {
    constexpr char digits[] = "0123456789abcdef";
    for (size_t i = 0; i < count; ++i) { out[2*i] = digits[bytes[i] >> 4]; out[2*i+1] = digits[bytes[i] & 15]; }
    out[2*count] = 0;
}
bool decode(const char* text, uint8_t* bytes, size_t count) {
    if (!text || strlen(text) != 2*count) return false;
    for (size_t i = 0; i < 2*count; ++i) {
        const char c = text[i];
        const int value = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (value < 0) return false;
        if (!(i & 1U)) bytes[i/2] = uint8_t(value << 4); else bytes[i/2] |= uint8_t(value);
    }
    return true;
}
void identify() {
    strcpy(keyId, "-");
#ifdef LIGHT_LAN_CRYPTO
    uint8_t hash[32];
    if (usable && !mbedtls_sha256(record.key, sizeof(record.key), hash, 0)) hex(hash, 8, keyId);
    wipe(hash, sizeof(hash));
#endif
}
}

void authBegin() {
    record = {};
    ready = store.begin("light-c6-auth", false);
    Record loaded;
    const size_t storedSize = ready ? store.getBytesLength("key") : 0;
    const bool valid = ready && storedSize == sizeof(loaded) &&
        store.getBytes("key", &loaded, sizeof(loaded)) == sizeof(loaded) &&
        loaded.version == record.version && loaded.crc == checksum(loaded);
    usable = valid && nonzero(loaded.key, sizeof(loaded.key));
    // A damaged pairing record never silently restores unauthenticated control.
    // USB SET/CLEAR is the only recovery from an unreadable persisted key.
    paired = !ready || (storedSize && !valid) || usable;
    if (usable) record = loaded;
    wipe(&loaded, sizeof(loaded));
    ++generation;
    identify();
}
bool authPaired() { return paired; }
const char* authKeyId() { return keyId; }
uint32_t authGeneration() { return generation; }
bool authConsole(const char* command, char*& arguments, Stream& out) {
    if (strcmp(command, "LANAUTH") && strcmp(command, "LANAUTH?")) return false;
    auto next = [&] { return strtok_r(nullptr, " \t", &arguments); };
    const char* op = next();
    if (!strcmp(command, "LANAUTH?") && !op) {
        out.print(F("LANAUTH V=1 PAIRED=")); out.print(paired ? 1 : 0);
        out.print(F(" KEY_ID=")); out.println(keyId);
        return true;
    }
    Record candidate;
    const bool clear = op && !strcmp(op, "CLEAR");
    bool valid = clear && !next();
    if (op && !strcmp(op, "SET")) {
        const char* key = next();
        valid = decode(key, candidate.key, sizeof(candidate.key)) && nonzero(candidate.key, sizeof(candidate.key)) && !next();
    }
    if (strcmp(command, "LANAUTH") || !valid) out.println(F("ERR LANAUTH arguments"));
#ifndef LIGHT_LAN_CRYPTO
    else out.println(F("ERR LANAUTH crypto unavailable"));
#else
    else {
        candidate.crc = checksum(candidate);
        if (!ready || store.putBytes("key", &candidate, sizeof(candidate)) != sizeof(candidate)) out.println(F("ERR LANAUTH NVS"));
        else {
            wipe(&record, sizeof(record)); record = candidate;
            paired = usable = !clear; ++generation; identify();
            if (clear) out.println(F("OK LANAUTH_CLEARED"));
            else { out.print(F("OK LANAUTH KEY_ID=")); out.println(keyId); }
        }
    }
#endif
    wipe(&candidate, sizeof(candidate));
    return true;
}

void SecureSession::reset() {
    wipe(requestKey_, sizeof(requestKey_)); wipe(replyKey_, sizeof(replyKey_));
    wipe(client_, sizeof(client_)); wipe(device_, sizeof(device_)); wipe(scratch_, sizeof(scratch_));
    id_[0] = clientHex_[0] = deviceHex_[0] = 0;
    counter_ = 0; started_ = confirmed_ = awaitingReply_ = false;
}
bool SecureSession::derive(const uint8_t* shared) {
#ifdef LIGHT_LAN_CRYPTO
    uint8_t salt[32]; memcpy(salt, client_, 16); memcpy(salt + 16, device_, 16);
    char info[64];
    const auto* md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    for (unsigned direction = 0; direction < 2; ++direction) {
        const int n = snprintf(info, sizeof(info), "FANARGB-LAN-SEC-1|%s|%s", id_, direction ? "D2C" : "C2D");
        if (n <= 0 || size_t(n) >= sizeof(info) || mbedtls_hkdf(md, salt, sizeof(salt), shared, 32,
            reinterpret_cast<const uint8_t*>(info), size_t(n), direction ? replyKey_ : requestKey_, 32)) return false;
    }
    return true;
#else
    (void)shared; return false;
#endif
}
bool SecureSession::start(const char* deviceId, const char* clientHex, char* out, size_t cap, size_t& size) {
    if (started_ || !usable || !deviceId || strlen(deviceId) != 12 || !decode(clientHex, client_, 16)) return false;
    uint8_t id[6]; if (!decode(deviceId, id, sizeof(id))) return false;
    strcpy(id_, deviceId); strcpy(clientHex_, clientHex);
#ifdef LIGHT_LAN_CRYPTO
#ifdef ARDUINO_ARCH_ESP32
    esp_fill_random(device_, sizeof(device_));
#else
    if (getrandom(device_, sizeof(device_), 0) != ssize_t(sizeof(device_))) return false;
#endif
    hex(device_, sizeof(device_), deviceHex_);
    if (!derive(record.key)) { reset(); return false; }
    const int n = snprintf(out, cap, "LANSEC READY V=1 DEVICE_ID=%s KEY_ID=%s CLIENT=%s DEVICE=%s\r\n",
                           id_, keyId, clientHex_, deviceHex_);
    if (n < 0 || size_t(n) >= cap) { reset(); return false; }
    size = size_t(n); started_ = true; return true;
#else
    (void)out; (void)cap; (void)size; return false;
#endif
}
size_t SecureSession::aad(char* out, size_t cap, const char* direction) const {
    const int n = snprintf(out, cap, "FANARGB-LAN-SEC-1|%s|%s|%s|%s|%lu", id_, clientHex_, deviceHex_, direction,
                           static_cast<unsigned long>(counter_));
    return n > 0 && size_t(n) < cap ? size_t(n) : 0;
}
bool SecureSession::decrypt(const uint8_t* frame, size_t count, char* command, size_t& size) {
#ifdef LIGHT_LAN_CRYPTO
    if (!started_ || awaitingReply_ || counter_ == UINT32_MAX || count < 12 || count > 2048 ||
        memcmp(frame, "LANSEC ", 7) || frame[count-1] != '\n') return false;
    size_t at = 7;
    uint32_t sequence = 0;
    if (frame[at] < '1' || frame[at] > '9') return false;
    while (at < count && frame[at] != ' ') {
        const uint8_t c = frame[at++];
        if (c < '0' || c > '9' || sequence > (UINT32_MAX - (c-'0')) / 10U) return false;
        sequence = sequence * 10U + c-'0';
    }
    if (++at >= count || sequence != counter_ + 1) return false;
    // Canonical alphabet and padding. Whitespace and hidden delimiters are rejected.
    const size_t encoded = count - at - 1;
    if (!encoded || encoded % 4 || encoded > 4*((kSecureCommand+16+2)/3)) return false;
    for (size_t i = 0; i < encoded; ++i) {
        const uint8_t c = frame[at+i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '+' || c == '/') continue;
        if (c != '=' || i + 2 < encoded || (i + 1 < encoded && frame[at+i+1] != '=')) return false;
    }
    size_t decoded = 0;
    if (mbedtls_base64_decode(scratch_, sizeof(scratch_), &decoded, frame + at, encoded) || decoded <= 16 ||
        decoded > kSecureCommand + 16) return false;
    counter_ = sequence;
    uint8_t iv[12]; memcpy(iv, device_, 8);
    for (unsigned i = 0; i < 4; ++i) iv[8+i] = uint8_t(counter_ >> (24-8*i));
    char additional[160]; const size_t n = aad(additional, sizeof(additional), "C2D");
    mbedtls_gcm_context gcm; mbedtls_gcm_init(&gcm);
    const int result = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, requestKey_, 256) ||
        mbedtls_gcm_auth_decrypt(&gcm, decoded-16, iv, sizeof(iv), reinterpret_cast<uint8_t*>(additional), n,
            scratch_ + decoded-16, 16, scratch_, reinterpret_cast<uint8_t*>(command));
    mbedtls_gcm_free(&gcm); wipe(scratch_, decoded);
    if (result) { wipe(command, kSecureCommand); return false; }
    size = decoded-16; command[size] = 0;
    for (size_t i = 0; i < size; ++i) if (command[i] < 32 || command[i] > 126) { wipe(command, size); return false; }
    awaitingReply_ = true; return true;
#else
    (void)frame; (void)count; (void)command; (void)size; return false;
#endif
}
bool SecureSession::encrypt(const char* reply, size_t count, char* out, size_t cap, size_t& size) {
#ifdef LIGHT_LAN_CRYPTO
    if (!started_ || !awaitingReply_ || !count || count > kSecureReply) return false;
    uint8_t iv[12]; memcpy(iv, device_, 8);
    for (unsigned i = 0; i < 4; ++i) iv[8+i] = uint8_t(counter_ >> (24-8*i));
    char additional[160]; const size_t n = aad(additional, sizeof(additional), "D2C");
    mbedtls_gcm_context gcm; mbedtls_gcm_init(&gcm);
    const int result = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, replyKey_, 256) ||
        mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_ENCRYPT, count, iv, sizeof(iv), reinterpret_cast<uint8_t*>(additional), n,
            reinterpret_cast<const uint8_t*>(reply), scratch_, 16, scratch_ + count);
    mbedtls_gcm_free(&gcm);
    if (result) return false;
    const int prefix = snprintf(out, cap, "LANSEC %lu ", static_cast<unsigned long>(counter_));
    size_t encoded = 0;
    if (prefix <= 0 || size_t(prefix) >= cap || cap-size_t(prefix) < 3 ||
        mbedtls_base64_encode(reinterpret_cast<uint8_t*>(out+prefix), cap-size_t(prefix)-1, &encoded, scratch_, count+16)) return false;
    wipe(scratch_, count+16);
    size = size_t(prefix)+encoded; out[size++] = '\n';
    awaitingReply_ = false; return true;
#else
    (void)reply; (void)count; (void)out; (void)cap; (void)size; return false;
#endif
}
}
