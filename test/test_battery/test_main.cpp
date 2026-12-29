// Host tests: what the battery indicator makes of the voltage readings.
#include <unity.h>

#include <initializer_list>

#include "battery.h"

using namespace tcgd;

void setUp() {}
void tearDown() {}

namespace {
#define EXPECT_SOURCE(want, m) TEST_ASSERT_EQUAL((int)PowerSource::want, (int)(m).status().source)

// Reads as often as the monitor asks for, as src/main.cpp does.
struct Rig {
  BatteryMonitor m;
  uint64_t now = 0;  // the clock starts at 0
  void read(int mv) {
    m.update(mv, now);
    now += m.nextInMs();
  }
  void readFor(int mv, uint64_t ms) {
    for (uint64_t end = now + ms; now < end;) read(mv);
  }
  int percent() const { return m.status().percent; }
};
}  // namespace

void test_curve() {
  TEST_ASSERT_EQUAL_FLOAT(0, batteryPercent(0));
  TEST_ASSERT_EQUAL_FLOAT(0, batteryPercent(3300));
  TEST_ASSERT_EQUAL_FLOAT(50, batteryPercent(3840));
  TEST_ASSERT_EQUAL_FLOAT(100, batteryPercent(4200));
  TEST_ASSERT_EQUAL_FLOAT(100, batteryPercent(4290));
  float last = 0;
  for (int mv = 3301; mv <= 4200; mv++) {
    float p = batteryPercent((float)mv);
    TEST_ASSERT_TRUE(p > last && p - last < 0.5f);  // rising, without jumps
    last = p;
  }
}

void test_first_reading_counts_at_once() {
  Rig r;
  EXPECT_SOURCE(Unknown, r.m);
  r.read(3840);
  EXPECT_SOURCE(Battery, r.m);
  TEST_ASSERT_EQUAL(50, r.percent());
  // Two readings in the same millisecond, also at 0, are fine.
  BatteryMonitor m;
  m.update(4200, 0);
  TEST_ASSERT_EQUAL(100, m.update(4200, 0).percent);
  BatteryMonitor usb;
  usb.update(4440, 0);
  EXPECT_SOURCE(External, usb);
  // Ends of the range.
  BatteryMonitor empty;
  TEST_ASSERT_EQUAL(0, empty.update(3000, 0).percent);
}

void test_implausible_is_unknown() {
  for (int mv : {-1, 0, 150, 2799, 5301, 6200}) {
    Rig r;
    r.readFor(mv, 60000);
    EXPECT_SOURCE(Unknown, r.m);
    r.read(3840);  // the first usable reading, however late
    EXPECT_SOURCE(Battery, r.m);
    // One bad reading is ignored and leaves the average alone...
    r.read(mv);
    r.read(3840);
    EXPECT_SOURCE(Battery, r.m);
    TEST_ASSERT_EQUAL(50, r.percent());
    // ...a run of them isn't.
    r.readFor(mv, 15000);
    EXPECT_SOURCE(Unknown, r.m);
    r.readFor(3840, 15000);
    EXPECT_SOURCE(Battery, r.m);
  }
}

void test_plug_and_unplug_show_quickly() {
  Rig r;
  r.readFor(3690, 300000);
  TEST_ASSERT_EQUAL(10, r.percent());
  uint64_t t = r.now;
  while (r.m.status().source != PowerSource::External) r.read(4440);
  TEST_ASSERT_TRUE(r.now - t <= 13000);  // plus at most one interval before the first of them
  r.readFor(4440, 300000);
  t = r.now;
  while (r.m.status().source != PowerSource::Battery) r.read(4080);
  TEST_ASSERT_TRUE(r.now - t <= 13000);
  // The level starts from the cell's voltage, not from an average with USB's.
  TEST_ASSERT_EQUAL(85, r.percent());
}

void test_external_power_does_not_flicker() {
  Rig r;
  r.read(4310);
  EXPECT_SOURCE(External, r.m);
  for (int i = 0; i < 100; i++) {
    r.read(i % 2 ? 4310 : 4260);  // around the threshold
    EXPECT_SOURCE(External, r.m);
  }
  for (int i = 0; i < 100; i++) {
    r.read(i % 3 ? 4100 : 4440);  // never three in a row
    EXPECT_SOURCE(External, r.m);
  }
  r.readFor(4260, 60000);  // held between the two thresholds: it stays
  EXPECT_SOURCE(External, r.m);
  r.readFor(4240, 15000);
  EXPECT_SOURCE(Battery, r.m);
  for (int i = 0; i < 100; i++) {
    r.read(i % 2 ? 4290 : 4260);
    EXPECT_SOURCE(Battery, r.m);
  }
  TEST_ASSERT_EQUAL(100, r.percent());
}

void test_level_does_not_flicker() {
  // +-20 mV of noise, on every part of the curve: it settles on one step.
  for (int mv = 3350; mv <= 4200; mv += 5) {
    Rig r;
    r.readFor(mv, 60000);
    int changes = 0, last = r.percent();
    for (int i = 0; i < 200; i++) {
      r.read(mv + (i % 2 ? 20 : -20));
      if (r.percent() != last) changes++;
      last = r.percent();
      TEST_ASSERT_EQUAL(0, r.percent() % 5);
    }
    TEST_ASSERT_TRUE(changes <= 1);
  }
  // A short sag under load doesn't show.
  Rig r;
  r.readFor(3950, 60000);
  TEST_ASSERT_EQUAL(70, r.percent());
  r.read(3890);
  r.readFor(3950, 60000);
  TEST_ASSERT_EQUAL(70, r.percent());
}

void test_level_hysteresis_both_ways() {
  // No averaging, to look at the steps alone. 80..90 % is 9 mV per percent.
  BatteryMonitor::Config c;
  c.smoothMs = 1;
  BatteryMonitor m(c);
  uint64_t t = 0;
  auto at = [&](int mv) { return m.update(mv, t += 1000000).percent; };
  TEST_ASSERT_EQUAL(85, at(4065));  // 85 %
  TEST_ASSERT_EQUAL(85, at(4090));  // 87.8: past the midpoint, not far enough
  TEST_ASSERT_EQUAL(90, at(4102));  // 89.1
  TEST_ASSERT_EQUAL(90, at(4080));  // 86.7: on the way down it stays as well
  TEST_ASSERT_EQUAL(85, at(4070));  // 85.6
}

void test_discharge_reaches_every_step() {
  Rig r;
  int last = 100;
  bool seen[21] = {};
  for (int mv = 4200; mv >= 3250; mv--) {
    r.readFor(mv, 60000);
    TEST_ASSERT_TRUE(r.percent() <= last);
    last = r.percent();
    seen[last / 5] = true;
  }
  for (bool s : seen) TEST_ASSERT_TRUE(s);  // 0 and 100 included
}

void test_status_equality() {
  BatteryStatus a, b;
  a.percent = 5;  // means nothing without a battery reading
  TEST_ASSERT_TRUE(a == b);
  a.source = b.source = PowerSource::Battery;
  TEST_ASSERT_TRUE(a != b);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_curve);
  RUN_TEST(test_first_reading_counts_at_once);
  RUN_TEST(test_implausible_is_unknown);
  RUN_TEST(test_plug_and_unplug_show_quickly);
  RUN_TEST(test_external_power_does_not_flicker);
  RUN_TEST(test_level_does_not_flicker);
  RUN_TEST(test_level_hysteresis_both_ways);
  RUN_TEST(test_discharge_reaches_every_step);
  RUN_TEST(test_status_equality);
  return UNITY_END();
}
