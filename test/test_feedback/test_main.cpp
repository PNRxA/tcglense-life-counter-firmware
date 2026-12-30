// Host tests: when the motor clicks and what the LED ring shows.
#include <unity.h>

#include <cstdlib>
#include <string>
#include <vector>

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
    for (int level : {ledLevel(5), ledLevel(kLedBrightnessDefault), kLedFull}) {
      LedColor l = ledColor((uint16_t)c, level);
      TEST_ASSERT_TRUE(sum(l) <= level);
      if (c) TEST_ASSERT_TRUE(sum(l) >= level - 2);
    }
  TEST_ASSERT_EQUAL(0, sum(ledColor(0, kLedFull)));
  TEST_ASSERT_EQUAL(0, ledLevel(0));
  TEST_ASSERT_EQUAL(12, ledLevel(5));
  TEST_ASSERT_EQUAL(38, ledLevel(kLedBrightnessDefault));
  TEST_ASSERT_EQUAL(255, ledLevel(100));
  TEST_ASSERT_EQUAL(0, ledLevel(-5));
  TEST_ASSERT_EQUAL(255, ledLevel(900));
  // A pure colour at 100 % is that channel at full duty.
  TEST_ASSERT_TRUE(ledColor(rgb565(255, 0, 0), kLedFull) == (LedColor{255, 0, 0}));
  // The documented worst case for the Guition board's 13 LEDs.
  TEST_ASSERT_EQUAL(273, ringMilliamps(13, kLedFull));
  TEST_ASSERT_EQUAL(52, ringMilliamps(13, ledLevel(kLedBrightnessDefault)));
}

void test_led_seat_colors_distinct() {
  // At full scale, by default and at the lowest setting no two seats look the same.
  for (int percent : {5, kLedBrightnessDefault, 100}) {
    int level = ledLevel(percent), least = 1000;
    for (int a = 0; a < kMaxSeats; a++)
      for (int b = 0; b < a; b++) {
        LedColor p = ledColor(seatColors(a).selected, level), q = ledColor(seatColors(b).selected, level);
        int d = abs(p.r - q.r) + abs(p.g - q.g) + abs(p.b - q.b);
        if (d < least) least = d;
      }
    TEST_ASSERT_TRUE_MESSAGE(least * 100 >= level * 14, std::to_string(least).c_str());
  }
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
    for (const LedColor& p : px) TEST_ASSERT_TRUE(sum(p) <= ringLevel(in.brightness, in.power));
  }
  bool all(const LedColor& c) const {
    for (const LedColor& p : px)
      if (!(p == c)) return false;
    return true;
  }
  LedColor seat() const { return ledColor(in.seatColor, ringLevel(in.brightness, in.power)); }
};
const LedColor kRed{255, 0, 0}, kGreen{0, 255, 0}, kOff{};
}  // namespace

void test_ring_steady() {
  Ring r;
  r.at(0);
  TEST_ASSERT_TRUE(r.all({0, 0, 255}));
  r.in.brightness = 10;
  r.at(1000);
  TEST_ASSERT_TRUE(r.all({0, 0, 25}));
  r.in.brightness = 0;
  r.in.life = 39;
  for (uint64_t t = 130020; t < 132000; t += 10) {
    r.at(t);
    TEST_ASSERT_TRUE(r.all(kOff));
  }
  // Off with the backlight and in the setup portal.
  r.in.brightness = 100;
  r.in.offline = true;
  r.in.power = ScreenPower::Off;
  r.at(140000);
  TEST_ASSERT_TRUE(r.all(kOff));
  r.in.life = 30;  // changed in the dark: no blink later
  r.at(140010);
  r.in.offline = false;
  r.in.power = ScreenPower::On;
  r.at(140020);
  TEST_ASSERT_TRUE(r.all(r.seat()));
  r.in.allowed = false;
  r.at(140030);
  TEST_ASSERT_TRUE(r.all(kOff));
}

