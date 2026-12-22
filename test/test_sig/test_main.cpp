// Signed updates (firmware/logic/sig.*), against keys and signatures made
// with openssl (vectors.h, see make_vectors.sh).
#include <unity.h>
#include <string.h>
#include <string>
#include <vector>
#include <mbedtls/base64.h>
#include "logic/sig.h"
#include "vectors.h"
#include "update_keys.h"

using logic::isP256Key;
using logic::isSha256Hex;
using logic::Sha256;
using logic::signedText;
using logic::sigValid;

void setUp() {}
void tearDown() {}

static const char* const BOTH[] = {KEY_CURRENT, KEY_NEXT};

static bool valid(const char* text, const char* sig) { return sigValid(text, sig, BOTH, 2); }

static std::vector<unsigned char> unb64(const char* s) {
  unsigned char buf[600];
  size_t n = 0;
  TEST_ASSERT_EQUAL(0, mbedtls_base64_decode(buf, sizeof(buf), &n, (const unsigned char*)s, strlen(s)));
  return std::vector<unsigned char>(buf, buf + n);
}

static std::string b64(const std::vector<unsigned char>& v) {
  unsigned char buf[800];
  size_t n = 0;
  TEST_ASSERT_EQUAL(0, mbedtls_base64_encode(buf, sizeof(buf), &n, v.data(), v.size()));
  return std::string((const char*)buf, n);
}

// --- SHA-256 ---

static std::string sha(const char* data, size_t len, size_t piece) {
  Sha256 h;
  for (size_t i = 0; i < len; i += piece) h.add(data + i, len - i < piece ? len - i : piece);
  char out[65];
  h.hex(out);
  return out;
}

static void test_sha256_known_values() {
  TEST_ASSERT_EQUAL_STRING("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", sha("", 0, 1).c_str());
  TEST_ASSERT_EQUAL_STRING("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", sha("abc", 3, 3).c_str());
}

static void test_sha256_in_pieces() {
  // a million 'a' (FIPS 180-2), fed in pieces that don't line up with the 64-byte blocks
  std::string a(1000000, 'a');
  for (size_t piece : {1000000, 4096, 1000, 63, 7}) {
    TEST_ASSERT_EQUAL_STRING("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0",
                             sha(a.data(), a.size(), piece).c_str());
  }
}

