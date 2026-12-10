// The real signature check (esphome/components/hatch_update/ecdsa_p256.cpp, the mbedTLS calls the Hatch makes) on
// what scripts/sign_manifest.py signs. Driven by tests/test_hatch_update.py.
//   verify_main <public key, 130 hex[,a second one]> <"signed", base64> <"signature", base64>
// prints SIGNED and the statement's fields, or MISSING / MALFORMED / NOT_OURS.
#include "ecdsa_p256.h"
#include <cstdio>
#include <cstring>

using namespace esphome::hatch_update;

int main(int argc, char **argv) {
  // One key, or two with a comma between them.
  const size_t length = argc == 4 ? std::strlen(argv[1]) : 0;
  if (length != 2 * KEY_SIZE && length != 4 * KEY_SIZE + 1) return 2;
  const size_t count = length == 2 * KEY_SIZE ? 1 : 2;
  uint8_t key[MAX_KEYS][KEY_SIZE];
  const uint8_t *keys[MAX_KEYS] = {key[0], key[1]};
  for (size_t k = 0; k < count; k++) {
    const char *hex = argv[1] + k * (2 * KEY_SIZE + 1);
    if (k == 1 && hex[-1] != ',') return 2;
    for (size_t i = 0; i < KEY_SIZE; i++) {
      unsigned byte = 0;
      if (std::sscanf(hex + 2 * i, "%2x", &byte) != 1) return 2;
      key[k][i] = static_cast<uint8_t>(byte);
    }
  }
  MbedtlsVerifier verifier;
  Statement s;
  switch (check_statement(argv[2], argv[3], keys, count, verifier, s)) {
    case Proof::SIGNED:
      std::printf("SIGNED %s %s %s %s %u %s\n", s.version.c_str(), s.path.c_str(), s.md5.c_str(), s.sha256.c_str(),
                  static_cast<unsigned>(s.size), s.channel.c_str());
      break;
    case Proof::MISSING: std::printf("MISSING\n"); break;
    case Proof::MALFORMED: std::printf("MALFORMED\n"); break;
    case Proof::NOT_OURS: std::printf("NOT_OURS\n"); break;
  }
  return 0;
}