void test_ring_dims_with_the_screen() {
  // {setting, level on, level dimmed}
  const int levels[][3] = {{0, 0, 0}, {5, 12, 12}, {10, 25, 12}, {15, 38, 12}, {25, 63, 15}, {50, 127, 31}, {100, 255, 63}};
  Ring r;
  uint64_t t = 0;
  for (auto& l : levels) {
    TEST_ASSERT_EQUAL(l[1], ringLevel(l[0], kOn));
    TEST_ASSERT_EQUAL(l[2], ringLevel(l[0], ScreenPower::Dim));
    TEST_ASSERT_EQUAL(0, ringLevel(l[0], ScreenPower::Off));
    r.in.brightness = l[0];
    for (ScreenPower p : {kOn, ScreenPower::Dim, kOn}) {  // and back, at once
      r.in.power = p;
      r.at(t += 10);
      TEST_ASSERT_TRUE(r.all({0, 0, (uint8_t)l[p == kOn ? 1 : 2]}));
    }
  }
  // Warnings and the seats between them too.
  r.in.offline = true;
  r.in.power = ScreenPower::Dim;
  r.at(t += 10);
  TEST_ASSERT_TRUE(r.px[0] == (LedColor{63, 0, 0}) && r.px[1] == (LedColor{0, 0, 63}));
}

// Dimming and waking, whenever they come, only change the level: a blink runs
// as it does with the screen on, and none starts.
void test_ring_blink_while_dimmed() {
  for (uint64_t wake = 1000; wake <= 1700; wake += 50)
    for (bool dimAgain : {false, true}) {
      Ring on, r;
      for (uint64_t t = 0; t < 4000; t += 10) {
        r.in.power = t < 500 || (t >= wake && (!dimAgain || t < wake + 200)) ? kOn : ScreenPower::Dim;
        if (t == 1000) on.in.life = r.in.life = 39;  // in the app
        on.at(t);
        r.at(t);
        int level = r.in.power == kOn ? 255 : 63;
        LedColor want = on.all(kRed) ? LedColor{(uint8_t)level, 0, 0}
                        : on.all(kOff) ? kOff
                                       : LedColor{0, 0, (uint8_t)level};
        TEST_ASSERT_TRUE_MESSAGE(r.all(want), (std::to_string(wake) + " at " + std::to_string(t)).c_str());
        if (t == 1100) TEST_ASSERT_TRUE(on.all(kRed));
      }
    }
}

void test_ring_life_change() {
  // Also on seats that are themselves the flash's colour.
  for (uint16_t seat : {rgb565(0, 0, 255), rgb565(255, 0, 0), rgb565(0, 255, 0)})
    for (int d : {-1, 5}) {
      Ring r;
      r.in.seatColor = seat;
      r.in.brightness = 50;
      LedColor want = ledColor(d < 0 ? rgb565(255, 0, 0) : rgb565(0, 255, 0), ledLevel(50));
      r.at(0);
      r.in.life += d;
      int off = 0, on = 0, off2 = 0;
      uint64_t t = 2000;
      for (r.at(t); r.all(kOff) && t < 4000; r.at(t += 10)) off++;
      for (; r.all(want) && t < 4000; r.at(t += 10)) on++;
      for (; r.all(kOff) && t < 4000; r.at(t += 10)) off2++;
      TEST_ASSERT_EQUAL(10, off);
      TEST_ASSERT_EQUAL(40, on);
      TEST_ASSERT_EQUAL(10, off2);
      for (; t < 4000; r.at(t += 10)) TEST_ASSERT_TRUE(r.all(r.seat()));
    }
}

void test_ring_direction_change_is_immediate() {
  Ring r;
  r.at(0);
  r.in.life = 39;
  r.at(1000);
  r.at(1100);
  TEST_ASSERT_TRUE(r.all(kRed));
  r.in.life = 41;
  r.at(1150);
  TEST_ASSERT_TRUE(r.all(kGreen));
  // Reversed while still dark: only the latest direction shows.
  Ring q;
  q.at(0);
  q.in.life = 39;
  q.at(1000);
  q.in.life = 41;
  q.at(1050);
  q.at(1100);
  TEST_ASSERT_TRUE(q.all(kGreen));
}

