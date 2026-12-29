// Host tests: when the Wi-Fi setup hotspot opens and closes.
#include <unity.h>

#include "portal_policy.h"

using namespace tcgd;
using Save = PortalPolicy::Save;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint64_t kRetry = 180000, kTimeout = 300000;

// The policy plus what WiFiManager and the radio would do with its actions.
struct Rig {
  PortalPolicy p;
  bool active, up = false, saved;
  uint64_t now = 1000;
  int opens = 0, closes = 0, reconnects = 0;
  explicit Rig(bool savedWifi) : active(!savedWifi), saved(savedWifi) { p.begin(savedWifi, now); }
  void step(uint64_t ms = 10, Save save = Save::None) {
    now += ms;
    PortalPolicy::Input in;
    in.active = active;
    in.up = up;
    in.saved = saved;
    in.save = save;
    PortalPolicy::Action a = p.update(in, now);
    TEST_ASSERT_FALSE(a.open && a.close);
    if (a.open) active = true, opens++;
    if (a.close) active = false, closes++;
    if (a.reconnect) reconnects++;
    TEST_ASSERT_EQUAL(active, p.isOpen());  // also what the transmit power follows
  }
  void exitPage() {  // WiFiManager shuts the portal down itself
    active = false;
    step();
  }
  void online() {
    up = true;
    step();
  }
  void requestOnline() {  // Settings -> Wi-Fi & server, while connected
    online();
    p.requestOpen();
    step();
    TEST_ASSERT_TRUE(active);
  }
  void fail() {  // the saved Wi-Fi has been away long enough
    step(kRetry + 1);
    TEST_ASSERT_TRUE(active);
  }
};

}  // namespace

void test_first_boot_stays_open_until_joined() {
  Rig r(false);
  r.step(10 * kTimeout);
  r.p.requestClose();  // nothing to go back to
  r.step();
  r.step(10, Save::ServerOnly);
  TEST_ASSERT_TRUE(r.active);
  r.saved = r.up = true;
  r.step(10, Save::Join);
  TEST_ASSERT_FALSE(r.active);
  TEST_ASSERT_EQUAL(0, r.reconnects);
  r.step(10 * kTimeout);
  TEST_ASSERT_EQUAL(0, r.opens);
}

void test_first_boot_exit_reopens() {
  Rig r(false);
  r.exitPage();
  TEST_ASSERT_TRUE(r.active);
  TEST_ASSERT_EQUAL(1, r.opens);
  TEST_ASSERT_EQUAL(0, r.reconnects);
}

void test_failing_wifi_opens_then_times_out_and_retries() {
  Rig r(true);
  r.step(kRetry - 10);
  TEST_ASSERT_FALSE(r.active);
  r.step(11);
  TEST_ASSERT_TRUE(r.active);
  r.step(kTimeout);
  TEST_ASSERT_TRUE(r.active);
  r.step(1);
  TEST_ASSERT_FALSE(r.active);
  TEST_ASSERT_EQUAL(1, r.reconnects);
  r.step(kRetry);
  TEST_ASSERT_FALSE(r.active);
  r.step(1);
  TEST_ASSERT_TRUE(r.active);
}

void test_failing_wifi_coming_back_closes() {
  Rig r(true);
  r.fail();
  r.online();
  TEST_ASSERT_FALSE(r.active);
  TEST_ASSERT_EQUAL(0, r.reconnects);
}

void test_failing_wifi_exit_retries_for_the_full_time() {
  Rig r(true);
  r.fail();
  r.exitPage();
  TEST_ASSERT_FALSE(r.active);  // not reopened by the same call
  TEST_ASSERT_EQUAL(1, r.reconnects);
  r.step(kRetry);
  TEST_ASSERT_FALSE(r.active);
  TEST_ASSERT_EQUAL(1, r.reconnects);
  r.step(1);
  TEST_ASSERT_TRUE(r.active);
}

