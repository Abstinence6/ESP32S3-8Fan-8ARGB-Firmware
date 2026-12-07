#pragma once
#include "C6OtaWire.h"
#include <mbedtls/ecdsa.h>

namespace lightota {
inline bool checkKey(const uint8_t* key, const Request* signedRequest = nullptr) {
    if (key[0] != 4) return false;
    mbedtls_ecp_group group;
    mbedtls_ecp_point point;
    mbedtls_mpi r, s;
    mbedtls_ecp_group_init(&group); mbedtls_ecp_point_init(&point);
    mbedtls_mpi_init(&r); mbedtls_mpi_init(&s);
    bool ok = mbedtls_ecp_group_load(&group, MBEDTLS_ECP_DP_SECP256R1) == 0 &&
              mbedtls_ecp_point_read_binary(&group, &point, key, 65) == 0 &&
              mbedtls_ecp_check_pubkey(&group, &point) == 0;
    if (ok && signedRequest) {
        ok = mbedtls_mpi_read_binary(&r, signedRequest->signature, 32) == 0 &&
             mbedtls_mpi_read_binary(&s, signedRequest->signature + 32, 32) == 0 &&
             mbedtls_ecdsa_verify(&group, signedRequest->hash, sizeof(signedRequest->hash), &point, &r, &s) == 0;
    }
    mbedtls_mpi_free(&s); mbedtls_mpi_free(&r);
    mbedtls_ecp_point_free(&point); mbedtls_ecp_group_free(&group);
    return ok;
}
}