void test_ring_other_seat_does_not_flash() {
  Ring r;
  r.at(0);
  r.in.seatId = 102;
  r.in.life = 12;
  r.in.seatColor = rgb565(0, 255, 255);
  r.at(1000);
  TEST_ASSERT_TRUE(r.all(r.seat()));
  r.in.life = 11;
  r.at(2000);
  r.at(2100);
  TEST_ASSERT_TRUE(r.all(kRed));
  r.in.seatId = 101;  // selecting a seat ends the flash
  r.in.life = 40;
  r.at(2200);
  TEST_ASSERT_TRUE(r.all(r.seat()));
}

void test_ring_never_strobes() {
  // Change the total every `gap` ms, one way or back and forth: at most three
  // new colours light up in any second. One way, a quick spin holds its colour
  // and the ring is never dark for longer than the two gaps.
  for (int gap : {10, 50, 130, 210, 420, 510, 610, 700, 800, 1100})
    for (int mode = 0; mode < 3; mode++) {
      Ring r;
      r.at(0);
      LedColor prev = r.px[0];
      std::vector<uint64_t> lit;
      int changes = 0, dark = 0;
      for (uint64_t t = 10; t < 20000; t += 10) {
        if (t % gap == 0) {
          int up = mode == 0 ? 1 : mode == 1 ? (changes % 2 ? 1 : -1) : (changes / 3 % 2 ? 1 : -1);
          r.in.life += up;
          changes++;
        }
        r.at(t);
        if (!(r.px[0] == prev) && sum(r.px[0]) > 0) lit.push_back(t);
        dark = sum(r.px[0]) ? 0 : dark + 10;
        if (mode == 0) TEST_ASSERT_TRUE_MESSAGE(dark <= 2 * (int)RingLogic::kGapMs, std::to_string(gap).c_str());
        prev = r.px[0];
      }
      std::string m = "gap " + std::to_string(gap) + " mode " + std::to_string(mode);
      TEST_ASSERT_TRUE_MESSAGE(!lit.empty(), m.c_str());
      for (size_t i = 3; i < lit.size(); i++) TEST_ASSERT_TRUE_MESSAGE(lit[i] - lit[i - 3] > 1000, m.c_str());
      if (mode == 0 && gap < 400) TEST_ASSERT_EQUAL_MESSAGE(1, lit.size(), m.c_str());
    }
}

void test_ring_warnings() {
  Ring r;
  r.in.retrying = true;
  r.at(0);
  TEST_ASSERT_TRUE(r.px[0].r > r.px[0].g && r.px[0].g > 0 && r.px[0].b == 0);  // amber
  TEST_ASSERT_TRUE(r.px[1] == r.seat());                                       // the seat stays visible
  r.in.offline = true;
  r.at(10);
  TEST_ASSERT_TRUE(r.px[0] == kRed);  // red wins
  TEST_ASSERT_TRUE(r.px[1] == r.seat());
  // A life change takes the whole ring, then the warning is back.
  r.in.life = 41;
  r.at(1000);
  TEST_ASSERT_TRUE(r.all(kOff));
  r.at(1100);
  TEST_ASSERT_TRUE(r.all(kGreen));
  r.at(1500);
  r.at(1600);
  TEST_ASSERT_TRUE(r.px[0] == kRed);
  TEST_ASSERT_TRUE(r.px[1] == r.seat());
  // Other screens: only the status.
  r.in.inGame = false;
  r.at(3000);
  TEST_ASSERT_TRUE(r.px[0] == kRed);
  TEST_ASSERT_EQUAL(0, sum(r.px[1]));
  r.in.offline = r.in.retrying = false;
  r.at(3010);
  TEST_ASSERT_TRUE(r.all(kOff));
}

