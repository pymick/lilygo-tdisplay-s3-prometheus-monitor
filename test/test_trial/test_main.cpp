// The trial of a new firmware (firmware/logic/trial.*): when it is kept,
// when it runs its own update check, when it gives up.
#include <unity.h>
#include "logic/trial.h"

using logic::Trial;
using logic::TrialRules;
using Step = Trial::Step;

void setUp() {}
void tearDown() {}

// Defaults: confirm 30 s, give up 300 s, first check after 10 s on Wi-Fi, then every 60 s
static TrialRules rules(bool needProm = true, bool needCheck = true) {
  TrialRules r;
  r.needProm = needProm;
  r.needCheck = needCheck;
  return r;
}

// Runs step() every 100 ms from `from` to `to` (exclusive). Returns the
// first step that isn't Wait (its time in *at), or Wait.
struct Run {
  Trial& t;
  uint32_t now;
  Step until(uint32_t to, bool wifi, bool prom, bool paused = false, uint32_t* at = nullptr) {
    for (; now < to; now += 100) {
      const Step s = t.step(now, wifi, prom, paused);
      if (s != Step::Wait) {
        if (at) *at = now;
        now += 100;
        return s;
      }
    }
    return Step::Wait;
  }
};

static void test_all_shown_confirms_after_30s_on_wifi() {
  Trial t(rules());
  Run r{t, 1000};
  uint32_t at = 0;
  TEST_ASSERT_EQUAL(Step::Wait, r.until(5000, false, false));          // no Wi-Fi yet
  TEST_ASSERT_EQUAL(Step::RunCheck, r.until(60000, true, true, false, &at));
  TEST_ASSERT_EQUAL_UINT32(5000 + 10000, at);                           // 10 s on Wi-Fi
  t.checkDone(true);
  TEST_ASSERT_EQUAL(Step::Confirm, r.until(60000, true, true, false, &at));
  TEST_ASSERT_EQUAL_UINT32(5000 + 30000, at);                           // 30 s on Wi-Fi
}

static void test_wifi_alone_is_not_enough() {
  Trial t(rules());
  Run r{t, 0};
  // On Wi-Fi all along, Prometheus answers, but the update check never works
  Step s;
  uint32_t at = 0;
  while ((s = r.until(400000, true, true, false, &at)) == Step::RunCheck) t.checkDone(false);
  TEST_ASSERT_EQUAL(Step::GiveUp, s);
  TEST_ASSERT_EQUAL_UINT32(300000, at);
  TEST_ASSERT_TRUE(t.wifiShown());
  TEST_ASSERT_TRUE(t.promShown());
  TEST_ASSERT_FALSE(t.checkShown());
}

static void test_prometheus_must_answer_when_needed() {
  Trial t(rules(true, false));
  Run r{t, 0};
  uint32_t at = 0;
  TEST_ASSERT_EQUAL(Step::GiveUp, r.until(400000, true, false, false, &at));
  TEST_ASSERT_EQUAL_UINT32(300000, at);
  TEST_ASSERT_FALSE(t.promShown());
}

static void test_prometheus_once_is_enough() {
  Trial t(rules(true, false));
  Run r{t, 0};
  TEST_ASSERT_EQUAL(Step::Wait, r.until(2000, true, true));             // answered once
  uint32_t at = 0;
  TEST_ASSERT_EQUAL(Step::Confirm, r.until(400000, true, false, false, &at));   // then went away
  TEST_ASSERT_EQUAL_UINT32(30000, at);
}

static void test_prometheus_not_needed() {
  Trial t(rules(false, false));
  Run r{t, 0};
  uint32_t at = 0;
  TEST_ASSERT_EQUAL(Step::Confirm, r.until(400000, true, false, false, &at));
  TEST_ASSERT_EQUAL_UINT32(30000, at);
  TEST_ASSERT_TRUE(t.promShown());
}

static void test_no_check_when_not_needed() {
  Trial t(rules(true, false));
  Run r{t, 0};
  uint32_t at = 0;
  TEST_ASSERT_EQUAL(Step::Confirm, r.until(400000, true, true, false, &at));   // never RunCheck
  TEST_ASSERT_EQUAL_UINT32(30000, at);
}

static void test_check_from_the_settings_page_counts() {
  Trial t(rules());
  Run r{t, 0};
  TEST_ASSERT_EQUAL(Step::Wait, r.until(5000, true, true));
  t.checkDone(true);                                                    // before its own check
  uint32_t at = 0;
  TEST_ASSERT_EQUAL(Step::Confirm, r.until(400000, true, true, false, &at));
  TEST_ASSERT_EQUAL_UINT32(30000, at);
}

static void test_failed_check_is_retried_every_minute() {
  Trial t(rules());
  Run r{t, 0};
  uint32_t at = 0;
  TEST_ASSERT_EQUAL(Step::RunCheck, r.until(400000, true, true, false, &at));
  TEST_ASSERT_EQUAL_UINT32(10000, at);
  t.checkDone(false);
  TEST_ASSERT_EQUAL(Step::RunCheck, r.until(400000, true, true, false, &at));
  TEST_ASSERT_EQUAL_UINT32(70000, at);
  t.checkDone(true);
  TEST_ASSERT_EQUAL(Step::Confirm, r.until(400000, true, true, false, &at));
  TEST_ASSERT_EQUAL_UINT32(70100, at);                                  // long on Wi-Fi already
}

