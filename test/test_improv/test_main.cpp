// Improv Serial framing and packet checks (firmware/logic/improv_proto.*)
#include <unity.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include "logic/improv_proto.h"

using namespace improv_proto;
using Bytes = std::vector<uint8_t>;

void setUp() {}
void tearDown() {}

static Bytes packet(uint8_t type, const Bytes& data, uint8_t version = VERSION) {
  Bytes p = {'I', 'M', 'P', 'R', 'O', 'V', version, type, (uint8_t)data.size()};
  p.insert(p.end(), data.begin(), data.end());
  uint8_t sum = 0;
  for (uint8_t b : p) sum += b;
  p.push_back(sum);
  return p;
}

static Bytes rpc(uint8_t cmd, const Bytes& args) {
  Bytes d = {cmd, (uint8_t)args.size()};
  d.insert(d.end(), args.begin(), args.end());
  return packet(TYPE_RPC, d);
}

static Bytes wifi(const std::string& ssid, const std::string& pass) {
  Bytes a = {(uint8_t)ssid.size()};
  a.insert(a.end(), ssid.begin(), ssid.end());
  a.push_back((uint8_t)pass.size());
  a.insert(a.end(), pass.begin(), pass.end());
  return rpc(CMD_WIFI, a);
}

// ---- feed ------------------------------------------------------------------

struct Fed {
  std::string console;     // bytes handed to the console
  std::vector<Bytes> packets;
};

static Fed feedAll(Framer& f, const Bytes& in, uint32_t t = 0) {
  Fed r;
  for (uint8_t c : in) {
    uint8_t pass[8];
    size_t len = 0;
    const size_t n = feed(f, c, t, pass, len);
    TEST_ASSERT_TRUE(n <= 7);
    r.console.append((const char*)pass, n);
    if (len) r.packets.push_back(Bytes(f.rx, f.rx + len));
  }
  return r;
}

static Bytes text(const char* s) { return Bytes(s, s + strlen(s)); }

static void test_console_text_passes_through() {
  Framer f;
  const Fed r = feedAll(f, text("set tz CET-1CEST\nhelp\n"));
  TEST_ASSERT_EQUAL_STRING("set tz CET-1CEST\nhelp\n", r.console.c_str());
  TEST_ASSERT_EQUAL(0, r.packets.size());
}

static void test_almost_header_is_given_back() {
  Framer f;
  TEST_ASSERT_EQUAL_STRING("IMPROx", feedAll(f, text("IMPROx")).console.c_str());
  TEST_ASSERT_EQUAL_STRING("IM", feedAll(f, text("IMI")).console.c_str());  // the new I may start a packet
  TEST_ASSERT_EQUAL_STRING("IMa", feedAll(f, text("Ma")).console.c_str());  // ... and here it is given back
}

static void test_packet_found() {
  Framer f;
  const Bytes p = wifi("home", "secret-pass");
  Bytes in = text("help\n");
  in.insert(in.end(), p.begin(), p.end());
  const Bytes tail = text("get\n");
  in.insert(in.end(), tail.begin(), tail.end());
  const Fed r = feedAll(f, in);
  TEST_ASSERT_EQUAL_STRING("help\nget\n", r.console.c_str());
  TEST_ASSERT_EQUAL(1, r.packets.size());
  TEST_ASSERT_TRUE(r.packets[0] == p);
}

static void test_two_packets_back_to_back() {
  Framer f;
  Bytes in = rpc(CMD_STATE, {});
  const Bytes q = rpc(CMD_INFO, {});
  in.insert(in.end(), q.begin(), q.end());
  const Fed r = feedAll(f, in);
  TEST_ASSERT_EQUAL(2, r.packets.size());
  TEST_ASSERT_EQUAL_STRING("", r.console.c_str());
}

static void test_longest_packet() {
  Framer f;
  const Bytes p = packet(TYPE_RPC, Bytes(255, 0x41));
  TEST_ASSERT_EQUAL(MAX_PACKET, p.size());
  const Fed r = feedAll(f, p);
  TEST_ASSERT_EQUAL(1, r.packets.size());
  TEST_ASSERT_EQUAL(MAX_PACKET, r.packets[0].size());
}

static void test_half_packet_then_silence_is_dropped() {
  Framer f;
  const Bytes p = rpc(CMD_STATE, {});
  feedAll(f, Bytes(p.begin(), p.begin() + 8), 0);
  // a second later the rest arrives: it no longer belongs to that packet
  const Fed late = feedAll(f, text("x"), PACKET_GAP_MS + 1);
  TEST_ASSERT_EQUAL_STRING("x", late.console.c_str());
  const Fed again = feedAll(f, p, PACKET_GAP_MS + 2);
  TEST_ASSERT_EQUAL(1, again.packets.size());
}

static void test_slow_but_steady_packet_is_kept() {
  Framer f;
  const Bytes p = rpc(CMD_STATE, {});
  Fed r;
  uint32_t t = 0;
  for (uint8_t c : p) {
    const Fed one = feedAll(f, Bytes{c}, t);
    r.packets.insert(r.packets.end(), one.packets.begin(), one.packets.end());
    t += PACKET_GAP_MS;    // each gap just within the limit
  }
  TEST_ASSERT_EQUAL(1, r.packets.size());
}

// ---- parse -------------------------------------------------------------------

static Result check(const Bytes& p, uint8_t& cmd, char (&ssid)[33], char (&pass)[65]) {
  return parse(p.data(), p.size(), cmd, ssid, pass);
}