static void test_sha256_hex_check() {
  TEST_ASSERT_TRUE(isSha256Hex("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
  TEST_ASSERT_FALSE(isSha256Hex("BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD"));
  TEST_ASSERT_FALSE(isSha256Hex("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015a"));
  TEST_ASSERT_FALSE(isSha256Hex("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad0"));
  TEST_ASSERT_FALSE(isSha256Hex("ga7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
  TEST_ASSERT_FALSE(isSha256Hex(""));
  TEST_ASSERT_FALSE(isSha256Hex(nullptr));
}

// --- the signed text ---

static const char* const SHA_ABC = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";

static void test_signed_text_matches_the_signing_side() {
  char t[200];
  TEST_ASSERT_TRUE(signedText(t, sizeof(t), "1.11.0", "homelab-display-1.11.0-firmware.bin", 1234567, SHA_ABC));
  TEST_ASSERT_EQUAL_STRING(TEXT, t);
}

static void test_signed_text_refuses_odd_fields() {
  char t[200];
  const char* bad[] = {"", "1.11|0", "1.11 0", "1.11\n", "1.11\x7f", "1.1\xc3\xa9"};
  for (const char* v : bad) {
    strcpy(t, "x");
    TEST_ASSERT_FALSE_MESSAGE(signedText(t, sizeof(t), v, "f.bin", 1, SHA_ABC), v);
    TEST_ASSERT_EQUAL_STRING("", t);
    TEST_ASSERT_FALSE_MESSAGE(signedText(t, sizeof(t), "1.0", v, 1, SHA_ABC), v);
  }
  TEST_ASSERT_FALSE(signedText(t, sizeof(t), nullptr, "f.bin", 1, SHA_ABC));
  TEST_ASSERT_FALSE(signedText(t, sizeof(t), "1.0", nullptr, 1, SHA_ABC));
  TEST_ASSERT_FALSE(signedText(t, sizeof(t), "1.0", "f.bin", 1, "abc"));
  TEST_ASSERT_FALSE(signedText(t, sizeof(t), "1.0", "f.bin", 1, nullptr));
}

static void test_signed_text_must_fit() {
  const size_t need = strlen(TEXT) + 1;
  std::vector<char> t(need);
  TEST_ASSERT_TRUE(signedText(t.data(), need, "1.11.0", "homelab-display-1.11.0-firmware.bin", 1234567, SHA_ABC));
  TEST_ASSERT_FALSE(signedText(t.data(), need - 1, "1.11.0", "homelab-display-1.11.0-firmware.bin", 1234567, SHA_ABC));
  TEST_ASSERT_EQUAL_STRING("", t.data());
  TEST_ASSERT_FALSE(signedText(t.data(), 0, "1.11.0", "f.bin", 1, SHA_ABC));
  TEST_ASSERT_FALSE(signedText(nullptr, 10, "1.11.0", "f.bin", 1, SHA_ABC));
}

// --- signatures ---

static void test_current_and_next_key_accepted() {
  TEST_ASSERT_TRUE(valid(TEXT, SIG_CURRENT));
  TEST_ASSERT_TRUE(valid(TEXT, SIG_NEXT));
  const char* const reversed[] = {KEY_NEXT, KEY_CURRENT};
  TEST_ASSERT_TRUE(sigValid(TEXT, SIG_CURRENT, reversed, 2));
}

static void test_only_the_listed_keys() {
  TEST_ASSERT_FALSE(valid(TEXT, SIG_UNKNOWN));
  const char* const current[] = {KEY_CURRENT};
  TEST_ASSERT_FALSE(sigValid(TEXT, SIG_NEXT, current, 1));
  TEST_ASSERT_FALSE(sigValid(TEXT, SIG_CURRENT, BOTH, 0));
}

static void test_changed_text_rejected() {
  char t[200];
  // each field of the signed text changed
  TEST_ASSERT_TRUE(signedText(t, sizeof(t), "1.11.1", "homelab-display-1.11.0-firmware.bin", 1234567, SHA_ABC));
  TEST_ASSERT_FALSE(valid(t, SIG_CURRENT));
  TEST_ASSERT_TRUE(signedText(t, sizeof(t), "1.11.0", "homelab-display-1.11.1-firmware.bin", 1234567, SHA_ABC));
  TEST_ASSERT_FALSE(valid(t, SIG_CURRENT));
  TEST_ASSERT_TRUE(signedText(t, sizeof(t), "1.11.0", "homelab-display-1.11.0-firmware.bin", 1234568, SHA_ABC));
  TEST_ASSERT_FALSE(valid(t, SIG_CURRENT));
  TEST_ASSERT_TRUE(signedText(t, sizeof(t), "1.11.0", "homelab-display-1.11.0-firmware.bin", 1234567,
                              "ca7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
  TEST_ASSERT_FALSE(valid(t, SIG_CURRENT));
  // one character more or less
  std::string s = TEXT;
  TEST_ASSERT_FALSE(valid((s + " ").c_str(), SIG_CURRENT));
  TEST_ASSERT_FALSE(valid(s.substr(0, s.size() - 1).c_str(), SIG_CURRENT));
  TEST_ASSERT_FALSE(valid("", SIG_CURRENT));
}

static void test_truncated_signature_rejected() {
  const std::vector<unsigned char> der = unb64(SIG_CURRENT);
  for (size_t n = 0; n < der.size(); n++) {
    const std::vector<unsigned char> cut(der.begin(), der.begin() + n);
    TEST_ASSERT_FALSE(valid(TEXT, b64(cut).c_str()));
  }
  // base64 cut off mid-way
  std::string s = SIG_CURRENT;
  TEST_ASSERT_FALSE(valid(TEXT, s.substr(0, s.size() - 4).c_str()));
  TEST_ASSERT_FALSE(valid(TEXT, s.substr(0, s.size() - 1).c_str()));
}

static void test_extra_bytes_rejected() {
  std::vector<unsigned char> der = unb64(SIG_CURRENT);
  der.push_back(0);
  TEST_ASSERT_FALSE(valid(TEXT, b64(der).c_str()));
}

static void test_every_bit_of_the_signature_counts() {
  const std::vector<unsigned char> der = unb64(SIG_CURRENT);
  for (size_t i = 0; i < der.size(); i++) {
    for (int bit = 0; bit < 8; bit++) {
      std::vector<unsigned char> d = der;
      d[i] ^= (unsigned char)(1 << bit);
      TEST_ASSERT_FALSE(valid(TEXT, b64(d).c_str()));
    }
  }
}

static void test_not_a_signature() {
  TEST_ASSERT_FALSE(valid(TEXT, ""));
  TEST_ASSERT_FALSE(valid(TEXT, "!!!!"));
  TEST_ASSERT_FALSE(valid(TEXT, "not base64 at all"));
  TEST_ASSERT_FALSE(valid(TEXT, std::string(4000, 'A').c_str()));
  TEST_ASSERT_FALSE(valid(TEXT, b64(std::vector<unsigned char>(64, 0)).c_str()));     // raw r|s, not DER
  TEST_ASSERT_FALSE(valid(TEXT, b64(std::vector<unsigned char>(64, 0xff)).c_str()));
  TEST_ASSERT_FALSE(valid(TEXT, "MAYCAQACAQA="));                                      // r = s = 0
  TEST_ASSERT_FALSE(valid(TEXT, "MAYCAQECAQE="));                                      // r = s = 1
  TEST_ASSERT_FALSE(valid(nullptr, SIG_CURRENT));
  TEST_ASSERT_FALSE(valid(TEXT, nullptr));
  TEST_ASSERT_FALSE(sigValid(TEXT, SIG_CURRENT, nullptr, 2));
}

static void test_other_key_types_never_match() {
  // a P-384 or RSA key with a valid signature of its own is still refused
  const char* const p384[] = {KEY_P384};
  const char* const rsa[] = {KEY_RSA};
  TEST_ASSERT_FALSE(sigValid(TEXT, SIG_P384, p384, 1));
  TEST_ASSERT_FALSE(sigValid(TEXT, SIG_RSA, rsa, 1));
}

static void test_bad_keys_are_skipped() {
  const char* const keys[] = {nullptr, "", "-----BEGIN PUBLIC KEY-----\nAAAA\n-----END PUBLIC KEY-----\n", KEY_RSA,
                              KEY_NEXT};
  TEST_ASSERT_TRUE(sigValid(TEXT, SIG_NEXT, keys, 5));
  TEST_ASSERT_FALSE(sigValid(TEXT, SIG_CURRENT, keys, 5));
}

static void test_key_check() {
  TEST_ASSERT_TRUE(isP256Key(KEY_CURRENT));
  TEST_ASSERT_TRUE(isP256Key(KEY_NEXT));
  TEST_ASSERT_FALSE(isP256Key(KEY_P384));
  TEST_ASSERT_FALSE(isP256Key(KEY_RSA));
  TEST_ASSERT_FALSE(isP256Key(""));
  TEST_ASSERT_FALSE(isP256Key(nullptr));
  // a typo in the key: the point is no longer on the curve, or the PEM no longer decodes
  std::string k = KEY_CURRENT;
  const size_t at = k.find('\n') + 40;
  for (char c : {'A', 'B', 'z', '0'}) {
    if (k[at] == c) continue;
    std::string bad = k;
    bad[at] = c;
    TEST_ASSERT_FALSE(isP256Key(bad.c_str()));
  }
}

// The release keys in firmware/update_keys.h: a bad paste there would leave
// every display unable to update.
static void test_built_in_keys() {
  TEST_ASSERT_EQUAL(2, UPDATE_KEY_COUNT);
  for (size_t i = 0; i < UPDATE_KEY_COUNT; i++) TEST_ASSERT_TRUE(isP256Key(UPDATE_KEYS[i]));
  TEST_ASSERT_NOT_EQUAL(0, strcmp(UPDATE_KEY_CURRENT, UPDATE_KEY_NEXT));
  for (const char* test : {KEY_CURRENT, KEY_NEXT, KEY_UNKNOWN}) {     // never the throwaway test keys
    TEST_ASSERT_NOT_EQUAL(0, strcmp(UPDATE_KEY_CURRENT, test));
    TEST_ASSERT_NOT_EQUAL(0, strcmp(UPDATE_KEY_NEXT, test));
  }
  TEST_ASSERT_FALSE(sigValid(TEXT, SIG_CURRENT, UPDATE_KEYS, UPDATE_KEY_COUNT));
}

static int runTests() {
  UNITY_BEGIN();
  RUN_TEST(test_sha256_known_values);
  RUN_TEST(test_sha256_in_pieces);
  RUN_TEST(test_sha256_hex_check);
  RUN_TEST(test_signed_text_matches_the_signing_side);
  RUN_TEST(test_signed_text_refuses_odd_fields);
  RUN_TEST(test_signed_text_must_fit);
  RUN_TEST(test_current_and_next_key_accepted);
  RUN_TEST(test_only_the_listed_keys);
  RUN_TEST(test_changed_text_rejected);
  RUN_TEST(test_truncated_signature_rejected);
  RUN_TEST(test_extra_bytes_rejected);
  RUN_TEST(test_every_bit_of_the_signature_counts);
  RUN_TEST(test_not_a_signature);
  RUN_TEST(test_other_key_types_never_match);
  RUN_TEST(test_bad_keys_are_skipped);
  RUN_TEST(test_key_check);
  RUN_TEST(test_built_in_keys);
  return UNITY_END();
}

#ifdef ARDUINO
// on the display: pio test -e device-test (hardware SHA and bignum multiplier)
#include <Arduino.h>
void setup() {
  delay(2000);                     // let the USB serial port come up
  runTests();
}
void loop() {}
#else
int main() { return runTests(); }
#endif
