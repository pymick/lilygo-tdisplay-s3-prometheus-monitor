// Machine names, node map and colour parsing (firmware/logic/names.*)
#include <unity.h>
#include <string.h>
#include <string>
#include "logic/names.h"

using namespace logic;

void setUp() {}
void tearDown() {}

// ---- aliasMatches ------------------------------------------------------------------

static void test_alias_exact() {
  TEST_ASSERT_TRUE(aliasMatches("192.168.1.10:9100", "192.168.1.10:9100"));
  TEST_ASSERT_TRUE(aliasMatches("pve-01", "pve-01"));
}

static void test_alias_without_port_matches_any_port() {
  TEST_ASSERT_TRUE(aliasMatches("192.168.1.10", "192.168.1.10:9100"));
  TEST_ASSERT_TRUE(aliasMatches("192.168.1.10", "192.168.1.10:9182"));
}

static void test_alias_is_not_a_prefix_match() {
  TEST_ASSERT_FALSE(aliasMatches("192.168.1.1", "192.168.1.10:9100"));
  TEST_ASSERT_FALSE(aliasMatches("192.168.1.10", "192.168.1.100:9100"));
}

static void test_alias_with_port_must_match_exactly() {
  TEST_ASSERT_FALSE(aliasMatches("192.168.1.10:9100", "192.168.1.10:9182"));
  TEST_ASSERT_FALSE(aliasMatches("192.168.1.10:9100", "192.168.1.10"));
}

static void test_alias_null_or_empty() {
  TEST_ASSERT_FALSE(aliasMatches(nullptr, "192.168.1.10:9100"));
  TEST_ASSERT_FALSE(aliasMatches("", "192.168.1.10:9100"));
}

// ---- shortHostname / defaultName -------------------------------------------------------

static std::string shortName(const char* host, size_t size = 24) {
  char b[64];
  memset(b, 'x', sizeof(b));
  shortHostname(host, b, size);
  return b;
}

static void test_hostname_cut_at_first_dot() {
  TEST_ASSERT_EQUAL_STRING("worker-01", shortName("worker-01.lan").c_str());
  TEST_ASSERT_EQUAL_STRING("pve", shortName("pve.home.example.org").c_str());
  TEST_ASSERT_EQUAL_STRING("router", shortName("router").c_str());
}

static void test_hostname_ipv4_stays_whole() {
  TEST_ASSERT_EQUAL_STRING("192.168.1.10", shortName("192.168.1.10").c_str());
}

static void test_hostname_leading_dot_stays() {
  TEST_ASSERT_EQUAL_STRING(".hidden", shortName(".hidden").c_str());
}

static void test_hostname_cut_to_size() {
  TEST_ASSERT_EQUAL_STRING("a-very-long-hostname-th", shortName("a-very-long-hostname-that-goes-on.lan").c_str());
  TEST_ASSERT_EQUAL_STRING("abc", shortName("abcdef", 4).c_str());
}

static void test_default_name() {
  char b[24];
  defaultName("192.168.1.10:9100", b, sizeof(b));
  TEST_ASSERT_EQUAL_STRING("192.168.1.10", b);
  defaultName("nas", b, sizeof(b));
  TEST_ASSERT_EQUAL_STRING("nas", b);
  defaultName("[fe80::1]:9100", b, sizeof(b));      // IPv6: left as it is
  TEST_ASSERT_EQUAL_STRING("[fe80::1]:9100", b);
}

// ---- parseNodeMap ------------------------------------------------------------------

static NodeAliasEntry e[4];
static uint8_t n;
static char err[160];

static bool parse(const char* text, uint8_t max = 4) {
  memset(e, 0, sizeof(e));
  err[0] = '\0';
  n = 99;
  return parseNodeMap(text, e, max, n, err, sizeof(err));
}

static void test_map_two_entries() {
  TEST_ASSERT_TRUE(parse("192.168.1.10:9100=router, 192.168.1.21:9100=pve-01"));
  TEST_ASSERT_EQUAL(2, n);
  TEST_ASSERT_EQUAL_STRING("192.168.1.10:9100", e[0].instance);
  TEST_ASSERT_EQUAL_STRING("router", e[0].name);
  TEST_ASSERT_EQUAL_STRING("192.168.1.21:9100", e[1].instance);
  TEST_ASSERT_EQUAL_STRING("pve-01", e[1].name);
}

static void test_map_empty() {
  TEST_ASSERT_TRUE(parse(""));
  TEST_ASSERT_EQUAL(0, n);
  TEST_ASSERT_TRUE(parse(nullptr));
  TEST_ASSERT_EQUAL(0, n);
  TEST_ASSERT_TRUE(parse("  \t\r\n "));
  TEST_ASSERT_EQUAL(0, n);
}

