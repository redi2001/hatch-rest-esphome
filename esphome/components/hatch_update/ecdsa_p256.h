#pragma once
// The signature check itself, with mbedTLS (the library the Hatch already has for its secure connections).
#include "signed_manifest.h"

namespace esphome::hatch_update {

// True when `signature` (r then s, 32 bytes each) is the signature of the key `key` (an uncompressed P-256 point,
// 65 bytes) over the SHA-256 of `message`.
bool ecdsa_p256_sha256_verify(const uint8_t *key, const uint8_t *message, size_t length, const uint8_t *signature);

struct MbedtlsVerifier : Verifier {
  bool verify(const uint8_t *key, const uint8_t *message, size_t length, const uint8_t *signature) override {
    return ecdsa_p256_sha256_verify(key, message, length, signature);
  }
};

}  // namespace esphome::hatch_update
