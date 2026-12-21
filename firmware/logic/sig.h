// Signed updates. Pure logic plus mbedtls: the display has it in its core
// (Arduino 2.0.14 = mbedtls 2.28.4); the unit tests build the same version
// on the computer (scripts/native_mbedtls.py).
//
// update.json carries, besides version, file and size:
//   sha256  SHA-256 of the firmware file, 64 lower-case hex digits
//   sig     base64 of an ECDSA P-256 / SHA-256 signature (DER, as written by
//           openssl dgst -sha256 -sign) over signedText()
// The firmware accepts an update only if `sig` comes from one of its built-in
// public keys, and installs the file only if it hashes to `sha256`.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <mbedtls/sha256.h>

namespace logic {

// SHA-256, fed in pieces (the firmware while it downloads).
class Sha256 {
 public:
  Sha256();
  ~Sha256();
  Sha256(const Sha256&) = delete;
  Sha256& operator=(const Sha256&) = delete;

  void add(const void* data, size_t len);
  // Finishes the hash: 64 lower-case hex digits. Call once.
  void hex(char (&out)[65]);

 private:
  mbedtls_sha256_context ctx_;
  bool ok_ = true;
};

// 64 lower-case hex digits
bool isSha256Hex(const char* s);

// The text an update's signature covers:
//   homelab-display|<version>|<file>|<size>|<sha256>
// False (and `out` empty) if version or file is empty or holds anything but
// printable ASCII without spaces and '|', if sha256 isn't isSha256Hex, or if
// it doesn't fit.
bool signedText(char* out, size_t outSize, const char* version, const char* file, uint32_t size,
                const char* sha256);

// True if `sig` (base64, see above) signs `text` with one of `keys` (PEM
// public keys). Keys that aren't P-256 never match.
bool sigValid(const char* text, const char* sig, const char* const* keys, size_t keyCount);

// True if `pem` is a P-256 public key (for checking the built-in keys).
bool isP256Key(const char* pem);

}  // namespace logic
