#include "sig.h"
#include <stdio.h>
#include <string.h>
#include <mbedtls/base64.h>
#include <mbedtls/ecp.h>
#include <mbedtls/pk.h>

// mbedtls 2.28 names (the display's core). Core 3.x / mbedtls 3 drops the
// "_ret" and hides the struct fields: see the roadmap's platform phase.

namespace logic {

namespace {

const char HEX[] = "0123456789abcdef";

void toHex(const unsigned char (&digest)[32], char (&out)[65]) {
  for (size_t i = 0; i < 32; i++) {
    out[2 * i] = HEX[digest[i] >> 4];
    out[2 * i + 1] = HEX[digest[i] & 0x0f];
  }
  out[64] = '\0';
}

// printable ASCII, no space, no '|'
bool plainField(const char* s) {
  if (!s || !*s) return false;
  for (; *s; s++)
    if (*s <= ' ' || *s > '~' || *s == '|') return false;
  return true;
}

// PEM text -> P-256 public key
bool parseP256(mbedtls_pk_context& pk, const char* pem) {
  if (!pem) return false;
  // mbedtls wants the length including the terminating NUL for PEM
  if (mbedtls_pk_parse_public_key(&pk, reinterpret_cast<const unsigned char*>(pem), strlen(pem) + 1) != 0)
    return false;
  return mbedtls_pk_get_type(&pk) == MBEDTLS_PK_ECKEY && mbedtls_pk_ec(pk)->grp.id == MBEDTLS_ECP_DP_SECP256R1;
}

}  // namespace

Sha256::Sha256() {
  mbedtls_sha256_init(&ctx_);
  ok_ = mbedtls_sha256_starts_ret(&ctx_, 0) == 0;
}

Sha256::~Sha256() { mbedtls_sha256_free(&ctx_); }

void Sha256::add(const void* data, size_t len) {
  if (ok_ && len) ok_ = mbedtls_sha256_update_ret(&ctx_, static_cast<const unsigned char*>(data), len) == 0;
}

void Sha256::hex(char (&out)[65]) {
  unsigned char digest[32];
  if (ok_ && mbedtls_sha256_finish_ret(&ctx_, digest) == 0) {
    toHex(digest, out);
  } else {
    out[0] = '\0';                 // matches no isSha256Hex() value
  }
  ok_ = false;
}

bool isSha256Hex(const char* s) {
  if (!s) return false;
  size_t n = 0;
  for (; s[n]; n++)
    if (!((s[n] >= '0' && s[n] <= '9') || (s[n] >= 'a' && s[n] <= 'f'))) return false;
  return n == 64;
}

bool signedText(char* out, size_t outSize, const char* version, const char* file, uint32_t size,
                const char* sha256) {
  if (!out || !outSize) return false;
  out[0] = '\0';
  if (!plainField(version) || !plainField(file) || !isSha256Hex(sha256)) return false;
  const int n = snprintf(out, outSize, "homelab-display|%s|%s|%lu|%s", version, file, (unsigned long)size, sha256);
  if (n < 0 || (size_t)n >= outSize) {
    out[0] = '\0';
    return false;
  }
  return true;
}

bool sigValid(const char* text, const char* sig, const char* const* keys, size_t keyCount) {
  if (!text || !sig || !keys) return false;

  // A DER P-256 signature is at most 72 bytes; anything longer is not one.
  unsigned char der[80];
  size_t derLen = 0;
  if (mbedtls_base64_decode(der, sizeof(der), &derLen, reinterpret_cast<const unsigned char*>(sig), strlen(sig)) != 0 ||
      derLen == 0)
    return false;

  unsigned char hash[32];
  if (mbedtls_sha256_ret(reinterpret_cast<const unsigned char*>(text), strlen(text), hash, 0) != 0) return false;

  for (size_t i = 0; i < keyCount; i++) {
    mbedtls_pk_context pk;
    mbedtls_pk_init(&pk);
    // 0 only: mbedtls also reports a valid signature followed by extra bytes
    // (MBEDTLS_ERR_PK_SIG_LEN_MISMATCH), which is not one we made.
    const bool ok = parseP256(pk, keys[i]) &&
                    mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, hash, sizeof(hash), der, derLen) == 0;
    mbedtls_pk_free(&pk);
    if (ok) return true;
  }
  return false;
}

bool isP256Key(const char* pem) {
  mbedtls_pk_context pk;
  mbedtls_pk_init(&pk);
  const bool ok = parseP256(pk, pem);
  mbedtls_pk_free(&pk);
  return ok;
}

}  // namespace logic