static void test_no_check_without_wifi() {
  Trial t(rules());
  Run r{t, 0};
  uint32_t at = 0;
  TEST_ASSERT_EQUAL(Step::GiveUp, r.until(400000, false, true, false, &at));
  TEST_ASSERT_EQUAL_UINT32(300000, at);
  TEST_ASSERT_FALSE(t.wifiShown());
}

static void test_wifi_must_be_30s_in_one_go() {
  Trial t(rules(false, false));
  Run r{t, 0};
  // 20 s on, 1 s off, 20 s on: no confirm yet
  TEST_ASSERT_EQUAL(Step::Wait, r.until(20000, true, false));
  TEST_ASSERT_EQUAL(Step::Wait, r.until(21000, false, false));
  TEST_ASSERT_EQUAL(Step::Wait, r.until(41000, true, false));
  uint32_t at = 0;
  TEST_ASSERT_EQUAL(Step::Confirm, r.until(400000, true, false, false, &at));
  TEST_ASSERT_EQUAL_UINT32(51000, at);
}

static void test_wifi_lost_before_30s_starts_over() {
  Trial t(rules(false, true));
  Run r{t, 0};
  uint32_t at = 0;
  TEST_ASSERT_EQUAL(Step::RunCheck, r.until(29000, true, false, false, &at));
  TEST_ASSERT_EQUAL_UINT32(10000, at);
  t.checkDone(true);
  TEST_ASSERT_EQUAL(Step::Wait, r.until(29000, true, false));
  TEST_ASSERT_EQUAL(Step::Wait, r.until(60000, false, false));          // Wi-Fi gone at 29 s
  TEST_ASSERT_EQUAL(Step::Confirm, r.until(400000, true, false, false, &at));
  TEST_ASSERT_EQUAL_UINT32(90000, at);                                  // 30 s after it came back
}

// A hotspot the user opened, or Wi-Fi set over USB: the time doesn't count
static void test_paused_time_does_not_count() {
  Trial t(rules());
  Run r{t, 0};
  TEST_ASSERT_EQUAL(Step::Wait, r.until(200000, false, false));         // 200 s counted
  TEST_ASSERT_EQUAL(Step::Wait, r.until(1400000, false, false, true));  // 20 min paused
  uint32_t at = 0;
  TEST_ASSERT_EQUAL(Step::GiveUp, r.until(2000000, false, false, false, &at));
  TEST_ASSERT_EQUAL_UINT32(1500000, at);                                // 100 s more
}

static void test_not_paused_gives_up_on_time() {
  Trial t(rules());
  Run r{t, 0};
  uint32_t at = 0;
  TEST_ASSERT_EQUAL(Step::GiveUp, r.until(2000000, false, false, false, &at));
  TEST_ASSERT_EQUAL_UINT32(300000, at);
}

// A loop that was blocked for a while (a check over a slow line) still
// counts that time: step() sees the jump in `now`
static void test_time_counts_across_a_slow_loop() {
  Trial t(rules());
  TEST_ASSERT_EQUAL(Step::Wait, t.step(1000, false, false, false));
  TEST_ASSERT_EQUAL(Step::Wait, t.step(250000, false, false, false));
  TEST_ASSERT_EQUAL(Step::GiveUp, t.step(301000, false, false, false));
}

static void test_millis_wrap() {
  Trial t(rules(false, false));
  // Run::until can't cross the wrap, so step by hand
  const uint32_t start = 0xFFFFFFFFu - 10000;
  uint32_t now = start;
  Step s = Step::Wait;
  for (int i = 0; i < 400 && s == Step::Wait; i++, now += 100) s = t.step(now, true, false, false);
  TEST_ASSERT_EQUAL(Step::Confirm, s);
  TEST_ASSERT_EQUAL_UINT32(start + 30000, now - 100);
}

static void test_wifi_shown_needs_30s() {
  Trial t(rules(true, false));
  Run r{t, 0};
  r.until(25000, true, false);
  TEST_ASSERT_FALSE(t.wifiShown());
  r.until(31000, true, false);
  TEST_ASSERT_TRUE(t.wifiShown());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_all_shown_confirms_after_30s_on_wifi);
  RUN_TEST(test_wifi_alone_is_not_enough);
  RUN_TEST(test_prometheus_must_answer_when_needed);
  RUN_TEST(test_prometheus_once_is_enough);
  RUN_TEST(test_prometheus_not_needed);
  RUN_TEST(test_no_check_when_not_needed);
  RUN_TEST(test_check_from_the_settings_page_counts);
  RUN_TEST(test_failed_check_is_retried_every_minute);
  RUN_TEST(test_no_check_without_wifi);
  RUN_TEST(test_wifi_must_be_30s_in_one_go);
  RUN_TEST(test_wifi_lost_before_30s_starts_over);
  RUN_TEST(test_paused_time_does_not_count);
  RUN_TEST(test_not_paused_gives_up_on_time);
  RUN_TEST(test_time_counts_across_a_slow_loop);
  RUN_TEST(test_millis_wrap);
  RUN_TEST(test_wifi_shown_needs_30s);
  return UNITY_END();
}