void test_ring_preview() {
  Ring r;
  r.in.inGame = false;
  r.in.offline = true;
  r.in.preview = true;
  r.in.previewColor = rgb565(0, 0, 255);
  r.in.brightness = 40;
  r.at(0);
  TEST_ASSERT_TRUE(r.all({0, 0, 102}));
  r.in.allowed = false;  // not in the portal
  r.at(10);
  TEST_ASSERT_TRUE(r.all(kOff));
}

void test_ring_input_offline_game() {
  FakeStorage st;
  FakeRng rng;
  App app(AppConfig(), st, rng);
  StoredSettings s;
  s.server = "https://t.example";
  s.offlineGame = "1;40;1;40,37";
  s.ledBrightness = 40;
  app.begin(s, 0);
  RingInput in = ringInput(app, kOn, 0);
  TEST_ASSERT_FALSE(in.allowed);  // never been online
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
  TEST_ASSERT_EQUAL(40, in.brightness);
  // The ring of any game at that brightness: steady, darker when the screen has
  // dimmed, and a flash per turn. All of it without Wi-Fi, and no red for that.
  RingLogic ring;
  LedColor px[13];
  const LedColor seat = ledColor(kSeatPalette[1].selected, ledLevel(40));
  auto all = [&](uint64_t t, ScreenPower power, const LedColor& want) {
    ring.update(ringInput(app, power, t), t, px, 13);
    for (const LedColor& p : px) TEST_ASSERT_TRUE_MESSAGE(p == want, std::to_string(t).c_str());
  };
  all(0, kOn, seat);
  all(1000, ScreenPower::Dim, ledColor(kSeatPalette[1].selected, 25));
  uint64_t t = 2000;
  for (int d : {-1, 1}) {
    app.onKnob(d, t);
    all(t, kOn, kOff);
    all(t + 100, kOn, d < 0 ? LedColor{102, 0, 0} : LedColor{0, 102, 0});
    all(t + 500, kOn, kOff);
    all(t + 600, kOn, seat);
    t += 2000;
  }
  tap.y = 90;  // the other seat: its colour, no flash
  tap.x = 90;
  app.onGesture(tap, t);
  if (app.offlineGame().selected() == 1) {
    tap.x = 270;
    tap.y = 270;
    app.onGesture(tap, t);
  }
  TEST_ASSERT_EQUAL(0, app.offlineGame().selected());
  all(t, kOn, ledColor(kSeatPalette[0].selected, ledLevel(40)));
  // The hotspot makes no difference, until the game is left.
  app.setWifi(WifiState::Portal, t);
  all(t, kOn, ledColor(kSeatPalette[0].selected, ledLevel(40)));
  tap.type = GestureType::SwipeRight;
  app.onGesture(tap, t);
  TEST_ASSERT_TRUE(app.screen() == Screen::WifiSetup);
  TEST_ASSERT_FALSE(ringInput(app, kOn, t).allowed);  // silent too
  all(t, kOn, kOff);
}

