#pragma once
#include "LightPins.h"
#include "MetadataWire.h"
#include <strings.h>

namespace lightota {
#ifndef FANARGB_LIGHT_OTA_PORT
#define FANARGB_LIGHT_OTA_PORT 8765
#endif
constexpr unsigned kPort = FANARGB_LIGHT_OTA_PORT, kWindowMs = 90000, kLocalWindowMs = 45000;
#ifndef FANARGB_LIGHT_OTA_VERSION
#define FANARGB_LIGHT_OTA_VERSION 3
#endif
static_assert(FANARGB_LIGHT_OTA_VERSION > 0 && FANARGB_LIGHT_OTA_VERSION <= UINT32_MAX,
              "C6 Light OTA release counter must be a positive uint32");
// Legacy wire layout: imagePins is an immutable image compatibility tag,
// never the configured or effective map from NVS.
struct Identity { char target[40]; int8_t imagePins[8]; uint32_t version; };
static_assert(sizeof(Identity) == 52, "unexpected app descriptor layout");
constexpr Identity kIdentity = {
#if ARDUINO_USB_CDC_ON_BOOT
    "FANARGB-OTA-V1:ESP32C6-LIGHT-CDC",
#else
    "FANARGB-OTA-V1:ESP32C6-LIGHT-UART",
#endif
    {LIGHT_ARGB_GPIOS}, FANARGB_LIGHT_OTA_VERSION
};
constexpr size_t kIdentityOffset = 0x120, kPrefixSize = kIdentityOffset + sizeof(Identity);
#ifdef FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
constexpr char kBoard[] = "WAVESHARE_ESP32_C6_ZERO";
struct BoardIdentity { Identity ota; char marker[24]; };
static_assert(sizeof(BoardIdentity) == 76, "unexpected board descriptor layout");
constexpr BoardIdentity kBoardIdentity = {kIdentity, "FANARGB-WS-C6-ZERO-V1"};
constexpr size_t kUpdatePrefixSize = kIdentityOffset + sizeof(BoardIdentity);
#else
constexpr size_t kUpdatePrefixSize = kPrefixSize;
#endif
inline bool decode(const char* hex, uint8_t* out, size_t count) {
    if (!hex || strlen(hex) != count * 2) return false;
    for (size_t i = 0; i < count; ++i) {
        const int hi = metadatawire::nibble(hex[i * 2]), lo = metadatawire::nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}
inline uint32_t le32(const uint8_t* bytes) {
    return uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) | (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24);
}
inline bool validImagePrefix(const uint8_t* image) {
    return image[0] == 0xe9 && image[1] && image[12] == 13 && image[13] == 0 &&
           le32(image + 28) >= kPrefixSize - 32 && le32(image + 32) == 0xabcd5432 &&
           !memcmp(image + kIdentityOffset, &kIdentity, 48) &&
           le32(image + kIdentityOffset + 48) > kIdentity.version;
}
inline bool validUpdatePrefix(const uint8_t* image, size_t size) {
    if (size != kUpdatePrefixSize || le32(image + 28) < size - 32) return false;
#ifdef FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
    if (memcmp(image + kPrefixSize, kBoardIdentity.marker, sizeof(kBoardIdentity.marker))) return false;
#endif
    return validImagePrefix(image);
}
struct Request { uint32_t size = 0; uint8_t hash[32] = {}, signature[64] = {}; };
inline bool parseRequest(char* header, uint32_t maxSize, Request& out, bool local = false) {
    char* end = strstr(header, "\r\n");
    if (!end) return false;
    *end = 0;
    if (strcmp(header, local ? "POST /ota/local HTTP/1.1" : "POST /ota/upload HTTP/1.1")) return false;
    const char *length = nullptr, *hash = nullptr, *signature = nullptr;
    for (char* line = end + 2; (end = strstr(line, "\r\n")); line = end + 2) {
        if (end == line)
            return !end[2] && metadatawire::number(length, maxSize, out.size) && out.size >= 1024U &&
                   decode(hash, out.hash, sizeof(out.hash)) &&
                   (local ? !signature : decode(signature, out.signature, sizeof(out.signature)));
        *end = 0;
        char* colon = strchr(line, ':');
        if (!colon || colon == line) return false;
        for (char* p = line; p != colon; ++p) {
            const char c = *p;
            if (!(c == '-' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) return false;
        }
        for (char* p = colon + 1; *p; ++p) if (*p != '\t' && (*p < 32 || *p > 126)) return false;
        *colon++ = 0;
        while (*colon == ' ' || *colon == '\t') ++colon;
        const char** field = nullptr;
        if (!strcasecmp(line, "Content-Length")) field = &length;
        else if (!strcasecmp(line, "X-OTA-SHA256")) field = &hash;
        else if (!strcasecmp(line, "X-OTA-Signature")) field = &signature;
        else if (!strcasecmp(line, "Content-Type") && strcasecmp(colon, "application/octet-stream")) return false;
        else if (!strcasecmp(line, "Transfer-Encoding") || !strcasecmp(line, "Content-Encoding") ||
                 !strcasecmp(line, "Expect") || !strcasecmp(line, "Origin")) return false;
        if (field) {
            if (*field) return false;
            *field = colon;
        }
    }
    return false;
}
}
