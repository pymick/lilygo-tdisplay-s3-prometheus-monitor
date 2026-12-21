// copyText and compareVersions (firmware/logic/text.*)
#include <unity.h>
#include <string.h>
#include "logic/text.h"

using logic::compareVersions;
using logic::copyText;

void setUp() {}
void tearDown() {}

static int sign(int v) { return v < 0 ? -1 : v > 0 ? 1 : 0; }

static void test_copy_fits() {
  char b[8];
  copyText(b, sizeof(b), "abc");
  TEST_ASSERT_EQUAL_STRING("abc", b);
}

static void test_copy_cuts_and_terminates() {
  char b[4] = {'x', 'x', 'x', 'x'};
  copyText(b, sizeof(b), "abcdef");
  TEST_ASSERT_EQUAL_STRING("abc", b);
}

static void test_copy_null_is_empty() {
  char b[4] = "zz";
  copyText(b, sizeof(b), nullptr);
  TEST_ASSERT_EQUAL_STRING("", b);
}

static void test_copy_size_zero_writes_nothing() {
  char b[2] = {'q', 0};
  copyText(b, 0, "abc");
  TEST_ASSERT_EQUAL_CHAR('q', b[0]);
}

static void test_versions_numeric_not_text() {
  TEST_ASSERT_EQUAL(1, compareVersions("1.10.0", "1.9.2"));
  TEST_ASSERT_EQUAL(-1, compareVersions("1.9.2", "1.10.0"));
  TEST_ASSERT_EQUAL(1, compareVersions("2.0.0", "1.99.99"));
  TEST_ASSERT_EQUAL(1, compareVersions("1.10.1", "1.10.0"));
}

static void test_versions_equal() {
  TEST_ASSERT_EQUAL(0, compareVersions("1.10.1", "1.10.1"));
  TEST_ASSERT_EQUAL(0, compareVersions("1.10", "1.10.0"));      // missing part counts as 0
  TEST_ASSERT_EQUAL(0, compareVersions("1.6.0-beta.1", "1.6.0-beta.1"));
}

static void test_versions_prerelease_is_older() {
  TEST_ASSERT_EQUAL(1, compareVersions("1.9.2", "1.9.2-beta.1"));
  TEST_ASSERT_EQUAL(-1, compareVersions("1.9.2-beta.1", "1.9.2"));
  TEST_ASSERT_EQUAL(1, compareVersions("1.9.2-beta.2", "1.9.2-beta.1"));
  TEST_ASSERT_EQUAL(1, compareVersions("1.9.2-beta.1", "1.9.1"));
}

static void test_versions_garbage_is_not_newer() {
  // A broken update.json must not look newer than a real version
  TEST_ASSERT_EQUAL(-1, compareVersions("", "1.10.1"));
  TEST_ASSERT_EQUAL(-1, compareVersions("abc", "1.10.1"));
  TEST_ASSERT_EQUAL(-1, compareVersions("v9.9.9", "1.10.1"));
}

static void test_versions_antisymmetric() {
  const char* v[] = {"", "0.0.1", "1.9.2-beta.1", "1.9.2", "1.10", "1.10.0", "1.10.1-rc.1",
                     "1.10.1", "2.0.0", "10.0.0", "1.10.1-beta", "abc"};
  const size_t n = sizeof(v) / sizeof(v[0]);
  for (size_t i = 0; i < n; i++)
    for (size_t j = 0; j < n; j++)
      TEST_ASSERT_EQUAL_MESSAGE(-sign(compareVersions(v[j], v[i])), sign(compareVersions(v[i], v[j])), v[i]);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_copy_fits);
  RUN_TEST(test_copy_cuts_and_terminates);
  RUN_TEST(test_copy_null_is_empty);
  RUN_TEST(test_copy_size_zero_writes_nothing);
  RUN_TEST(test_versions_numeric_not_text);
  RUN_TEST(test_versions_equal);
  RUN_TEST(test_versions_prerelease_is_older);
  RUN_TEST(test_versions_garbage_is_not_newer);
  RUN_TEST(test_versions_antisymmetric);
  return UNITY_END();
}
