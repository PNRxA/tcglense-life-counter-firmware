// Host tests: the CPU clock, the modem's sleep, and resting the station during
// a local game without Wi-Fi.
#include <unity.h>

#include "power_policy.h"

using namespace tcgd;
using Action = StationRest::Action;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint64_t kBoost = 3000, kConnectBoost = 10000, kIdle = 30000, kRetry = 30000;
constexpr uint64_t kFirst = 60000, kRest = 120000, kTry = 20000;

// The policy plus a device that does as told, unless `broken`.
struct Rig {
  PowerPolicy p;
  PowerPolicy::Input in;
  uint64_t now = 1000;
  bool fast = true, longSleep = false, broken = false;
  int calls = 0;
  Rig() { in.lastInputMs = now; }
  void step(uint64_t ms = 0) {
    now += ms;
    p.update(in, now);
    if (p.fastCpu().due(now)) {
      calls++;
      if (!broken) fast = p.fastCpu().want();
      p.cpuDone(!broken, now);
    }
    if (p.longSleep().due(now)) {
      calls++;
      if (!broken) longSleep = p.longSleep().want();
      p.sleepDone(!broken, now);
    }
  }
  void input() {
    in.lastInputMs = now;
    step();
  }
  // Connected, and everything after connecting has passed.
  void settleOnline() {
    in.wifiUp = true;
    step();
    step(10 * kIdle);
    TEST_ASSERT_FALSE(fast);
    TEST_ASSERT_TRUE(longSleep);
    calls = 0;
  }
};

struct RestRig {
  StationRest r;
  StationRest::Input in;
  uint64_t now = 1000;
  bool station = true;
  int stops = 0, starts = 0;
  RestRig() {
    in.offlineGame = in.saved = true;
    step();  // the game opens
  }
  void step(uint64_t ms = 0) {
    now += ms;
    Action a = r.update(in, now);
    if (a == Action::Stop) station = false, stops++;
    if (a == Action::Start) station = true, starts++;
    if (!in.portal) TEST_ASSERT_EQUAL(!station, r.resting());
  }
  void rest() {
    step(kFirst);
    TEST_ASSERT_FALSE(station);
  }
};

}  // namespace

void test_cpu_follows_input() {
  Rig r;
  r.step();
  TEST_ASSERT_EQUAL(0, r.calls);  // boots fast
  r.step(kBoost - 1);
  TEST_ASSERT_TRUE(r.fast);
  r.step(1);
  TEST_ASSERT_FALSE(r.fast);
  r.step(100000);
  TEST_ASSERT_EQUAL(1, r.calls);  // only on change
  r.input();
  TEST_ASSERT_TRUE(r.fast);
  r.step(kBoost - 1);
  r.input();  // counts from the last one
  r.step(kBoost - 1);
  TEST_ASSERT_TRUE(r.fast);
  r.step(1);
  TEST_ASSERT_FALSE(r.fast);
  TEST_ASSERT_EQUAL(3, r.calls);
}

void test_cpu_portal_and_connecting() {
  Rig r;
  r.in.connecting = true;
  r.step(100000);
  TEST_ASSERT_TRUE(r.fast);
  r.in.wifiUp = true;
  r.in.connecting = false;
  r.step();
  r.step(kConnectBoost - 1);
  TEST_ASSERT_TRUE(r.fast);
  r.step(1);
  TEST_ASSERT_FALSE(r.fast);
  r.in.portal = true;
  r.step(100000);
  TEST_ASSERT_TRUE(r.fast);
  r.in.portal = false;
  r.step();
  TEST_ASSERT_FALSE(r.fast);
  // Down during a local game: not worth it. The handshake after it is.
  r.in.wifiUp = false;
  r.step();
  r.step(100000);
  TEST_ASSERT_FALSE(r.fast);
  r.in.wifiUp = true;
  r.step(100000);
  TEST_ASSERT_TRUE(r.fast);
  r.step(kConnectBoost);
  TEST_ASSERT_FALSE(r.fast);
}

void test_modem_sleeps_longer_when_idle() {
  Rig r;
  r.in.wifiUp = true;
  r.step(kIdle - 1);
  TEST_ASSERT_FALSE(r.longSleep);
  r.step(1);
  TEST_ASSERT_TRUE(r.longSleep);
  r.input();
  TEST_ASSERT_FALSE(r.longSleep);
  r.step(kIdle);
  TEST_ASSERT_TRUE(r.longSleep);
}

void test_modem_needs_wifi_and_no_portal() {
  Rig r;
  r.step(10 * kIdle);
  TEST_ASSERT_FALSE(r.longSleep);  // never connected
  r.settleOnline();
  r.in.portal = true;
  r.step();
  TEST_ASSERT_FALSE(r.longSleep);
  r.in.portal = false;
  r.step();
  TEST_ASSERT_TRUE(r.longSleep);
  r.in.wifiUp = false;
  r.step();
  TEST_ASSERT_FALSE(r.longSleep);
}

