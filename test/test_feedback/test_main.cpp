// Host tests: when the motor clicks and what the LED ring shows.
#include <unity.h>

#include "canvas.h"
#include "feedback.h"
#include "fixtures.h"
#include "screens.h"

using namespace tcgd;

void setUp() {}
void tearDown() {}

namespace {
Gesture gesture(GestureType t) {
  Gesture g;
  g.type = t;
  return g;
}
int sum(const LedColor& c) { return c.r + c.g + c.b; }
#define EXPECT_EFFECT(want, got) TEST_ASSERT_EQUAL((int)HapticEffect::want, (int)(got))
const ScreenPower kOn = ScreenPower::On;
}  // namespace

void test_haptic_effects() {
  HapticLogic h;
  EXPECT_EFFECT(None, h.update(true, kOn, Screen::Game, 0));
  h.onKnob(true);
  EXPECT_EFFECT(Detent, h.update(true, kOn, Screen::Game, 1000));
  EXPECT_EFFECT(None, h.update(true, kOn, Screen::Game, 1010));  // once
  h.onGesture(gesture(GestureType::Tap), true);
  EXPECT_EFFECT(Tap, h.update(true, kOn, Screen::Game, 2000));
  h.onGesture(gesture(GestureType::LongPress), true);
  EXPECT_EFFECT(Back, h.update(true, kOn, Screen::Picker, 3000));
  h.onGesture(gesture(GestureType::SwipeRight), true);
  EXPECT_EFFECT(Back, h.update(true, kOn, Screen::Picker, 4000));
  // Input that did nothing is silent.
  h.onKnob(false);
  h.onGesture(gesture(GestureType::Tap), false);
  h.onGesture(gesture(GestureType::None), true);
  EXPECT_EFFECT(None, h.update(true, kOn, Screen::Picker, 5000));
}

void test_haptic_spin_is_coalesced() {
  HapticLogic h;
  int clicks = 0;
  // A detent every 5 ms for a second, the loop running every 10 ms.
  for (uint64_t t = 0; t < 1000; t += 10) {
    h.onKnob(true);
    h.onKnob(true);
    if (h.update(true, kOn, Screen::Game, 1000 + t) == HapticEffect::Detent) clicks++;
  }
  TEST_ASSERT_TRUE(clicks >= 15 && clicks <= 23);
  // The last detents still get their click, then it goes quiet at once.
  int tail = 0;
  for (uint64_t t = 1000; t < 2000; t += 10)
    if (h.update(true, kOn, Screen::Game, 1000 + t) != HapticEffect::None) tail++;
  TEST_ASSERT_TRUE(tail <= 1);
}

void test_haptic_detent_in_gap_is_late_not_lost() {
  HapticLogic h;
  h.onKnob(true);
  EXPECT_EFFECT(Detent, h.update(true, kOn, Screen::Game, 1000));
  h.onKnob(true);
  EXPECT_EFFECT(None, h.update(true, kOn, Screen::Game, 1020));
  EXPECT_EFFECT(Detent, h.update(true, kOn, Screen::Game, 1045));
  EXPECT_EFFECT(None, h.update(true, kOn, Screen::Game, 1200));
}

void test_haptic_game_over() {
  HapticLogic h;
  // Not when the device starts on that screen, only when a game ends.
  EXPECT_EFFECT(None, h.update(true, kOn, Screen::Finished, 0));
  h.update(true, kOn, Screen::Game, 1000);
  h.onKnob(true);
  EXPECT_EFFECT(Detent, h.update(true, kOn, Screen::Game, 2000));
  // It cuts into a click, and a detent doesn't cut into it.
  EXPECT_EFFECT(GameOver, h.update(true, kOn, Screen::Finished, 2010));
  h.onKnob(true);
  EXPECT_EFFECT(None, h.update(true, kOn, Screen::Finished, 2100));
  EXPECT_EFFECT(None, h.update(true, kOn, Screen::Finished, 3000));  // dropped, not late
}

void test_haptic_stays_off() {
  HapticLogic h;
  h.update(true, kOn, Screen::Game, 0);
  h.onKnob(true);
  EXPECT_EFFECT(None, h.update(false, kOn, Screen::Game, 1000));  // portal / booting
  EXPECT_EFFECT(None, h.update(true, kOn, Screen::Game, 2000));   // and nothing left over
  EXPECT_EFFECT(None, h.update(true, ScreenPower::Off, Screen::Finished, 3000));
  EXPECT_EFFECT(None, h.update(true, kOn, Screen::Finished, 4000));
}

void test_led_color_limits() {
  for (int c = 0; c < 65536; c += 7)
    for (int level : {kLedDim, kLedSteady, kLedPulse}) {
      LedColor l = ledColor((uint16_t)c, level);
      TEST_ASSERT_TRUE(sum(l) <= level);
      if (c) TEST_ASSERT_TRUE(sum(l) >= level - 2);
    }
  LedColor blue = ledColor(rgb565(18, 110, 150), kLedSteady);
  TEST_ASSERT_TRUE(blue.b > blue.g && blue.g > blue.r);
  TEST_ASSERT_EQUAL(0, sum(ledColor(0, kLedPulse)));
  // The documented worst case for the Guition board's 13 LEDs.
  TEST_ASSERT_TRUE(ringMilliamps(13, kLedPulse) <= 80);
  TEST_ASSERT_TRUE(ringMilliamps(13, kLedSteady) <= 40);
}

namespace {
struct Ring {
  RingLogic logic;
  RingInput in;
  LedColor px[13];
  Ring() {
    in.allowed = true;
    in.inGame = true;
    in.seatColor = rgb565(0, 0, 255);
    in.gameId = 1;
    in.seatId = 101;
    in.life = 40;
  }
  void at(uint64_t t) {
    logic.update(in, t, px, 13);
    for (const LedColor& p : px) TEST_ASSERT_TRUE(sum(p) <= kLedPulse);
  }
};
}  // namespace