void test_requested_stays_open_while_connected() {
  Rig r(true);
  r.requestOnline();
  r.step();
  r.step(kTimeout - 10);
  TEST_ASSERT_TRUE(r.active);
  // The old Wi-Fi dropping and coming back changes nothing.
  Rig d(true);
  d.requestOnline();
  d.up = false;
  d.step();
  d.online();
  TEST_ASSERT_TRUE(d.active);
  // Nobody came: back to normal, without touching the working Wi-Fi.
  r.step(11);
  TEST_ASSERT_FALSE(r.active);
  TEST_ASSERT_EQUAL(0, r.reconnects);
  r.step(kTimeout);
  TEST_ASSERT_EQUAL(1, r.opens);
}

void test_requested_closes_on_save_exit_and_back() {
  Rig joined(true);
  joined.requestOnline();
  joined.step(10, Save::Join);
  TEST_ASSERT_FALSE(joined.active);
  Rig closedByManager(true);  // as WiFiManager does after a join
  closedByManager.requestOnline();
  closedByManager.active = false;
  closedByManager.step(10, Save::Join);
  TEST_ASSERT_FALSE(closedByManager.active);
  Rig server(true);
  server.requestOnline();
  server.step(10, Save::ServerOnly);
  TEST_ASSERT_FALSE(server.active);
  Rig exited(true);
  exited.requestOnline();
  exited.exitPage();
  TEST_ASSERT_FALSE(exited.active);
  Rig back(true);
  back.requestOnline();
  back.p.requestClose();
  back.step();
  TEST_ASSERT_FALSE(back.active);
  TEST_ASSERT_EQUAL(0, joined.reconnects + closedByManager.reconnects + server.reconnects + exited.reconnects +
                           back.reconnects);
}

void test_requested_while_offline() {
  Rig r(true);
  r.p.requestOpen();
  r.step();
  TEST_ASSERT_TRUE(r.active);
  r.step(10, Save::ServerOnly);
  TEST_ASSERT_FALSE(r.active);
  TEST_ASSERT_EQUAL(1, r.reconnects);
  r.p.requestOpen();
  r.step();
  r.p.requestClose();
  r.step();
  TEST_ASSERT_FALSE(r.active);
  TEST_ASSERT_EQUAL(2, r.reconnects);
}

void test_failed_join_leaves_time_then_retries() {
  for (int kind = 0; kind < 3; kind++) {  // first boot, failing Wi-Fi, requested while online
    Rig r(kind != 0);
    if (kind == 1) r.fail();
    if (kind == 2) r.requestOnline();
    r.step(kTimeout - 20);
    r.up = false;
    r.saved = true;
    r.step(10, Save::Join);
    r.step(kTimeout);
    TEST_ASSERT_TRUE(r.active);  // counted from the failed join
    TEST_ASSERT_EQUAL(0, r.reconnects);
    r.step(1);
    TEST_ASSERT_FALSE(r.active);
    TEST_ASSERT_EQUAL(1, r.reconnects);
  }
  // It answers after all (the station keeps trying): done.
  Rig late(true);
  late.requestOnline();
  late.up = false;
  late.step(10, Save::Join);
  late.online();
  TEST_ASSERT_FALSE(late.active);
}

void test_stale_requests_are_dropped() {
  Rig r(true);
  r.online();
  r.p.requestClose();  // not open
  r.p.requestOpen();
  r.step();
  TEST_ASSERT_TRUE(r.active);
  r.p.requestOpen();  // already open
  r.exitPage();
  r.step();
  TEST_ASSERT_FALSE(r.active);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_first_boot_stays_open_until_joined);
  RUN_TEST(test_first_boot_exit_reopens);
  RUN_TEST(test_failing_wifi_opens_then_times_out_and_retries);
  RUN_TEST(test_failing_wifi_coming_back_closes);
  RUN_TEST(test_failing_wifi_exit_retries_for_the_full_time);
  RUN_TEST(test_requested_stays_open_while_connected);
  RUN_TEST(test_requested_closes_on_save_exit_and_back);
  RUN_TEST(test_requested_while_offline);
  RUN_TEST(test_failed_join_leaves_time_then_retries);
  RUN_TEST(test_stale_requests_are_dropped);
  return UNITY_END();
}