void test_failed_change_is_retried_later() {
  Rig r;
  r.settleOnline();
  r.broken = true;
  r.input();
  TEST_ASSERT_EQUAL(2, r.calls);  // the clock and the modem, once each
  r.step(10);
  r.step(10);
  TEST_ASSERT_EQUAL(2, r.calls);
  r.now = r.in.lastInputMs + kRetry - 1;
  r.input();
  TEST_ASSERT_EQUAL(2, r.calls);
  r.broken = false;
  r.step(1);
  TEST_ASSERT_EQUAL(4, r.calls);
  TEST_ASSERT_TRUE(r.fast);
  TEST_ASSERT_FALSE(r.longSleep);
  // Idle again while a change is still waiting: nothing left to do.
  Rig q;
  q.settleOnline();
  q.broken = true;
  q.input();
  q.step(kIdle);
  TEST_ASSERT_EQUAL(2, q.calls);
}

void test_rest_cycle() {
  RestRig r;
  r.step(kFirst - 1);
  TEST_ASSERT_TRUE(r.station);
  r.step(1);
  TEST_ASSERT_FALSE(r.station);
  for (int i = 1; i <= 3; i++) {
    r.step(kRest - 1);
    TEST_ASSERT_FALSE(r.station);
    r.step(1);
    TEST_ASSERT_TRUE(r.station);
    TEST_ASSERT_EQUAL(i, r.starts);
    r.step(kTry - 1);
    TEST_ASSERT_TRUE(r.station);
    r.step(1);
    TEST_ASSERT_FALSE(r.station);
    TEST_ASSERT_EQUAL(i + 1, r.stops);
  }
}

void test_rest_ends_with_the_local_game() {
  RestRig r;
  r.rest();
  r.step(500);
  r.in.offlineGame = false;
  r.step();
  TEST_ASSERT_TRUE(r.station);
  TEST_ASSERT_EQUAL(1, r.starts);
  r.step(100 * kRest);  // the normal retries
  TEST_ASSERT_EQUAL(1, r.stops);
  TEST_ASSERT_EQUAL(1, r.starts);
  r.in.offlineGame = true;
  r.step();
  r.step(kFirst - 1);  // its full time again
  TEST_ASSERT_TRUE(r.station);
  r.step(1);
  TEST_ASSERT_FALSE(r.station);
  // Left during a try: the station is on already.
  r.step(kRest);
  r.in.offlineGame = false;
  r.step(kTry);
  TEST_ASSERT_TRUE(r.station);
  TEST_ASSERT_EQUAL(2, r.starts);
}

void test_rest_makes_way_for_the_portal() {
  RestRig r;
  r.rest();
  r.in.portal = true;
  r.step();
  TEST_ASSERT_FALSE(r.r.resting());
  TEST_ASSERT_EQUAL(0, r.starts);  // the portal starts the radio
  r.step(10 * kRest);
  TEST_ASSERT_EQUAL(1, r.stops);
  r.in.portal = false;  // closing it reconnects
  r.station = true;
  r.step();
  r.step(kFirst - 1);
  TEST_ASSERT_TRUE(r.station);
  r.step(1);
  TEST_ASSERT_FALSE(r.station);
  TEST_ASSERT_EQUAL(0, r.starts);
}

void test_rest_connection_resets() {
  RestRig r;
  r.rest();
  r.step(kRest);
  r.step(kTry - 1);
  r.in.up = true;  // just in time
  r.step(1);
  TEST_ASSERT_TRUE(r.station);
  r.step(10 * kRest);
  TEST_ASSERT_EQUAL(1, r.stops);
  r.in.up = false;
  r.step();
  r.step(kFirst - 1);  // not the short try
  TEST_ASSERT_TRUE(r.station);
  r.step(1);
  TEST_ASSERT_FALSE(r.station);
  TEST_ASSERT_EQUAL(1, r.starts);
}

void test_rest_needs_a_saved_wifi_and_a_local_game() {
  for (int missing = 0; missing < 2; missing++) {
    RestRig r;
    (missing ? r.in.saved : r.in.offlineGame) = false;
    r.step(10 * kFirst);
    r.step(10 * kFirst);
    TEST_ASSERT_EQUAL(0, r.stops + r.starts);
  }
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_cpu_follows_input);
  RUN_TEST(test_cpu_portal_and_connecting);
  RUN_TEST(test_modem_sleeps_longer_when_idle);
  RUN_TEST(test_modem_needs_wifi_and_no_portal);
  RUN_TEST(test_failed_change_is_retried_later);
  RUN_TEST(test_rest_cycle);
  RUN_TEST(test_rest_ends_with_the_local_game);
  RUN_TEST(test_rest_makes_way_for_the_portal);
  RUN_TEST(test_rest_connection_resets);
  RUN_TEST(test_rest_needs_a_saved_wifi_and_a_local_game);
  return UNITY_END();
}