static void test_map_spaces_and_empty_items() {
  TEST_ASSERT_TRUE(parse(" , ,\t a \t=\n b , ,c=d,"));
  TEST_ASSERT_EQUAL(2, n);
  TEST_ASSERT_EQUAL_STRING("a", e[0].instance);
  TEST_ASSERT_EQUAL_STRING("b", e[0].name);
  TEST_ASSERT_EQUAL_STRING("c", e[1].instance);
  TEST_ASSERT_EQUAL_STRING("d", e[1].name);
}

static void test_map_name_may_contain_equals() {
  TEST_ASSERT_TRUE(parse("a=b=c"));
  TEST_ASSERT_EQUAL_STRING("a", e[0].instance);
  TEST_ASSERT_EQUAL_STRING("b=c", e[0].name);
}

static void test_map_errors() {
  TEST_ASSERT_FALSE(parse("a=b, router"));
  TEST_ASSERT_EQUAL_STRING("expected instance=name, got \"router\"", err);
  TEST_ASSERT_EQUAL(1, n);
  TEST_ASSERT_FALSE(parse(" =name"));
  TEST_ASSERT_EQUAL_STRING("expected instance=name, got \"=name\"", err);
  TEST_ASSERT_FALSE(parse("10.0.0.1 =  "));
  TEST_ASSERT_EQUAL_STRING("empty name for 10.0.0.1", err);
}

static void test_map_length_limits() {
  const std::string inst63(63, 'i'), name23(23, 'n');
  TEST_ASSERT_TRUE(parse((inst63 + "=" + name23).c_str()));
  TEST_ASSERT_EQUAL_STRING(inst63.c_str(), e[0].instance);
  TEST_ASSERT_EQUAL_STRING(name23.c_str(), e[0].name);

  TEST_ASSERT_FALSE(parse((inst63 + "i=x").c_str()));
  TEST_ASSERT_EQUAL_STRING(("too long: " + inst63 + "i=x").c_str(), err);
  TEST_ASSERT_FALSE(parse(("x=" + name23 + "n").c_str()));
  TEST_ASSERT_EQUAL(0, n);
}

static void test_map_too_many() {
  TEST_ASSERT_FALSE(parse("a=1,b=2,c=3", 2));
  TEST_ASSERT_EQUAL_STRING("more than 2 nodes", err);
  TEST_ASSERT_EQUAL(2, n);
  TEST_ASSERT_EQUAL_STRING("", e[2].instance);      // nothing written past `max`
}

static void test_map_long_error_is_cut_safely() {
  const std::string junk(1000, 'z');
  char small[16];
  memset(small, 'x', sizeof(small));
  uint8_t count = 0;
  TEST_ASSERT_FALSE(parseNodeMap(junk.c_str(), e, 4, count, small, sizeof(small)));
  TEST_ASSERT_EQUAL(15, strlen(small));
}

// ---- parseColor ------------------------------------------------------------------

static void test_colour_forms() {
  char c[8];
  TEST_ASSERT_TRUE(parseColor("#C0FF00", c, sizeof(c)));
  TEST_ASSERT_EQUAL_STRING("#c0ff00", c);
  TEST_ASSERT_TRUE(parseColor("c0ff00", c, sizeof(c)));
  TEST_ASSERT_EQUAL_STRING("#c0ff00", c);
  TEST_ASSERT_TRUE(parseColor("0Xc0Ff00", c, sizeof(c)));
  TEST_ASSERT_EQUAL_STRING("#c0ff00", c);
  TEST_ASSERT_TRUE(parseColor("0x123456", c, sizeof(c)));
  TEST_ASSERT_EQUAL_STRING("#123456", c);
}

static void test_colour_rejects() {
  const char* bad[] = {"", "#", "#c0ff0", "#c0ff000", "##c0ff00", "#g0ff00", "0x", "c0 ff00",
                       "#c0ff00 ", "red", nullptr};
  for (const char* b : bad) {
    char c[8] = "same";
    TEST_ASSERT_FALSE_MESSAGE(parseColor(b, c, sizeof(c)), b ? b : "(null)");
    TEST_ASSERT_EQUAL_STRING("same", c);
  }
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_alias_exact);
  RUN_TEST(test_alias_without_port_matches_any_port);
  RUN_TEST(test_alias_is_not_a_prefix_match);
  RUN_TEST(test_alias_with_port_must_match_exactly);
  RUN_TEST(test_alias_null_or_empty);
  RUN_TEST(test_hostname_cut_at_first_dot);
  RUN_TEST(test_hostname_ipv4_stays_whole);
  RUN_TEST(test_hostname_leading_dot_stays);
  RUN_TEST(test_hostname_cut_to_size);
  RUN_TEST(test_default_name);
  RUN_TEST(test_map_two_entries);
  RUN_TEST(test_map_empty);
  RUN_TEST(test_map_spaces_and_empty_items);
  RUN_TEST(test_map_name_may_contain_equals);
  RUN_TEST(test_map_errors);
  RUN_TEST(test_map_length_limits);
  RUN_TEST(test_map_too_many);
  RUN_TEST(test_map_long_error_is_cut_safely);
  RUN_TEST(test_colour_forms);
  RUN_TEST(test_colour_rejects);
  return UNITY_END();
}