// Never online: the setup and connecting screens are silent and dark, a local
// game and the settings are not, and nothing warns.
void test_feedback_before_the_first_wifi() {
  for (WifiState wifi : {WifiState::Connecting, WifiState::Portal}) {
    FakeStorage st;
    FakeRng rng;
    AppConfig cfg;
    cfg.ledRing = true;
    App app(cfg, st, rng);
    StoredSettings s;
    s.server = "https://t.example";
    app.begin(s, 0);
    app.setWifi(wifi, 0);
    HapticLogic motor;
    RingLogic ring;
    LedColor px[13];
    uint64_t t = 0;
    // As main.cpp does it: the input, then what it feels and looks like.
    auto expect = [&](HapticEffect effect, const LedColor& want) {
      RingInput in = ringInput(app, kOn, t);
      TEST_ASSERT_FALSE(in.offline || in.retrying);
      TEST_ASSERT_TRUE(effect == motor.update(in.allowed, kOn, app.screen(), t));
      ring.update(in, t, px, 13);
      for (const LedColor& p : px) TEST_ASSERT_TRUE(p == want);
    };
    auto send = [&](GestureType type, int y = 180) {
      t += 1000;
      Gesture g;
      g.type = type;
      g.x = 180;
      g.y = y;
      uint32_t rev = app.revision();
      app.onGesture(g, t);
      motor.onGesture(g, app.revision() != rev);
    };
    auto turn = [&](int steps) {
      t += 1000;
      uint32_t rev = app.revision();
      app.onKnob(steps, t);
      motor.onKnob(app.revision() != rev);
    };
    const LedColor seat = ledColor(kSeatPalette[0].selected, ledLevel(kLedBrightnessDefault));
    expect(HapticEffect::None, kOff);
    send(GestureType::Tap, kOfflineButtonY);
    expect(HapticEffect::Tap, kOff);  // the form: no seat yet
    turn(-1);
    expect(HapticEffect::Detent, kOff);
    send(GestureType::Tap, kOfflineFormRowY[2]);
    TEST_ASSERT_TRUE(app.screen() == Screen::OfflineGame);
    expect(HapticEffect::Tap, seat);
    turn(-1);
    expect(HapticEffect::Detent, kOff);  // the flash's gap, then red
    t += RingLogic::kGapMs;
    expect(HapticEffect::None, ledColor(rgb565(255, 0, 0), ledLevel(kLedBrightnessDefault)));
    send(GestureType::SwipeRight);
    expect(HapticEffect::None, kOff);  // back on the silent screen
    if (wifi != WifiState::Portal) continue;
    send(GestureType::LongPress);
    TEST_ASSERT_TRUE(app.screen() == Screen::Settings);
    expect(HapticEffect::Back, kOff);
    turn(4);
    expect(HapticEffect::Detent, kOff);
    send(GestureType::Tap);
    expect(HapticEffect::Tap, seat);  // the preview, in seat 1's colour
    turn(3);
    expect(HapticEffect::Detent, ledColor(kSeatPalette[0].selected, ledLevel(kLedBrightnessDefault + 15)));
    send(GestureType::Tap);
    expect(HapticEffect::Tap, kOff);
    // The hotspot closes without a Wi-Fi: still no warning.
    app.setWifi(WifiState::Connecting, t);
    t += 1000;
    expect(HapticEffect::None, kOff);
    // Once online a lost Wi-Fi does warn, in the settings too, but not over the hotspot.
    app.setWifi(WifiState::Up, t);
    app.setWifi(WifiState::Connecting, t);
    TEST_ASSERT_TRUE(app.screen() == Screen::Settings && ringInput(app, kOn, t).offline);
    app.setWifi(WifiState::Portal, t);
    send(GestureType::LongPress);
    TEST_ASSERT_TRUE(app.screen() == Screen::Settings);
    expect(HapticEffect::Back, kOff);
  }
}

// The server doesn't answer, then the hotspot opens: no amber in the settings.
void test_ring_no_retry_warning_over_the_hotspot() {
  FakeStorage st;
  FakeRng rng;
  App app(AppConfig(), st, rng);
  StoredSettings s;
  s.server = "https://t.example";
  app.begin(s, 0);
  app.setWifi(WifiState::Up, 0);
  HttpRequest q;
  uint32_t timeout;
  TEST_ASSERT_TRUE(app.nextRequest(Channel::Main, 0, q, timeout));
  app.onResponse(Channel::Main, resp(503), 0);
  TEST_ASSERT_TRUE(ringInput(app, kOn, 0).retrying);
  app.setWifi(WifiState::Portal, 0);
  Gesture hold;
  hold.type = GestureType::LongPress;
  app.onGesture(hold, 0);
  RingInput in = ringInput(app, kOn, 0);
  TEST_ASSERT_TRUE(app.screen() == Screen::Settings && in.allowed);
  TEST_ASSERT_FALSE(in.offline || in.retrying);
}

