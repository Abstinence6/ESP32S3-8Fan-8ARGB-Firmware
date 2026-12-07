#include "../../src/Light/C6OtaWire.h"
#include <cassert>
#include <cstring>

using namespace lightota;
int main() {
    const char* sig = "0000000000000000000000000000000000000000000000000000000000000000"
                      "0000000000000000000000000000000000000000000000000000000000000001";
    const char* hash = "00000000000000000000000000000000000000000000000000000000000000ff";
    char headers[512];
    Request request;
    auto parse = [&](const char* path, const char* size, const char* extra) {
        snprintf(headers, sizeof(headers), "%s\r\nContent-Length: %s\r\nX-OTA-SHA256: %s\r\nX-OTA-Signature: %s\r\n%s\r\n",
                 path, size, hash, sig, extra);
        return parseRequest(headers, 4096, request);
    };
    assert(parse("POST /ota/upload HTTP/1.1", "4096", "Content-Type: application/octet-stream\r\n"));
    assert(request.size == 4096 && request.hash[31] == 255 && request.signature[63] == 1);
    assert(!parse("GET /ota/challenge HTTP/1.1", "4096", ""));
    assert(!parse("POST /ota/upload HTTP/1.1", "4097", ""));
    assert(!parse("POST /ota/upload HTTP/1.1", "1023", ""));
    assert(!parse("POST /ota/upload HTTP/1.1", "4294967297", ""));
    assert(!parse("POST /ota/upload HTTP/1.1", "4096", "Content-Length: 4096\r\n"));
    assert(!parse("POST /ota/upload HTTP/1.1", "4096", "Transfer-Encoding: chunked\r\n"));
    assert(!parse("POST /ota/upload HTTP/1.1", "4096", "Content-Encoding: gzip\r\n"));
    assert(!parse("POST /ota/upload HTTP/1.1", "4096", "Origin: http://example.org\r\n"));
    uint8_t image[kPrefixSize] = {};
    image[0] = 0xe9; image[1] = 1; image[12] = 13; image[28] = 0x34; image[29] = 1;
    image[32] = 0x32; image[33] = 0x54; image[34] = 0xcd; image[35] = 0xab;
    memcpy(image + kIdentityOffset, &kIdentity, sizeof(kIdentity));
    image[kIdentityOffset + 48] = kIdentity.version + 1;
    assert(validImagePrefix(image));
    image[kIdentityOffset + 48] = kIdentity.version;
    assert(!validImagePrefix(image));
    image[kIdentityOffset + 48] = kIdentity.version + 1;
    image[kIdentityOffset + 40] ^= 1;
    assert(!validImagePrefix(image));
    image[kIdentityOffset + 40] ^= 1;
    image[kIdentityOffset + 30] ^= 1;
    assert(!validImagePrefix(image));
    image[kIdentityOffset + 30] ^= 1;
    image[12] = 9;
    assert(!validImagePrefix(image));
    image[12] = 13; image[28] = 0;
    assert(!validImagePrefix(image));
    image[28] = 0x34;
#ifdef FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
    uint8_t newImage[kUpdatePrefixSize] = {};
    memcpy(newImage, image, sizeof(image));
    newImage[28] = 0x4c;
    assert(!validUpdatePrefix(newImage, sizeof(newImage))); // Generic C6 image.
    memcpy(newImage + kPrefixSize, kBoardIdentity.marker, sizeof(kBoardIdentity.marker));
    assert(validUpdatePrefix(newImage, sizeof(newImage)));
    assert(!validUpdatePrefix(newImage, sizeof(newImage) - 1));
    newImage[sizeof(newImage) - 1] = 1; // Marker padding is part of the identity.
    assert(!validUpdatePrefix(newImage, sizeof(newImage)));
    newImage[sizeof(newImage) - 1] = 0;
    newImage[28] = 0x4b; newImage[29] = 1; // First segment ends before the marker does.
    assert(!validUpdatePrefix(newImage, sizeof(newImage)));
    newImage[28] = 0x4c;
    newImage[kIdentityOffset + 48] = kIdentity.version;
    assert(!validUpdatePrefix(newImage, sizeof(newImage)));
#else
    assert(validUpdatePrefix(image, sizeof(image))); // Legacy generic builds stay compatible.
#endif
}
