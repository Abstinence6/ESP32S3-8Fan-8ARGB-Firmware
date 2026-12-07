#include "../../src/Light/C6OtaSignature.h"
#include <cassert>
#include <mbedtls/sha256.h>

int main(int argc, char** argv) {
    assert(argc == 4);
    uint8_t key[65], other[65];
    lightota::Request request;
    assert(lightota::decode(argv[1], key, sizeof(key)));
    assert(lightota::decode(argv[2], other, sizeof(other)));
    assert(lightota::decode(argv[3], request.signature, sizeof(request.signature)));
    const uint8_t message[] = "C6 Light signed OTA offline test";
    assert(mbedtls_sha256(message, sizeof(message) - 1, request.hash, 0) == 0);
    assert(lightota::checkKey(key));
    assert(lightota::checkKey(key, &request));
    assert(!lightota::checkKey(other, &request));
    request.hash[0] ^= 1;
    assert(!lightota::checkKey(key, &request));
    request.hash[0] ^= 1;
    request.signature[63] ^= 1;
    assert(!lightota::checkKey(key, &request));
    memset(key + 1, 0, 64);
    assert(!lightota::checkKey(key));
}