static void test_wifi_command() {
  uint8_t cmd = 0;
  char ssid[33] = "", pass[65] = "";
  TEST_ASSERT_EQUAL(Result::Command, check(wifi("home", "secret-pass"), cmd, ssid, pass));
  TEST_ASSERT_EQUAL(CMD_WIFI, cmd);
  TEST_ASSERT_EQUAL_STRING("home", ssid);
  TEST_ASSERT_EQUAL_STRING("secret-pass", pass);
}

static void test_wifi_longest_and_open_network() {
  uint8_t cmd = 0;
  char ssid[33], pass[65];
  const std::string s32(32, 's'), p64(64, 'p');
  TEST_ASSERT_EQUAL(Result::Command, check(wifi(s32, p64), cmd, ssid, pass));
  TEST_ASSERT_EQUAL_STRING(s32.c_str(), ssid);
  TEST_ASSERT_EQUAL_STRING(p64.c_str(), pass);
  TEST_ASSERT_EQUAL(Result::Command, check(wifi("cafe", ""), cmd, ssid, pass));
  TEST_ASSERT_EQUAL_STRING("", pass);
}

static void test_wifi_bad_lengths() {
  uint8_t cmd = 0;
  char ssid[33] = "old", pass[65] = "old";
  TEST_ASSERT_EQUAL(Result::BadWifi, check(wifi("", "x"), cmd, ssid, pass));
  TEST_ASSERT_EQUAL(Result::BadWifi, check(wifi(std::string(33, 's'), "x"), cmd, ssid, pass));
  TEST_ASSERT_EQUAL(Result::BadWifi, check(wifi("home", std::string(65, 'p')), cmd, ssid, pass));
  // lengths that point past the command's data
  TEST_ASSERT_EQUAL(Result::BadWifi, check(rpc(CMD_WIFI, {10, 'a', 'b'}), cmd, ssid, pass));
  TEST_ASSERT_EQUAL(Result::BadWifi, check(rpc(CMD_WIFI, {1, 'a', 20, 'b'}), cmd, ssid, pass));
  TEST_ASSERT_EQUAL(Result::BadWifi, check(rpc(CMD_WIFI, {1}), cmd, ssid, pass));
  TEST_ASSERT_EQUAL_STRING("old", ssid);   // nothing taken from a bad command
  TEST_ASSERT_EQUAL_STRING("old", pass);
}

static void test_other_commands() {
  uint8_t cmd = 0;
  char ssid[33] = "", pass[65] = "";
  TEST_ASSERT_EQUAL(Result::Command, check(rpc(CMD_STATE, {}), cmd, ssid, pass));
  TEST_ASSERT_EQUAL(CMD_STATE, cmd);
  TEST_ASSERT_EQUAL(Result::Command, check(rpc(0x7f, {}), cmd, ssid, pass));   // improv.cpp answers "unknown"
  TEST_ASSERT_EQUAL(0x7f, cmd);
}

static void test_invalid_packets() {
  uint8_t cmd = 0;
  char ssid[33], pass[65];
  Bytes p = rpc(CMD_STATE, {});
  p.back() ^= 1;                                                              // checksum
  TEST_ASSERT_EQUAL(Result::Invalid, check(p, cmd, ssid, pass));
  TEST_ASSERT_EQUAL(Result::Invalid, check(packet(TYPE_RPC, {CMD_STATE, 0}, 2), cmd, ssid, pass));  // version
  TEST_ASSERT_EQUAL(Result::Invalid, check(packet(TYPE_RPC, {CMD_STATE}), cmd, ssid, pass));        // no length
  TEST_ASSERT_EQUAL(Result::Invalid, check(packet(TYPE_RPC, {CMD_STATE, 5, 1}), cmd, ssid, pass));  // length too big
  p = rpc(CMD_STATE, {});
  TEST_ASSERT_EQUAL(Result::Invalid, parse(p.data(), p.size() - 1, cmd, ssid, pass));               // cut short
  TEST_ASSERT_EQUAL(Result::Invalid, parse(p.data(), 5, cmd, ssid, pass));
}

static void test_not_a_command_is_ignored() {
  uint8_t cmd = 0;
  char ssid[33], pass[65];
  TEST_ASSERT_EQUAL(Result::Ignore, check(packet(TYPE_STATE, {0x02}), cmd, ssid, pass));
}

// Random bytes, many packets: must never return more than 7 console bytes, and
// every packet it delivers must survive parse() (the sanitizers watch).
static void test_random_input() {
  Framer f;
  srand(12345);
  uint32_t t = 0;
  for (int i = 0; i < 200000; i++) {
    uint8_t c;
    const int k = rand() % 10;
    if (k < 3) c = (uint8_t)"IMPROV"[rand() % 6];
    else if (k < 4) c = VERSION;
    else c = (uint8_t)rand();
    uint8_t out[8];
    size_t len = 0;
    t += rand() % 3 == 0 ? 600 : 1;
    TEST_ASSERT_TRUE(feed(f, c, t, out, len) <= 7);
    if (len) {
      uint8_t cmd;
      char ssid[33], pass[65];
      parse(f.rx, len, cmd, ssid, pass);
    }
  }
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_console_text_passes_through);
  RUN_TEST(test_almost_header_is_given_back);
  RUN_TEST(test_packet_found);
  RUN_TEST(test_two_packets_back_to_back);
  RUN_TEST(test_longest_packet);
  RUN_TEST(test_half_packet_then_silence_is_dropped);
  RUN_TEST(test_slow_but_steady_packet_is_kept);
  RUN_TEST(test_wifi_command);
  RUN_TEST(test_wifi_longest_and_open_network);
  RUN_TEST(test_wifi_bad_lengths);
  RUN_TEST(test_other_commands);
  RUN_TEST(test_invalid_packets);
  RUN_TEST(test_not_a_command_is_ignored);
  RUN_TEST(test_random_input);
  return UNITY_END();
}