void test_ring_input_brightness_edit() {
  FakeStorage st;
  FakeRng rng;
  AppConfig cfg;
  cfg.ledRing = true;
  App app(cfg, st, rng);
  StoredSettings s;
  s.server = s.tokenServer = "https://t.example";
  s.token = "tcgd_" + std::string(64, 'b');
  app.begin(s, 0);
  app.setWifi(WifiState::Up, 0);
  Gesture g;
  g.type = GestureType::LongPress;
  app.onGesture(g, 0);
  g.type = GestureType::Tap;
  g.x = g.y = 180;
  for (SettingsRow row : {SettingsRow::ScreenBrightness, SettingsRow::DimAfter, SettingsRow::ScreenOff}) {
    app.onKnob(1, 0);
    app.onGesture(g, 0);
    app.onKnob(1, 0);
    TEST_ASSERT_TRUE(app.editing(row));
    TEST_ASSERT_FALSE(ringInput(app, kOn, 0).preview);  // the ring has no part in these
    app.onGesture(g, 0);
  }
  app.onKnob(1, 0);
  TEST_ASSERT_FALSE(ringInput(app, kOn, 0).preview);
  app.onGesture(g, 0);
  app.onKnob(3, 0);
  RingInput in = ringInput(app, kOn, 0);
  TEST_ASSERT_TRUE(in.allowed && in.preview && !in.inGame);
  TEST_ASSERT_EQUAL_HEX16(kSeatPalette[0].selected, in.previewColor);
  TEST_ASSERT_EQUAL(kLedBrightnessDefault + 3 * kBrightnessStep, in.brightness);
}

void test_backlight_level() {
  TEST_ASSERT_EQUAL(1023, backlightLevel(kOn, 100, 1023, 120));
  TEST_ASSERT_EQUAL(255, backlightLevel(kOn, kScreenBrightnessDefault, 1023, 120));
  TEST_ASSERT_EQUAL(120, backlightLevel(ScreenPower::Dim, kScreenBrightnessDefault, 1023, 120));
  int last = 0;
  for (int p = kScreenBrightnessMin; p <= 100; p += kBrightnessStep) {
    int on = backlightLevel(kOn, p, 1023, 120), dim = backlightLevel(ScreenPower::Dim, p, 1023, 120);
    TEST_ASSERT_TRUE(on > last);  // every step shows
    TEST_ASSERT_TRUE(dim > 0 && dim <= 120 && dim <= on / 2);
    TEST_ASSERT_EQUAL(0, backlightLevel(ScreenPower::Off, p, 1023, 120));
    last = on;
  }
}

void test_screen_power() {
  // Every pair of settings, also with "off" due before or together with the dimming.
  for (int dim : kDimAfterChoices)
    for (int off : kScreenOffChoices)
      for (int sec : {0, 15, 30, 60, 120, 300, 600, 1800, 1000000000})
        for (int ms : {-1, 0}) {
          if (sec + ms < 0) continue;
          uint64_t idle = (uint64_t)sec * 1000 + ms;
          bool isOff = off && idle >= off * 1000ULL, isDim = dim && idle >= dim * 1000ULL;
          ScreenPower want = isOff ? ScreenPower::Off : isDim ? ScreenPower::Dim : kOn;
          std::string m = std::to_string(dim) + "/" + std::to_string(off) + " at " + std::to_string(idle);
          TEST_ASSERT_TRUE_MESSAGE(want == screenPower(idle, dim, off, false), m.c_str());
          TEST_ASSERT_TRUE_MESSAGE(kOn == screenPower(idle, dim, off, true), m.c_str());  // while editing
        }
  const uint64_t year = 365ULL * 86400 * 1000;
  TEST_ASSERT_TRUE(screenPower(29999, 30, 600, false) == kOn);
  TEST_ASSERT_TRUE(screenPower(30000, 30, 600, false) == ScreenPower::Dim);
  TEST_ASSERT_TRUE(screenPower(600000, 30, 600, false) == ScreenPower::Off);
  for (int dim : {60, 300}) {  // straight from on to off
    TEST_ASSERT_TRUE(screenPower(59999, dim, 60, false) == kOn);
    TEST_ASSERT_TRUE(screenPower(60000, dim, 60, false) == ScreenPower::Off);
  }
  TEST_ASSERT_TRUE(screenPower(599999, 0, 600, false) == kOn);
  TEST_ASSERT_TRUE(screenPower(600000, 0, 600, false) == ScreenPower::Off);
  TEST_ASSERT_TRUE(screenPower(year, 30, 0, false) == ScreenPower::Dim);
  TEST_ASSERT_TRUE(screenPower(year, 0, 0, false) == kOn);
}