void test_ring_seat_and_pulse() {
  Ring r;
  r.at(0);
  for (const LedColor& p : r.px) TEST_ASSERT_TRUE(p == ledColor(r.in.seatColor, kLedSteady));
  r.in.life = 41;
  r.at(1000);
  TEST_ASSERT_EQUAL(kLedPulse, sum(r.px[0]));
  r.at(1000 + RingLogic::kPulseMs / 2);
  TEST_ASSERT_TRUE(sum(r.px[0]) > kLedSteady && sum(r.px[0]) < kLedPulse);
  r.at(1000 + RingLogic::kPulseMs);
  TEST_ASSERT_EQUAL(kLedSteady, sum(r.px[0]));
  r.in.life = 38;
  r.at(3000);
  TEST_ASSERT_EQUAL(0, sum(r.px[0]));
  r.at(3000 + RingLogic::kPulseMs);
  TEST_ASSERT_EQUAL(kLedSteady, sum(r.px[0]));
  // Selecting another seat with another total changes the colour, no pulse.
  r.in.seatId = 102;
  r.in.life = 12;
  r.in.seatColor = rgb565(0, 255, 0);
  r.at(5000);
  TEST_ASSERT_TRUE(r.px[0] == ledColor(r.in.seatColor, kLedSteady));
}

void test_ring_status_and_off() {
  Ring r;
  r.in.retrying = true;
  r.at(0);
  TEST_ASSERT_TRUE(r.px[0].r > r.px[0].g && r.px[0].g > 0 && r.px[0].b == 0);  // amber
  TEST_ASSERT_TRUE(r.px[1] == ledColor(r.in.seatColor, kLedSteady));           // the seat stays visible
  r.in.offline = true;
  r.at(10);
  TEST_ASSERT_TRUE(r.px[0].r > 0 && r.px[0].g == 0 && r.px[0].b == 0);  // red wins
  // Other screens: only the status.
  r.in.inGame = false;
  r.at(20);
  TEST_ASSERT_TRUE(sum(r.px[0]) > 0);
  TEST_ASSERT_EQUAL(0, sum(r.px[1]));
  r.in.offline = r.in.retrying = false;
  r.at(30);
  for (const LedColor& p : r.px) TEST_ASSERT_EQUAL(0, sum(p));
  // Dimmed with the backlight, off with it, off in the setup portal.
  r.in.inGame = true;
  r.in.power = ScreenPower::Dim;
  r.at(40);
  TEST_ASSERT_EQUAL(kLedDim, sum(r.px[0]));
  r.in.offline = true;
  r.in.power = ScreenPower::Off;
  r.at(50);
  for (const LedColor& p : r.px) TEST_ASSERT_EQUAL(0, sum(p));
  r.in.power = ScreenPower::On;
  r.in.allowed = false;
  r.at(60);
  for (const LedColor& p : r.px) TEST_ASSERT_EQUAL(0, sum(p));
}

void test_ring_input_offline_game() {
  FakeStorage st;
  FakeRng rng;
  App app(AppConfig(), st, rng);
  StoredSettings s;
  s.server = "https://t.example";
  s.offlineGame = "1;40;1;40,37";
  app.begin(s, 0);
  RingInput in = ringInput(app, kOn, 0);
  TEST_ASSERT_FALSE(in.allowed);  // never been online
  TEST_ASSERT_TRUE(in.offline);
  app.setWifi(WifiState::Up, 0);
  app.setWifi(WifiState::Connecting, 0);
  TEST_ASSERT_TRUE(ringInput(app, kOn, 0).offline);
  Gesture tap;
  tap.type = GestureType::Tap;
  tap.x = 180;
  tap.y = kOfflineButtonY;
  app.onGesture(tap, 0);
  in = ringInput(app, kOn, 0);  // the menu: dark, no warning
  TEST_ASSERT_TRUE(in.allowed);
  TEST_ASSERT_FALSE(in.offline || in.retrying || in.inGame);
  app.onGesture(tap, 0);
  TEST_ASSERT_TRUE(app.screen() == Screen::OfflineGame);
  in = ringInput(app, ScreenPower::Dim, 0);
  TEST_ASSERT_TRUE(in.allowed && in.inGame && in.power == ScreenPower::Dim);
  TEST_ASSERT_FALSE(in.offline || in.retrying);
  TEST_ASSERT_EQUAL_HEX16(kSeatPalette[1].selected, in.seatColor);
  TEST_ASSERT_EQUAL(37, in.life);
  // A turn pulses.
  RingLogic ring;
  LedColor px[13];
  ring.update(ringInput(app, kOn, 0), 0, px, 13);
  app.onKnob(1, 100);
  ring.update(ringInput(app, kOn, 100), 100, px, 13);
  for (const LedColor& p : px) TEST_ASSERT_TRUE(p == ledColor(kSeatPalette[1].selected, kLedPulse));
  // Off while the hotspot is up, offline game or not.
  app.setWifi(WifiState::Portal, 200);
  TEST_ASSERT_FALSE(ringInput(app, kOn, 200).allowed);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_haptic_effects);
  RUN_TEST(test_haptic_spin_is_coalesced);
  RUN_TEST(test_haptic_detent_in_gap_is_late_not_lost);
  RUN_TEST(test_haptic_game_over);
  RUN_TEST(test_haptic_stays_off);
  RUN_TEST(test_led_color_limits);
  RUN_TEST(test_ring_seat_and_pulse);
  RUN_TEST(test_ring_status_and_off);
  RUN_TEST(test_ring_input_offline_game);
  return UNITY_END();
}
