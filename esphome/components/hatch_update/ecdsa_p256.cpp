#include "ecdsa_p256.h"
#include <mbedtls/ecdsa.h>
#include <mbedtls/ecp.h>
#include <mbedtls/sha256.h>

namespace esphome::hatch_update {

bool ecdsa_p256_sha256_verify(const uint8_t *key, const uint8_t *message, size_t length, const uint8_t *signature) {
  if (key == nullptr || message == nullptr || signature == nullptr) return false;
  uint8_t hash[32];
  if (mbedtls_sha256(message, length, hash, 0) != 0) return false;
  mbedtls_ecp_group group;
  mbedtls_ecp_point point;
  mbedtls_mpi r, s;
  mbedtls_ecp_group_init(&group);
  mbedtls_ecp_point_init(&point);
  mbedtls_mpi_init(&r);
  mbedtls_mpi_init(&s);
  const bool ok = mbedtls_ecp_group_load(&group, MBEDTLS_ECP_DP_SECP256R1) == 0 &&
                  mbedtls_ecp_point_read_binary(&group, &point, key, KEY_SIZE) == 0 &&
                  mbedtls_ecp_check_pubkey(&group, &point) == 0 &&
                  mbedtls_mpi_read_binary(&r, signature, SIGNATURE_SIZE / 2) == 0 &&
                  mbedtls_mpi_read_binary(&s, signature + SIGNATURE_SIZE / 2, SIGNATURE_SIZE / 2) == 0 &&
                  mbedtls_ecdsa_verify(&group, hash, sizeof(hash), &point, &r, &s) == 0;
  mbedtls_mpi_free(&r);
  mbedtls_mpi_free(&s);
  mbedtls_ecp_point_free(&point);
  mbedtls_ecp_group_free(&group);
  return ok;
}

}  // namespace esphome::hatch_update