void test_haptic_voice() {
  HapticLogic h;
  EXPECT_EFFECT(None, h.update(true, kOn, Screen::Game, 0));
  EXPECT_EFFECT(Tap, h.update(true, kOn, Screen::VoiceListening, 1000));  // starts
  EXPECT_EFFECT(None, h.update(true, kOn, Screen::VoiceListening, 2000));
  EXPECT_EFFECT(Tap, h.update(true, kOn, Screen::VoiceWorking, 11000));  // stops by itself
  EXPECT_EFFECT(None, h.update(true, kOn, Screen::VoiceReview, 12000));
  EXPECT_EFFECT(GameOver, h.update(true, kOn, Screen::Finished, 13000));  // the game under it
}

void test_ring_voice() {
  Ring r;
  LedColor accent = ledColor(color::kAccent, ringLevel(100, kOn)), ok = ledColor(color::kOk, ringLevel(100, kOn));
  r.in.voice = RingInput::Voice::Listening;
  r.at(0);
  TEST_ASSERT_TRUE(r.all(accent));
  r.in.voice = RingInput::Voice::Open;
  for (uint64_t t = 10; t < 3000; t += 10) {  // steady
    r.at(t);
    for (int i = 0; i < 13; i++) TEST_ASSERT_TRUE(r.px[i] == (i % 4 == 0 ? accent : kOff));
  }
  r.in.voice = RingInput::Voice::Sent;
  r.at(3000);
  TEST_ASSERT_TRUE(r.all(ok));
  r.in.voice = RingInput::Voice::None;
  r.at(3010);
  TEST_ASSERT_TRUE(r.all(r.seat()));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_haptic_voice);
  RUN_TEST(test_ring_voice);
  RUN_TEST(test_haptic_effects);
  RUN_TEST(test_haptic_spin_is_coalesced);
  RUN_TEST(test_haptic_detent_in_gap_is_late_not_lost);
  RUN_TEST(test_haptic_game_over);
  RUN_TEST(test_haptic_stays_off);
  RUN_TEST(test_led_color_limits);
  RUN_TEST(test_led_seat_colors_distinct);
  RUN_TEST(test_ring_steady);
  RUN_TEST(test_ring_dims_with_the_screen);
  RUN_TEST(test_ring_blink_while_dimmed);
  RUN_TEST(test_ring_life_change);
  RUN_TEST(test_ring_direction_change_is_immediate);
  RUN_TEST(test_ring_other_seat_does_not_flash);
  RUN_TEST(test_ring_never_strobes);
  RUN_TEST(test_ring_warnings);
  RUN_TEST(test_ring_preview);
  RUN_TEST(test_ring_input_offline_game);
  RUN_TEST(test_feedback_before_the_first_wifi);
  RUN_TEST(test_ring_no_retry_warning_over_the_hotspot);
  RUN_TEST(test_ring_input_brightness_edit);
  RUN_TEST(test_backlight_level);
  RUN_TEST(test_screen_power);
  return UNITY_END();
}
