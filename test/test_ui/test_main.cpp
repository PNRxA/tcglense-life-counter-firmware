// Host tests: seat layout + hit-testing for 1..12 seats, knob decoding,
// touch gestures, the canvas and the screen renderer.
#include <unity.h>

#include <memory>

#include <algorithm>
#include <cmath>
#include <tuple>
#include <string>
#include <vector>

#include "app.h"
#include "canvas.h"
#include "fixtures.h"
#include "input.h"
#include "layout.h"
#include "screens.h"

using namespace tcgd;

void setUp() {}
void tearDown() {}

// ---- layout -------------------------------------------------------------------------

void test_layout_regions_inside_circle() {
  for (int n = 1; n <= 12; n++) {
    Layout l = layoutFor(n);
    TEST_ASSERT_EQUAL(n, (int)l.regions.size());
    for (const auto& r : l.regions) {
      TEST_ASSERT_TRUE(r.rOut <= 180.0f);
      TEST_ASSERT_TRUE(r.rIn >= 0 && r.rIn < r.rOut);
      // Every pixel of the region lies inside the screen's circle.
      for (int y = 0; y < 360; y += 3)
        for (int x = 0; x < 360; x += 3)
          if (insideRegion(l, r, x + 0.5f, y + 0.5f)) {
            float dx = x + 0.5f - 180, dy = y + 0.5f - 180;
            TEST_ASSERT_TRUE(std::sqrt(dx * dx + dy * dy) <= 180.0f);
          }
    }
  }
}

void test_layout_regions_do_not_overlap_and_cover() {
  for (int n = 1; n <= 12; n++) {
    Layout l = layoutFor(n);
    for (int y = 0; y < 360; y += 2) {
      for (int x = 0; x < 360; x += 2) {
        float px = x + 0.5f, py = y + 0.5f;
        int count = 0, which = -1;
        for (int i = 0; i < n; i++)
          if (insideRegion(l, l.regions[i], px, py, 0.01f)) {
            count++;
            which = i;
          }
        TEST_ASSERT_TRUE_MESSAGE(count <= 1, ("overlap at n=" + std::to_string(n)).c_str());
        // The hit test agrees with the regions wherever a region is drawn.
        if (count == 1) TEST_ASSERT_EQUAL(which, hitTest(l, px, py));
        // Inside the ring of seats, every point belongs to some seat.
        float dx = px - l.cx, dy = py - l.cy, d = std::sqrt(dx * dx + dy * dy);
        if (d < l.radius - 1 && d > l.centerR + 1) TEST_ASSERT_TRUE(hitTest(l, px, py) >= 0);
        if (d > l.radius + 3) TEST_ASSERT_EQUAL(-1, hitTest(l, px, py));
      }
    }
  }
}

void test_layout_every_seat_hittable_and_labels_fit() {
  for (int n = 1; n <= 12; n++) {
    Layout l = layoutFor(n);
    for (int i = 0; i < n; i++) {
      const SeatRegion& r = l.regions[i];
      TEST_ASSERT_EQUAL_MESSAGE(i, hitTest(l, r.labelX, r.labelY), ("n=" + std::to_string(n)).c_str());
      // A 3-character total is readable (>= 2x) and its box lies inside the seat.
      TEST_ASSERT_TRUE_MESSAGE(r.lifeScale >= 2, ("n=" + std::to_string(n)).c_str());
      TEST_ASSERT_TRUE(boxFits(l, r, r.labelX, r.labelY, textWidth(3, r.lifeScale), digitHeight(r.lifeScale), 1));
      if (r.nameScale > 0) TEST_ASSERT_TRUE(boxFits(l, r, r.labelX, r.nameY, textWidth(8, r.nameScale), 8 * r.nameScale, 1));
      // A finger-sized target (radius 14 px) around the label is all this seat.
      for (int k = 0; k < 8; k++) {
        float a = k * 3.14159f / 4;
        float x = r.labelX + 14 * std::cos(a), y = r.labelY + 14 * std::sin(a);
        TEST_ASSERT_EQUAL(i, hitTest(l, x, y));
      }
    }
    // Fewer seats never get smaller numbers than more seats.
    if (n > 1) TEST_ASSERT_TRUE(layoutFor(n - 1).regions[0].lifeScale >= l.regions[0].lifeScale);
  }
  // Seat 1 sits at 6 o'clock, seat 2 follows clockwise (to 9 o'clock for 4 seats).
  Layout four = layoutFor(4);
  TEST_ASSERT_EQUAL(0, hitTest(four, 180, 330));
  TEST_ASSERT_EQUAL(1, hitTest(four, 30, 180));
  TEST_ASSERT_EQUAL(2, hitTest(four, 180, 30));
  TEST_ASSERT_EQUAL(3, hitTest(four, 330, 180));
  TEST_ASSERT_EQUAL(-1, hitTest(four, 180, 180));  // the centre disc isn't a seat
  Layout two = layoutFor(2);
  TEST_ASSERT_EQUAL(0, hitTest(two, 180, 300));
  TEST_ASSERT_EQUAL(1, hitTest(two, 180, 60));
  TEST_ASSERT_EQUAL(0, hitTest(layoutFor(1), 180, 180));
  TEST_ASSERT_EQUAL(-1, hitTest(layoutFor(1), 2, 2));  // a corner, off the round panel
  TEST_ASSERT_EQUAL(12, (int)layoutFor(40).regions.size());
  TEST_ASSERT_EQUAL(1, (int)layoutFor(0).regions.size());
}

void test_form_rows() {
  for (int i = 0; i < 4; i++) TEST_ASSERT_EQUAL(i, formRowAt(kFormRowY[i]));
  TEST_ASSERT_EQUAL(-1, formRowAt(20));
  for (int i = 0; i < 3; i++) TEST_ASSERT_EQUAL(i, offlineFormRowAt(kOfflineFormRowY[i]));
  TEST_ASSERT_EQUAL(-1, offlineFormRowAt(20));
}

// ---- knob ---------------------------------------------------------------------------

void test_knob_decoder() {
  KnobDecoder k;
  int total = 0;
  // A 40 ms detent pulse on the "increase" line, sampled every 500 us.
  for (uint64_t t = 0; t < 40000; t += 500) total += k.sample(true, false, t);
  // On release, a 20 us glitch on the other line (never 1 ms stable).
  total += k.sample(false, true, 40000);
  total += k.sample(false, false, 40020);
  for (uint64_t t = 40500; t < 60000; t += 500) total += k.sample(false, false, t);
  TEST_ASSERT_EQUAL(1, total);
  // Three quick detents the other way, 4 ms pulses, 3 ms gaps.
  uint64_t t0 = 60000;
  for (int d = 0; d < 3; d++) {
    for (uint64_t t = 0; t < 4000; t += 500) total += k.sample(false, true, t0 + t);
    for (uint64_t t = 4000; t < 7000; t += 500) total += k.sample(false, false, t0 + t);
    t0 += 7000;
  }
  TEST_ASSERT_EQUAL(-2, total);
  // Holding a line low is one detent, not many.
  for (uint64_t t = 0; t < 500000; t += 500) total += k.sample(true, false, t0 + t);
  TEST_ASSERT_EQUAL(-1, total);
  KnobDecoder::Config c;
  c.invert = true;
  KnobDecoder inv(c);
  int s = 0;
  for (uint64_t t = 0; t < 5000; t += 500) s += inv.sample(true, false, t);
  TEST_ASSERT_EQUAL(-1, s);
  PulseQualifier q(1000);
  TEST_ASSERT_FALSE(q.sample(true, 0));
  TEST_ASSERT_FALSE(q.sample(true, 999));
  TEST_ASSERT_TRUE(q.sample(true, 1000));
  TEST_ASSERT_FALSE(q.sample(true, 5000));
  EdgeDetector e;
  TEST_ASSERT_FALSE(e.update(false));
  TEST_ASSERT_TRUE(e.update(true));
  TEST_ASSERT_FALSE(e.update(true));
  TEST_ASSERT_FALSE(e.update(false));
  TEST_ASSERT_TRUE(e.update(true));
}

// ---- touch --------------------------------------------------------------------------

static Gesture run(GestureClassifier& g, std::vector<std::tuple<bool, int, int, uint64_t>> samples) {
  Gesture out;
  for (auto& s : samples) {
    Gesture x = g.update(std::get<0>(s), std::get<1>(s), std::get<2>(s), std::get<3>(s));
    if (x.type != GestureType::None) out = x;
  }
  return out;
}

void test_gestures() {
  GestureClassifier g;
  Gesture t = run(g, {{true, 100, 100, 0}, {true, 104, 102, 50}, {false, 0, 0, 120}, {false, 0, 0, 200}});
  TEST_ASSERT_TRUE(t.type == GestureType::Tap);
  TEST_ASSERT_EQUAL(100, t.x);
  // A one-sample dropout doesn't split a touch.
  t = run(g, {{true, 50, 50, 0}, {false, 0, 0, 30}, {true, 50, 50, 50}, {false, 0, 0, 100}, {false, 0, 0, 200}});
  TEST_ASSERT_TRUE(t.type == GestureType::Tap);
  // Long press fires while held, once; the release is swallowed.
  GestureClassifier h;
  TEST_ASSERT_TRUE(h.update(true, 10, 10, 0).type == GestureType::None);
  TEST_ASSERT_TRUE(h.update(true, 12, 10, 799).type == GestureType::None);
  TEST_ASSERT_TRUE(h.update(true, 12, 10, 800).type == GestureType::LongPress);
  TEST_ASSERT_TRUE(h.update(true, 12, 10, 1500).type == GestureType::None);
  TEST_ASSERT_TRUE(h.update(false, 0, 0, 1600).type == GestureType::None);
  TEST_ASSERT_TRUE(h.update(false, 0, 0, 1700).type == GestureType::None);
  // Swipes.
  t = run(g, {{true, 60, 180, 0}, {true, 200, 190, 200}, {false, 0, 0, 250}, {false, 0, 0, 400}});
  TEST_ASSERT_TRUE(t.type == GestureType::SwipeRight);
  TEST_ASSERT_TRUE(isBack(t));
  t = run(g, {{true, 180, 300, 0}, {true, 170, 100, 200}, {false, 0, 0, 250}, {false, 0, 0, 400}});
  TEST_ASSERT_TRUE(t.type == GestureType::SwipeUp);
  // Moved too far for a tap, too little for a swipe: nothing.
  t = run(g, {{true, 100, 100, 0}, {true, 140, 100, 200}, {false, 0, 0, 250}, {false, 0, 0, 400}});
  TEST_ASSERT_TRUE(t.type == GestureType::None);
  // A slow drag isn't a swipe.
  t = run(g, {{true, 60, 180, 0}, {true, 200, 180, 2000}, {false, 0, 0, 2050}, {false, 0, 0, 2200}});
  TEST_ASSERT_TRUE(t.type == GestureType::None);
}

void test_touch_transform() {
  TouchTransform t;
  int x, y;
  mapTouch(t, 10, 20, x, y);
  TEST_ASSERT_EQUAL(10, x);
  TEST_ASSERT_EQUAL(20, y);
  t.swapXY = true;
  t.invertX = true;
  mapTouch(t, 10, 20, x, y);
  TEST_ASSERT_EQUAL(339, x);
  TEST_ASSERT_EQUAL(10, y);
  mapTouch(t, -5, 999, x, y);
  TEST_ASSERT_EQUAL(0, x);
  TEST_ASSERT_EQUAL(0, y);
}

// ---- canvas + renderer ----------------------------------------------------------

static std::vector<uint16_t> g_buf(360 * 360);

void test_canvas_basics() {
  Canvas c(360, 360, g_buf.data());
  c.fill(0);
  c.fillCircle(180, 180, 10, 0xFFFF);
  TEST_ASSERT_EQUAL_HEX16(0xFFFF, c.at(180, 180));
  TEST_ASSERT_EQUAL_HEX16(0, c.at(180, 195));
  int w = c.drawText(10, 100, "40", 2, 0xF800, Align::Left);
  TEST_ASSERT_EQUAL(textWidth(2, 2), w);
  TEST_ASSERT_EQUAL(22, w);
  TEST_ASSERT_EQUAL_STRING("a?b?", asciiOnly("a\xc3\xa9" "b\xe2\x82\xac").c_str());
  TEST_ASSERT_EQUAL_STRING("Very..", fitText("Very long name", textWidth(6, 1), 1).c_str());
  std::vector<uint8_t> qr;
  TEST_ASSERT_TRUE(makeQr("https://tcglense.example/life-devices/pair?code=ABCD-EFGH", qr));
  TEST_ASSERT_TRUE(qrSize(qr) >= 25);
  TEST_ASSERT_EQUAL_HEX16(0xF800, rgb565(255, 0, 0));
  TEST_ASSERT_EQUAL_HEX16(0x07E0, rgb565(0, 255, 0));
  TEST_ASSERT_EQUAL_HEX16(0x001F, rgb565(0, 0, 255));
}

void test_region_map_matches_regions() {
  for (int n = 1; n <= 12; n++) {
    Layout l = layoutFor(n);
    RegionMap m;
    m.build(l, 360, 360, kRegionGap);
    TEST_ASSERT_TRUE(m.builtFor(n));
    for (int y = 0; y < 360; y += 3)
      for (int x = 0; x < 360; x += 3) {
        int want = -1;
        for (int i = 0; i < n; i++)
          if (insideRegion(l, l.regions[i], x + 0.5f, y + 0.5f, kRegionGap)) want = i;
        TEST_ASSERT_EQUAL(want, m.at(x, y));
      }
  }
}

// WCAG contrast ratio of two RGB565 colours.
static double luminance(uint16_t c) {
  auto lin = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
  return 0.2126 * lin((c >> 11) / 31.0) + 0.7152 * lin(((c >> 5) & 63) / 63.0) + 0.0722 * lin((c & 31) / 31.0);
}
static double contrast(uint16_t a, uint16_t b) {
  double x = luminance(a), y = luminance(b);
  return (std::max(x, y) + 0.05) / (std::min(x, y) + 0.05);
}
// Perceptual distance: Euclidean in OKLab, x100.
static double colorDistance(uint16_t a, uint16_t b) {
  auto lab = [](uint16_t c, double* o) {
    auto lin = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    double r = lin((c >> 11) / 31.0), g = lin(((c >> 5) & 63) / 63.0), b = lin((c & 31) / 31.0);
    double l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
    double m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
    double s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
    o[0] = 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s;
    o[1] = 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s;
    o[2] = 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s;
  };
  double x[3], y[3];
  lab(a, x);
  lab(b, y);
  return 100 * std::sqrt((x[0] - y[0]) * (x[0] - y[0]) + (x[1] - y[1]) * (x[1] - y[1]) + (x[2] - y[2]) * (x[2] - y[2]));
}

void test_seat_colors_distinct() {
  for (int i = 0; i < kMaxSeats; i++)
    for (int j = 0; j < i; j++) {
      std::string m = "seats " + std::to_string(j + 1) + "/" + std::to_string(i + 1);
      // Seats side by side at some seat count: consecutive ones, and seat 1
      // with every possible last seat.
      double want = (j == i - 1 || j == 0) ? 9 : 5;
      TEST_ASSERT_TRUE_MESSAGE(colorDistance(kSeatPalette[i].dim, kSeatPalette[j].dim) > want, m.c_str());
      TEST_ASSERT_TRUE_MESSAGE(colorDistance(kSeatPalette[i].selected, kSeatPalette[j].selected) > want, m.c_str());
    }
  // Positions wrap instead of reading past the palette.
  TEST_ASSERT_EQUAL_HEX16(kSeatPalette[1].dim, seatColors(kMaxSeats + 1).dim);
  TEST_ASSERT_EQUAL_HEX16(kSeatPalette[kMaxSeats - 1].dim, seatColors(-1).dim);
}

void test_seat_colors_readable() {
  for (int i = 0; i < kMaxSeats; i++) {
    const SeatColors& s = kSeatPalette[i];
    std::string m = "seat " + std::to_string(i + 1);
    TEST_ASSERT_TRUE_MESSAGE(contrast(color::kText, s.dim) >= 4.5, m.c_str());
    TEST_ASSERT_TRUE_MESSAGE(contrast(color::kText, s.selected) >= 4.45, m.c_str());
    TEST_ASSERT_TRUE_MESSAGE(contrast(color::kSeatName, s.dim) >= 4.5, m.c_str());
    TEST_ASSERT_TRUE_MESSAGE(contrast(s.text, color::kCenter) >= 4.5, m.c_str());
    TEST_ASSERT_TRUE_MESSAGE(contrast(s.text, color::kBg) >= 4.5, m.c_str());
    // The selected shade is clearly the brighter of the two.
    TEST_ASSERT_TRUE_MESSAGE(luminance(s.selected) > luminance(s.dim), m.c_str());
    TEST_ASSERT_TRUE_MESSAGE(contrast(s.selected, s.dim) >= 1.8, m.c_str());
  }
  TEST_ASSERT_TRUE(contrast(color::kWarn, color::kCenter) >= 4.5);  // the pending change
}

void test_seat_color_follows_position() {
  // The app colours by position, so a gap (a removed seat) keeps the others.
  Canvas c(360, 360, g_buf.data());
  DeviceGame g = makeGame(1, "v", {40, 40});
  g.players[1].position = 4;
  int lives[2] = {40, 40}, pend[2] = {0, 0};
  c.fill(0);
  renderGame(g, lives, pend, 0, c);
  TEST_ASSERT_EQUAL_HEX16(kSeatPalette[4].dim, c.at(180, 20));
  TEST_ASSERT_EQUAL_HEX16(kSeatPalette[0].selected, c.at(180, 340));
}

void test_render_game_highlights_selected() {
  Canvas c(360, 360, g_buf.data());
  for (int n = 1; n <= 12; n++) {
    DeviceGame g = makeGame(1, "v", std::vector<int>(n, 40));
    std::vector<int> lives(n, 40), pend(n, 0);
    int sel = n - 1;
    c.fill(0);
    renderGame(g, lives.data(), pend.data(), sel, c);
    Layout l = layoutFor(n);
    // Sample a point inside each region, away from its label text: selected
    // seat uses the bright shade of its colour, the others their dark tint.
    for (int i = 0; i < n; i++) {
      const SeatRegion& r = l.regions[i];
      float rr = r.rOut - 6;
      float a = (r.a0 + r.span / 2) * 3.14159265f / 180.0f;
      int x = (int)(l.cx + rr * std::sin(a)), y = (int)(l.cy - rr * std::cos(a));
      if (n == 1) {
        x = 180;
        y = 20;
      }
      uint16_t want = i == sel ? kSeatPalette[i].selected : kSeatPalette[i].dim;
      TEST_ASSERT_EQUAL_HEX16_MESSAGE(want, c.at(x, y), ("n=" + std::to_string(n)).c_str());
      // Just inside the edge: the outline, on the selected seat only (and not
      // when there is only one).
      float e = r.rOut - 3;
      x = (int)(l.cx + e * std::sin(a)), y = (int)(l.cy - e * std::cos(a));
      TEST_ASSERT_EQUAL_HEX16_MESSAGE(i == sel && n > 1 ? color::kSeatOutline : want, c.at(x, y),
                                      ("n=" + std::to_string(n)).c_str());
    }
  }
}

static int countIn(int x0, int y0, int x1, int y1, uint16_t color) {
  int n = 0;
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++) n += g_buf[(size_t)y * 360 + x] == color;
  return n;
}

void test_render_every_screen() {
  FakeStorage st;
  FakeRng rng;
  App app(AppConfig(), st, rng);
  StoredSettings s;
  s.server = "https://t.example";
  app.begin(s, 0);
  Canvas c(360, 360, g_buf.data());
  auto inked = [&]() {
    int n = 0;
    for (uint16_t p : g_buf)
      if (p != 0) n++;
    return n;
  };
  renderApp(app, 0, c);  // connecting
  TEST_ASSERT_TRUE(inked() > 1000);
  app.setPortalInfo("TCGLense-Life-ABCD", "abcdefghjk", "192.168.4.1");
  app.setWifi(WifiState::Portal, 0);
  renderApp(app, 0, c);
  app.setWifi(WifiState::Up, 0);
  renderApp(app, 0, c);  // pairing, no code yet
  HttpRequest q;
  uint32_t t;
  app.nextRequest(Channel::Main, 0, q, t);
  app.onResponse(Channel::Main, resp(200, pairJson()), 0);
  renderApp(app, 1000, c);
  // A QR code: plenty of white modules.
  int white = 0;
  for (uint16_t p : g_buf)
    if (p == color::kQrLight) white++;
  TEST_ASSERT_TRUE(white > 5000);
  renderApp(app, 700000, c);  // expired locally
  app.nextRequest(Channel::Main, 5000, q, t);
  app.onResponse(Channel::Main, resp(200, approvedJson()), 5000);
  renderApp(app, 5000, c);  // picker, loading
  app.nextRequest(Channel::Main, 5000, q, t);
  app.onResponse(Channel::Main, resp(200, "{\"games\":[" + gameJson(42, "v", {40, 39}) + "]}"), 5000);
  renderApp(app, 5000, c);
  Gesture tap;
  tap.type = GestureType::Tap;
  tap.x = tap.y = 180;
  app.onGesture(tap, 5000);
  TEST_ASSERT_TRUE(app.screen() == Screen::Game);
  app.onKnob(-3, 5000);
  renderApp(app, 5000, c);
  app.setWifi(WifiState::Connecting, 5000);
  app.tick(6000);
  renderApp(app, 6000, c);  // "NO WI-FI" + unsent count
  // The status word stays within the local game label's space, clear of the seats.
  TEST_ASSERT_EQUAL_HEX16(color::kBad, c.at(180 - kOfflineLabelW / 2 + 4, kOfflineLabelY));
  TEST_ASSERT_EQUAL(0, countIn(130, kOfflineLabelY + kOfflineLabelH / 2 + 1, 230, 50, color::kBad));
  Gesture back;
  back.type = GestureType::LongPress;
  app.onGesture(back, 6000);
  app.onKnob(1, 6000);
  app.onGesture(tap, 6000);
  TEST_ASSERT_TRUE(app.screen() == Screen::NewGame);
  renderApp(app, 6000, c);
  app.onGesture(back, 6000);
  app.onGesture(back, 6000);
  TEST_ASSERT_TRUE(app.screen() == Screen::Settings);
  renderApp(app, 6000, c);
  TEST_ASSERT_TRUE(inked() > 1000);
}

// The button is drawn where offlineButtonAt() takes it, alone in its band and
// inside the round edge, also under a message.
void test_offline_button_is_clear() {
  const int top = kOfflineButtonY - kOfflineButtonH / 2, bottom = kOfflineButtonY + kOfflineButtonH / 2;
  for (int i = 0; i < 5; i++) {
    FakeStorage st;
    FakeRng rng;
    AppConfig cfg;
    cfg.firmware = "0.2.0";
    App app(cfg, st, rng);
    StoredSettings s;
    s.server = "https://" + std::string(40, 'x') + ".example";
    app.begin(s, 0);
    app.setPortalInfo("TCGLense-Life-ABCD", "abcdefghjk", "192.168.4.1");
    app.setWifi(i == 0 ? WifiState::Connecting : i == 1 ? WifiState::Portal : WifiState::Up, 0);
    if (i >= 3) {
      HttpRequest q;
      uint32_t t;
      app.nextRequest(Channel::Main, 0, q, t);
      app.onResponse(Channel::Main, resp(200, pairJson()), 0);
    }
    uint64_t now = i == 4 ? 700000 : 1000;  // 4: the code has expired
    app.serverRejected("not a usable URL, and a long text too", now);
    TEST_ASSERT_TRUE(hasOfflineButton(app.screen()));
    Canvas c(360, 360, g_buf.data());
    renderApp(app, now, c);
    std::string m = std::to_string(i);
    for (int y = top; y < bottom; y++)
      for (int x = 0; x < 360; x++) {
        float dx = x + 0.5f - 180, dy = y + 0.5f - 180, d = std::sqrt(dx * dx + dy * dy);
        uint16_t p = c.at(x, y);
        if (d >= 174) continue;  // the ring
        bool button = p == color::kSeatSelected || p == color::kText;
        TEST_ASSERT_TRUE_MESSAGE(button || p == color::kBg, m.c_str());
        if (button) TEST_ASSERT_TRUE_MESSAGE(offlineButtonAt(x, y), m.c_str());
      }
    TEST_ASSERT_TRUE_MESSAGE(countIn(90, top, 270, bottom, color::kSeatSelected) > 4000, m.c_str());
    // Whole: not cut by the edge.
    float hx = kOfflineButtonW / 2.0f - kOfflineButtonH / 2.0f, hy = kOfflineButtonY - 180;
    TEST_ASSERT_TRUE(std::sqrt(hx * hx + hy * hy) + kOfflineButtonH / 2.0f < 174);
  }
}

void test_offline_label_is_clear_of_the_seats() {
  auto apart = [](float ax, float ay, float aw, float ah, float bx, float by, float bw, float bh) {
    return std::fabs(ax - bx) >= (aw + bw) / 2 || std::fabs(ay - by) >= (ah + bh) / 2;
  };
  for (int n = 1; n <= 12; n++) {
    Layout l = layoutFor(n);
    for (const auto& r : l.regions) {
      std::string m = "n=" + std::to_string(n);
      TEST_ASSERT_TRUE_MESSAGE(apart(180, kOfflineLabelY, kOfflineLabelW, kOfflineLabelH, r.labelX, r.labelY,
                                     textWidth(3, r.lifeScale), digitHeight(r.lifeScale)), m.c_str());
      if (r.nameScale > 0)
        TEST_ASSERT_TRUE_MESSAGE(apart(180, kOfflineLabelY, kOfflineLabelW, kOfflineLabelH, r.labelX, r.nameY,
                                       textWidth(9, r.nameScale), 8 * r.nameScale), m.c_str());
    }
  }
  TEST_ASSERT_TRUE(textWidth(std::string(kOfflineLabel).size(), 1) < kOfflineLabelW);
}

void test_render_offline_screens() {
  FakeStorage st;
  FakeRng rng;
  App app(AppConfig(), st, rng);
  StoredSettings s;
  s.server = "https://t.example";
  s.token = "tcgd_" + std::string(64, 'b');
  s.tokenServer = s.server;
  app.begin(s, 0);
  app.setWifi(WifiState::Up, 0);
  Canvas c(360, 360, g_buf.data());
  auto send = [&](GestureType t, int y = 180) {
    Gesture g;
    g.type = t;
    g.x = 180;
    g.y = y;
    app.onGesture(g, 0);
  };
  // The list isn't there yet, the "Local game" item is.
  app.onKnob(1, 0);
  renderApp(app, 0, c);
  TEST_ASSERT_TRUE(countIn(40, 142, 320, 218, color::kSeatSelected) > 15000);
  // A server game with an unsent change underneath, and no Wi-Fi.
  HttpRequest q;
  uint32_t t;
  app.nextRequest(Channel::Main, 0, q, t);
  app.onResponse(Channel::Main, resp(200, "{\"games\":[" + gameJson(42, "v", {40, 39}) + "]}"), 0);
  app.onKnob(-2, 0);
  send(GestureType::Tap);
  TEST_ASSERT_TRUE(app.screen() == Screen::Game);
  app.onKnob(-3, 0);
  app.setWifi(WifiState::Portal, 0);
  send(GestureType::Tap, kOfflineButtonY);
  auto neutral = [&](Screen want) {
    TEST_ASSERT_EQUAL_STRING(screenName(want), screenName(app.screen()));
    app.tick(0);
    renderApp(app, 0, c);
    TEST_ASSERT_EQUAL_HEX16(color::kDim, c.at(3, 180));  // the ring
    TEST_ASSERT_EQUAL(0, countIn(100, 10, 260, 34, color::kBad) + countIn(100, 10, 260, 34, color::kWarn));
  };
  neutral(Screen::OfflineNew);
  send(GestureType::Tap, kOfflineFormRowY[2]);
  neutral(Screen::OfflineGame);
  TEST_ASSERT_TRUE(app.unsentChanges() > 0);
  TEST_ASSERT_EQUAL(0, countIn(100, 330, 260, 350, color::kWarn));  // no "N unsent"
  TEST_ASSERT_EQUAL_HEX16(color::kDim, c.at(180 - kOfflineLabelW / 2 + 4, kOfflineLabelY));
  TEST_ASSERT_EQUAL_HEX16(kSeatPalette[0].selected, c.at(100, 320));
  send(GestureType::SwipeRight);
  send(GestureType::Tap, kOfflineButtonY);
  neutral(Screen::OfflineMenu);
  app.onKnob(1, 0);
  send(GestureType::Tap);
  send(GestureType::Tap, kOfflineFormRowY[2]);
  neutral(Screen::OfflineReplace);
  TEST_ASSERT_EQUAL(0, countIn(50, 170, 310, 270, color::kBad));  // "Keep" first
  app.onKnob(1, 0);
  renderApp(app, 0, c);
  TEST_ASSERT_TRUE(countIn(50, 170, 310, 270, color::kBad) > 5000);
}

// What holding the setup screen does is on it, whole and with room around it, also
// under the "NO WI-FI" label. The settings it opens are drawn over the hotspot.
void test_setup_screen_hold_hint() {
  FakeStorage st;
  FakeRng rng;
  App app(AppConfig(), st, rng);
  StoredSettings s;
  s.server = "https://t.example";
  app.begin(s, 0);
  app.setPortalInfo("TCGLense-Life-ABCD", "abcdefghjk", "192.168.4.1");
  app.setWifi(WifiState::Portal, 0);
  Canvas c(360, 360, g_buf.data());
  for (bool closable : {false, true}) {
    app.setPortalClosable(closable);
    std::vector<uint16_t> want(360 * 360, color::kBg);
    Canvas ref(360, 360, want.data());
    ref.drawText(180, 44, closable ? "Hold: back" : "Hold: settings", 1, color::kDim, Align::Center);
    renderApp(app, 0, c);
    for (int y = 34; y <= 56; y++)
      for (int x = 100; x < 260; x++) TEST_ASSERT_EQUAL_HEX16(want[(size_t)y * 360 + x], c.at(x, y));
  }
  app.setPortalClosable(false);
  Gesture hold;
  hold.type = GestureType::LongPress;
  app.onGesture(hold, 0);
  TEST_ASSERT_TRUE(app.screen() == Screen::Settings);
  renderApp(app, 0, c);
  TEST_ASSERT_TRUE(countIn(60, 92, 300, 118, color::kSeatSelected) > 4000);  // the first row
  TEST_ASSERT_EQUAL_HEX16(color::kBad, c.at(180 - 40, 24));                 // "NO WI-FI"
}

void test_wifi_setup_shows_firmware_version() {
  auto renderFor = [](const std::string& ver, const std::string& serverErr) {
    FakeStorage st;
    FakeRng rng;
    AppConfig cfg;
    cfg.firmware = ver;
    App app(cfg, st, rng);
    StoredSettings s;
    s.server = "https://t.example";
    app.begin(s, 0);
    app.setPortalInfo("TCGLense-Life-ABCD", "abcdefghjk", "192.168.4.1");
    app.setWifi(WifiState::Portal, 0);
    if (!serverErr.empty()) app.serverRejected(serverErr, 0);
    std::vector<uint16_t> buf(360 * 360, 0);
    Canvas c(360, 360, buf.data());
    renderApp(app, 0, c);
    return buf;
  };
  auto a = renderFor("0.2.0", "");
  auto b = renderFor("0.2.1", "");
  auto e = renderFor("0.2.0", "bad URL");
  auto empty = renderFor("", "");
  auto bandInked = [](const std::vector<uint16_t>& buf) {
    int n = 0;
    for (int y = 332; y <= 340; y++)
      for (int x = 130; x <= 230; x++)
        if (buf[(size_t)y * 360 + x] == color::kDim) n++;
    return n;
  };
  TEST_ASSERT_EQUAL_INT(0, bandInked(empty));
  TEST_ASSERT_TRUE(bandInked(a) > 20);
  TEST_ASSERT_TRUE(bandInked(e) > 20);
  TEST_ASSERT_TRUE(a != b);
}

namespace {
// The same app twice, with and without a firmware version.
struct Pair {
  FakeStorage st;
  FakeRng rng;
  std::unique_ptr<App> apps[2];
  std::vector<uint16_t> buf[2];
  explicit Pair(bool ring = true) {
    for (int i = 0; i < 2; i++) {
      AppConfig cfg;
      cfg.firmware = i ? "0.2.1" : "";
      cfg.ledRing = ring;
      apps[i].reset(new App(cfg, st, rng));
      StoredSettings s;
      s.server = "https://t.example";
      apps[i]->begin(s, 0);
      buf[i].resize(360 * 360);
    }
  }
  template <class F>
  void both(F f) {
    for (auto& a : apps) f(*a);
  }
  void answer(const std::string& body, uint64_t now, Channel ch = Channel::Main) {
    both([&](App& a) {
      HttpRequest q;
      uint32_t t;
      TEST_ASSERT_TRUE(a.nextRequest(ch, now, q, t));
      a.onResponse(ch, resp(200, body), now);
    });
  }
  void gesture(GestureType type, uint64_t now, int y = 180) {
    Gesture g;
    g.type = type;
    g.x = 180;
    g.y = y;
    both([&](App& a) { a.onGesture(g, now); });
  }
  void check(const char* what, Screen screen, uint64_t now, bool version = true) {
    for (int i = 0; i < 2; i++) {
      TEST_ASSERT_TRUE_MESSAGE(apps[i]->screen() == screen, what);
      Canvas c(360, 360, buf[i].data());
      renderApp(*apps[i], now, c);
    }
    if (!version) {
      TEST_ASSERT_TRUE_MESSAGE(buf[0] == buf[1], what);
      return;
    }
    // Only the version's own box differs, and it is empty without it: nothing
    // else is drawn there.
    int ink = 0;
    for (int y = 0; y < 360; y++)
      for (int x = 0; x < 360; x++) {
        uint16_t without = buf[0][(size_t)y * 360 + x], with = buf[1][(size_t)y * 360 + x];
        bool box = y >= 331 && y <= 341 && x >= 155 && x <= 205;
        if (box) TEST_ASSERT_EQUAL_HEX16_MESSAGE(color::kBg, without, what);
        else TEST_ASSERT_EQUAL_HEX16_MESSAGE(without, with, what);
        ink += with != without;
      }
    TEST_ASSERT_TRUE_MESSAGE(ink > 20, what);
  }
};
}  // namespace

void test_version_on_every_screen_but_the_counters() {
  Pair p;
  p.check("connecting", Screen::WifiConnecting, 0);
  p.both([](App& a) {
    a.setPortalInfo("TCGLense-Life-ABCD", "abcdefghjk", "192.168.4.1");
    a.setWifi(WifiState::Portal, 0);
  });
  p.check("setup", Screen::WifiSetup, 0);
  p.both([](App& a) { a.serverRejected("bad URL", 0); });
  p.check("setup, error and toast", Screen::WifiSetup, 0);
  p.both([](App& a) { a.setWifi(WifiState::Up, 5000); });
  p.check("getting a code", Screen::Pairing, 5000);
  p.answer(pairJson(), 5000);
  p.check("code", Screen::Pairing, 6000);
  p.check("code expired", Screen::Pairing, 700000);
  p.answer(approvedJson(), 10000);
  p.check("games loading", Screen::Picker, 10000);
  p.answer("{\"games\":[" + gameJson(42, "v", {40, 39}) + "]}", 10000);
  p.check("games", Screen::Picker, 10000);
  p.gesture(GestureType::LongPress, 10000);
  p.check("settings", Screen::Settings, 10000);
  p.both([](App& a) { a.onKnob(1, 10000); });
  p.gesture(GestureType::Tap, 10000);
  p.check("editing the screen brightness, toast", Screen::Settings, 10000);
  p.check("editing the screen brightness, hint", Screen::Settings, 20000);
  p.gesture(GestureType::Tap, 10000);
  p.both([](App& a) { a.onKnob(1, 10000); });
  p.gesture(GestureType::Tap, 10000);
  p.check("editing the dimming delay, toast", Screen::Settings, 10000);
  p.check("editing the dimming delay, hint", Screen::Settings, 20000);
  p.gesture(GestureType::Tap, 10000);
  p.both([](App& a) { a.onKnob(1, 10000); });
  p.gesture(GestureType::Tap, 10000);
  p.check("editing the screen-off delay, toast", Screen::Settings, 10000);
  p.check("editing the screen-off delay, hint", Screen::Settings, 20000);
  p.gesture(GestureType::Tap, 10000);
  p.both([](App& a) { a.onKnob(1, 10000); });
  p.gesture(GestureType::Tap, 10000);
  p.check("editing the LED brightness, toast", Screen::Settings, 10000);
  p.check("editing the LED brightness, hint", Screen::Settings, 20000);
  p.gesture(GestureType::LongPress, 10000);
  p.gesture(GestureType::LongPress, 10000);
  p.both([](App& a) { a.onKnob(1, 10000); });
  p.gesture(GestureType::Tap, 10000);
  p.check("new game, toast", Screen::NewGame, 10000);
  p.check("new game, hint", Screen::NewGame, 20000);
  p.gesture(GestureType::Tap, 10000, kFormRowY[3]);
  p.check("starting", Screen::NewGame, 10000);
  p.answer("{\"game\":" + gameJson(43, "v1", {40, 40, 40}) + "}", 10000);
  p.check("counters", Screen::Game, 10000, false);
  p.both([](App& a) {
    a.onKnob(-3, 10000);
    a.setWifi(WifiState::Connecting, 10000);
    a.tick(11000);
  });
  p.check("counters, offline with unsent changes", Screen::Game, 11000, false);
}

// The local game's menu, form and warning have it, clear of their texts and
// buttons and of a message; its life counters don't. (Pair::check() finds
// anything that is drawn in the version's place.)
void test_version_on_the_local_game_screens() {
  for (WifiState wifi : {WifiState::Connecting, WifiState::Portal, WifiState::Up}) {
    Pair p;
    p.both([&](App& a) {
      a.setPortalInfo("TCGLense-Life-ABCD", "abcdefghjk", "192.168.4.1");
      a.setWifi(wifi, 0);
    });
    // With a message, then with the hint that is there without one.
    auto check = [&](const char* what, Screen screen, bool version = true) {
      p.both([](App& a) { a.serverRejected("not a usable URL, and a long text too", 0); });
      p.check(what, screen, 0, version);
      p.check(what, screen, 20000, version);
    };
    p.gesture(GestureType::Tap, 0, kOfflineButtonY);
    check("local form", Screen::OfflineNew);
    p.gesture(GestureType::Tap, 0, kOfflineFormRowY[2]);
    check("local counters", Screen::OfflineGame, false);
    p.both([](App& a) { a.onKnob(-3, 0); });
    check("local counters, turned", Screen::OfflineGame, false);
    p.gesture(GestureType::SwipeRight, 0);
    p.gesture(GestureType::Tap, 0, kOfflineButtonY);
    check("local menu", Screen::OfflineMenu);
    p.gesture(GestureType::Tap, 0, kOfflineMenuRows[1].y);
    p.gesture(GestureType::Tap, 0, kOfflineFormRowY[2]);
    check("replace warning", Screen::OfflineReplace);
  }
}

// On the local screens the hint and a message don't run into each other, nor
// into the last row.
void test_local_hints_and_messages_are_apart() {
  Pair p;
  p.gesture(GestureType::Tap, 0, kOfflineButtonY);
  const uint16_t pill = rgb565(60, 64, 80);
  auto check = [&](Screen screen, int lastRowBottom) {
    for (bool message : {false, true}) {
      if (message) p.both([](App& a) { a.serverRejected("not a usable URL, and a long text too", 0); });
      p.check(screenName(screen), screen, message ? 0 : 20000);
      auto row = [&](int y, uint16_t col) {
        int n = 0;
        for (int x = 0; x < 360; x++)  // inside the status ring, which is grey too
          if ((x - 180) * (x - 180) + (y - 180) * (y - 180) < 170 * 170) n += p.buf[1][(size_t)y * 360 + x] == col;
        return n;
      };
      // The rows of grey hint text between the last row and the version are never
      // the message's own or the ones touching it.
      int hint = 0;
      for (int y = lastRowBottom + 1; y < 330; y++) {
        if (!row(y, color::kDim)) continue;
        hint++;
        for (int near = y - 1; near <= y + 1; near++) TEST_ASSERT_EQUAL_MESSAGE(0, row(near, pill), screenName(screen));
      }
      if (!message) TEST_ASSERT_TRUE_MESSAGE(hint > 5, screenName(screen));
      TEST_ASSERT_EQUAL_MESSAGE(message, row(318, pill) > 0, screenName(screen));
    }
  };
  check(Screen::OfflineNew, kOfflineFormRowY[2] + 22);
  p.gesture(GestureType::Tap, 0, kOfflineFormRowY[2]);
  p.gesture(GestureType::SwipeRight, 0);
  p.gesture(GestureType::Tap, 0, kOfflineButtonY);
  check(Screen::OfflineMenu, kOfflineMenuRows[2].y + kOfflineMenuRows[2].h / 2);
  p.gesture(GestureType::Tap, 0, kOfflineMenuRows[1].y);
  p.gesture(GestureType::Tap, 0, kOfflineFormRowY[2]);
  check(Screen::OfflineReplace, kOfflineReplaceRows[1].y + kOfflineReplaceRows[1].h / 2);
}

void test_version_on_finished_and_long() {
  for (int n = 1; n <= kMaxSeats; n++) {
    Pair p;
    p.both([](App& a) { a.setWifi(WifiState::Up, 0); });
    p.answer(pairJson(), 0);
    p.answer(approvedJson(), 6000);
    p.answer("{\"games\":[" + gameJson(42, "v", std::vector<int>(n, 40)) + "]}", 6000);
    p.gesture(GestureType::Tap, 6000);
    p.check("counters", Screen::Game, 6000, false);
    p.answer("{\"changed\":true,\"game\":" + gameJson(42, "v2", std::vector<int>(n, 40), "finished",
                                     std::vector<std::string>(n, "draw")) + "}", 6000, Channel::Poll);
    p.check("finished", Screen::Finished, 6000);
  }
  // The game screen before there are counters to draw.
  Pair p;
  p.both([](App& a) { a.setWifi(WifiState::Up, 0); });
  p.answer(pairJson(), 0);
  p.answer(approvedJson(), 6000);
  p.answer("{\"games\":[" + gameJson(42, "v", {}) + "]}", 6000);
  p.gesture(GestureType::Tap, 6000);
  p.check("game without counters", Screen::Game, 6000);
  // A long version is cut to the round screen, inside the status ring.
  FakeStorage st;
  FakeRng rng;
  AppConfig cfg;
  std::vector<uint16_t> a(360 * 360), b(360 * 360);
  App plain(AppConfig(), st, rng);
  cfg.firmware = std::string(60, 'W');
  App wide(cfg, st, rng);
  Canvas ca(360, 360, a.data()), cb(360, 360, b.data());
  renderApp(plain, 0, ca);
  renderApp(wide, 0, cb);
  for (int y = 0; y < 360; y++)
    for (int x = 0; x < 360; x++)
      if ((x - 180) * (x - 180) + (y - 180) * (y - 180) > 175 * 175)
        TEST_ASSERT_EQUAL_HEX16(a[(size_t)y * 360 + x], b[(size_t)y * 360 + x]);
}

// ---- battery indicator --------------------------------------------------------------

static BatteryStatus onBattery(int percent) {
  BatteryStatus s;
  s.source = PowerSource::Battery;
  s.percent = percent;
  return s;
}
static BatteryStatus onUsb() {
  BatteryStatus s;
  s.source = PowerSource::External;
  return s;
}

static std::vector<uint16_t> rendered(const App& app, uint64_t now) {
  std::vector<uint16_t> buf(360 * 360, 0);
  Canvas c(360, 360, buf.data());
  renderApp(app, now, c);
  return buf;
}

// The seats of the life counters on screen, 0 on any other screen.
static size_t seatsOnScreen(const App& app) {
  if (app.screen() == Screen::OfflineGame) return app.offlineGame().seats();
  const GameSync* s = app.screen() == Screen::Game ? app.openSync() : nullptr;
  return s && s->hasGame() ? s->game().players.size() : 0;
}

// The indicator (and the version beside it, where that is shown), with 2 px
// around, must lie inside the status ring and cover nothing but the plain
// background of the screen. `bare`: the same app without a version.
static void checkBatteryIsClear(App& app, App& bare, uint64_t now, const std::string& what) {
  app.setBattery(BatteryStatus());
  bare.setBattery(BatteryStatus());
  std::vector<uint16_t> unknown = rendered(app, now), plain = rendered(bare, now);
  std::vector<uint16_t> grounds = {color::kBg};
  size_t seats = seatsOnScreen(app);
  if (seats >= 3) grounds = {color::kCenter};
  if (seats == 1 || seats == 2)
    for (size_t i = 0; i < seats; i++) {
      grounds.push_back(kSeatPalette[i].dim);
      grounds.push_back(kSeatPalette[i].selected);
    }
  for (const BatteryStatus& b : {onBattery(100), onBattery(0), onUsb()}) {
    app.setBattery(b);
    std::vector<uint16_t> with = rendered(app, now);
    int x0 = 360, y0 = 360, x1 = -1, y1 = -1;
    for (int y = 0; y < 360; y++)
      for (int x = 0; x < 360; x++)
        if (with[y * 360 + x] != plain[y * 360 + x]) {
          x0 = std::min(x0, x), x1 = std::max(x1, x);
          y0 = std::min(y0, y), y1 = std::max(y1, y);
        }
    TEST_ASSERT_TRUE_MESSAGE(x1 - x0 >= 35 && y1 - y0 >= 9, what.c_str());
    TEST_ASSERT_INT_WITHIN_MESSAGE(2, 360, x0 + x1 + 1, what.c_str());  // centred
    if (seats == 0) TEST_ASSERT_TRUE_MESSAGE(y0 == 331 && y1 == 340, what.c_str());  // one row
    for (int y = y0 - 2; y <= y1 + 2; y++)
      for (int x = x0 - 2; x <= x1 + 2; x++) {
        uint16_t p = plain[y * 360 + x];
        bool ok = std::find(grounds.begin(), grounds.end(), p) != grounds.end();
        // With two seats it sits on the line between them, outline included.
        if (seats == 2 && p == color::kSeatOutline && y >= 175 && y <= 184) ok = true;
        TEST_ASSERT_TRUE_MESSAGE(ok, (what + " at " + std::to_string(x) + "," + std::to_string(y)).c_str());
      }
  }
  app.setBattery(BatteryStatus());
  TEST_ASSERT_TRUE_MESSAGE(rendered(app, now) == unknown, what.c_str());
  if (seats > 0) TEST_ASSERT_TRUE_MESSAGE(unknown == plain, what.c_str());  // unknown draws nothing
}

namespace {
struct BatteryRig : Pair {
  using Pair::Pair;
  uint64_t now = 1000;
  App& app = *apps[1];
  void setWifi(WifiState w) {
    both([&](App& a) { a.setWifi(w, now); });
  }
  void knob(int steps) {
    both([&](App& a) { a.onKnob(steps, now); });
  }
  void act(GestureType type) { gesture(type, now); }
  void pair() {
    setWifi(WifiState::Up);
    answer(pairJson(), now);
    now += 5000;
    answer(approvedJson(), now);
  }
  void openGame(const std::vector<int>& lives) {
    pair();
    answer("{\"games\":[" + gameJson(42, "v", lives) + "]}", now);
    act(GestureType::Tap);
    TEST_ASSERT_TRUE(app.screen() == Screen::Game);
  }
  // Start a local game from the current screen, which must have the button for it.
  void openLocal(int players, int life) {
    gesture(GestureType::Tap, now, kOfflineButtonY);
    TEST_ASSERT_TRUE(app.screen() == Screen::OfflineNew);
    knob(players - app.offlineForm().players);
    gesture(GestureType::Tap, now, kOfflineFormRowY[1]);
    for (int i = 0; i < 3000 && app.offlineForm().life != life; i++) knob(app.offlineForm().life < life ? 1 : -1);
    gesture(GestureType::Tap, now, kOfflineFormRowY[2]);
    TEST_ASSERT_TRUE(app.screen() == Screen::OfflineGame);
    TEST_ASSERT_EQUAL(players, app.offlineGame().seats());
    TEST_ASSERT_EQUAL(life, app.offlineGame().life(0));
  }
  // The same with a server game of `online` seats open underneath.
  void openLocalOver(int online, int players, int life) {
    openGame(std::vector<int>(online, 40));
    setWifi(WifiState::Portal);
    openLocal(players, life);
    setWifi(WifiState::Up);
    TEST_ASSERT_TRUE(app.openSync() && app.openSync()->hasGame());
    TEST_ASSERT_EQUAL(online, (int)app.openSync()->game().players.size());
  }
  void clear(const std::string& what) {
    checkBatteryIsClear(app, *apps[0], now, what);
    checkBatteryIsClear(*apps[0], *apps[0], now, what + ", no version");
  }
  // As it is, offline, and each with a message up.
  void clearAll(const std::string& what) {
    WifiState wifi = app.wifi();
    now += 60000;  // the last message is gone
    clear(what);
    both([&](App& a) { a.serverRejected("bad URL", now); });
    clear(what + " + toast");
    if (wifi != WifiState::Up) return;
    setWifi(WifiState::Connecting);
    clear(what + " + offline + toast");
    now += 60000;
    clear(what + " + offline");
    setWifi(WifiState::Up);
  }
};
}  // namespace

void test_battery_clear_on_every_screen() {
  BatteryRig r;
  r.clearAll("connecting");
  r.both([](App& a) { a.setPortalInfo("TCGLense-Life-ABCD", "abcdefghjk", "192.168.4.1"); });
  r.setWifi(WifiState::Portal);
  r.clearAll("setup");
  r.act(GestureType::LongPress);
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Settings);
  r.clearAll("settings over the hotspot");
  r.act(GestureType::LongPress);
  r.both([](App& a) { a.setPortalClosable(true); });
  r.clearAll("setup, closable");
  r.setWifi(WifiState::Up);
  r.clearAll("pairing, no code");
  r.answer(pairJson(), r.now);
  r.clear("pairing");
  r.now += 5000;
  r.answer(approvedJson(), r.now);
  r.clearAll("picker, loading");
  r.answer("{\"games\":[" + gameJson(42, "v", std::vector<int>(12, 40)) + "," + gameJson(43, "v", {40}) + "]}", r.now);
  r.knob(1);
  r.clearAll("picker");
  r.knob(9);
  r.clearAll("picker, on Local game");
  r.knob(-1);
  r.act(GestureType::Tap);
  TEST_ASSERT_TRUE(r.app.screen() == Screen::NewGame);
  for (int i = 0; i < 4; i++, r.act(GestureType::Tap)) r.clearAll("new game");
  BatteryRig expired;
  expired.setWifi(WifiState::Up);
  expired.answer(pairJson(), expired.now);
  expired.now += 700000;
  expired.clear("pairing, expired");
  BatteryRig empty;  // the game screen without counters
  empty.openGame({});
  empty.clearAll("game without seats");
}

void test_battery_clear_in_settings() {
  for (bool ring : {false, true}) {
    BatteryRig r(ring);
    r.pair();
    r.act(GestureType::LongPress);
    TEST_ASSERT_TRUE(r.app.screen() == Screen::Settings);
    TEST_ASSERT_EQUAL(ring ? 7 : 6, r.app.settingsRows());
    for (int i = 0; i < r.app.settingsRows(); i++, r.knob(1))
      r.clearAll("settings, " + std::to_string(r.app.settingsRows()) + " rows, on " + std::to_string(i));
    for (int row = 1; row <= (ring ? 4 : 3); row++) {
      r.knob(-10);
      r.knob(row);
      r.act(GestureType::Tap);
      for (int steps : {0, -20, 20}) {  // the default, both ends
        r.knob(steps);
        TEST_ASSERT_TRUE(r.app.editing(r.app.settingsRow(row)));
        r.clearAll("editing row " + std::to_string(row) + " after " + std::to_string(steps));
      }
      r.act(GestureType::Tap);
    }
  }
}

// The highlighted row keeps clear of everything around it: the other rows, the
// header, the hint or a message, and the status ring. While a setting is edited,
// its label and value are apart.
void test_settings_rows_are_apart() {
  for (bool ring : {false, true}) {
    BatteryRig r(ring);
    r.pair();
    r.act(GestureType::LongPress);
    auto check = [&](int row, bool toast) {
      std::string what = std::to_string(r.app.settingsRows()) + " rows, on " + std::to_string(row);
      if (r.app.editing()) what += ", editing";
      if (toast) what += ", toast";
      std::vector<uint16_t> b = rendered(r.app, r.now);
      auto at = [&](int x, int y) { return b[(size_t)y * 360 + x]; };
      uint16_t pill = r.app.settingsRow(row) == SettingsRow::Forget ? color::kBad : color::kSeatSelected;
      int y0 = 360, y1 = -1;
      for (int y = 0; y < 360; y++)
        for (int x = 0; x < 360; x++)
          if (at(x, y) == pill) y0 = std::min(y0, y), y1 = std::max(y1, y);
      TEST_ASSERT_TRUE_MESSAGE(y1 - y0 >= 25, what.c_str());
      for (int y : {y0 - 2, y0 - 1, y1 + 1, y1 + 2})
        for (int x = 0; x < 360; x++)
          if ((x - 180) * (x - 180) + (y - 180) * (y - 180) < 173 * 173)
            TEST_ASSERT_EQUAL_HEX16_MESSAGE(color::kBg, at(x, y), (what + " at y " + std::to_string(y)).c_str());
      for (int y = 0; y < 360; y++)
        for (int x = 0; x < 360; x++) {
          int d = (x - 180) * (x - 180) + (y - 180) * (y - 180);
          if (d > 168 * 168 && d < 173 * 173) TEST_ASSERT_EQUAL_HEX16_MESSAGE(color::kBg, at(x, y), what.c_str());
        }
      if (!r.app.editing()) return;
      int label = 0, value = 360;  // the label's last column, the value's first
      for (int y = y0 + 8; y <= y1 - 8; y++)
        for (int x = 34; x < 326; x++) {
          if (at(x, y) == color::kDim) label = std::max(label, x);
          if (at(x, y) == color::kText) value = std::min(value, x);
        }
      TEST_ASSERT_TRUE_MESSAGE(label > 100 && value < 326 && value - label >= 12, what.c_str());
    };
    auto both = [&](int row) {
      r.now += 20000;
      check(row, false);
      r.both([&](App& a) { a.serverRejected("not a usable URL, and a long text too", r.now); });
      check(row, true);
    };
    for (int i = 0; i < r.app.settingsRows(); i++, r.knob(1)) both(i);
    for (int row = 1; row <= (ring ? 4 : 3); row++) {
      r.knob(-10);
      r.knob(row);
      r.act(GestureType::Tap);
      for (int steps : {-20, 1, 1, 1, 1, 20}) {  // every delay, both ends of the others
        r.knob(steps);
        both(row);
      }
      r.act(GestureType::Tap);
    }
  }
}

void test_battery_clear_in_every_game() {
  for (int n = 1; n <= 12; n++)
    for (int life : {7, -120, 9999}) {
      std::string what = std::to_string(n) + " seats at " + std::to_string(life);
      BatteryRig r;
      std::vector<int> lives(n, life);
      r.openGame(lives);
      r.clearAll(what);
      for (int seat = 0; seat < std::min(n, 2); seat++) {  // with two, both halves
        Gesture g;
        g.type = GestureType::Tap;
        g.x = (int)r.app.layout().regions[seat].labelX;
        g.y = (int)r.app.layout().regions[seat].labelY;
        r.both([&](App& a) { a.onGesture(g, r.now); });
        TEST_ASSERT_EQUAL(seat, r.app.selectedSeatIndex());
        r.knob(-13);
        r.clearAll(what + ", changes unsent");
      }
      std::string over = gameJson(42, "v2", lives, "finished", std::vector<std::string>(n, "loss"));
      r.answer("{\"changed\":true,\"game\":" + over + "}", r.now, Channel::Poll);
      TEST_ASSERT_TRUE(r.app.screen() == Screen::Finished);
      r.clearAll(what + ", finished");
    }
}

void test_battery_clear_on_the_local_game_screens() {
  for (WifiState wifi : {WifiState::Connecting, WifiState::Portal, WifiState::Up}) {
    BatteryRig r;
    r.setWifi(wifi);
    auto at = [&](Screen want, int focus) {
      TEST_ASSERT_EQUAL_STRING(screenName(want), screenName(r.app.screen()));
      r.clearAll(std::string(screenName(want)) + ", on " + std::to_string(focus));
    };
    r.gesture(GestureType::Tap, r.now, kOfflineButtonY);
    at(Screen::OfflineNew, 0);
    r.gesture(GestureType::Tap, r.now, kOfflineFormRowY[1]);
    at(Screen::OfflineNew, 1);
    r.gesture(GestureType::Tap, r.now, kOfflineFormRowY[2]);
    TEST_ASSERT_TRUE(r.app.screen() == Screen::OfflineGame);
    r.act(GestureType::SwipeRight);
    r.gesture(GestureType::Tap, r.now, kOfflineButtonY);
    for (int i = 0; i < App::kOfflineMenuItems; i++, r.knob(1)) at(Screen::OfflineMenu, i);
    r.gesture(GestureType::Tap, r.now, kOfflineMenuRows[1].y);
    r.gesture(GestureType::Tap, r.now, kOfflineFormRowY[2]);
    for (int i = 0; i < 2; i++, r.knob(1)) at(Screen::OfflineReplace, i);
    r.act(GestureType::SwipeRight);
    at(Screen::OfflineNew, 2);  // Start has the focus
  }
}

// On its own, and over a server game that has another number of seats: the
// indicator goes by the game on screen.
void test_battery_clear_in_every_local_game() {
  for (int n = 1; n <= 12; n++)
    for (int online : {0, n <= 2 ? 12 : 1, n == 2 ? 1 : 2})
      for (int life : {7, 9999}) {
        std::string what = std::to_string(n) + " local seats at " + std::to_string(life) + " over " + std::to_string(online);
        BatteryRig r;
        if (online) r.openLocalOver(online, n, life);
        else r.openLocal(n, life);
        TEST_ASSERT_EQUAL_MESSAGE(online == 0, r.app.openSync() == nullptr, what.c_str());
        r.clearAll(what);
        for (int seat = 0; seat < std::min(n, 2); seat++) {
          Layout l = layoutFor(n);
          Gesture g;
          g.type = GestureType::Tap;
          g.x = (int)l.regions[seat].labelX;
          g.y = (int)l.regions[seat].labelY;
          r.both([&](App& a) { a.onGesture(g, r.now); });
          TEST_ASSERT_EQUAL(seat, r.app.offlineGame().selected());
          r.knob(-127);
          TEST_ASSERT_EQUAL(-127, r.app.offlineGame().delta(seat));
          r.clearAll(what + ", turned");
        }
      }
}

void test_battery_look() {
  BatteryRig r;
  auto count = [&](const BatteryStatus& b, uint16_t col) {
    r.app.setBattery(b);
    std::vector<uint16_t> buf = rendered(r.app, r.now);
    int n = 0;
    for (int y = 329; y <= 342; y++) n += (int)std::count(&buf[y * 360 + 125], &buf[y * 360 + 235], col);
    return n;
  };
  // The fill follows the level...
  int last = 0;
  for (int p = 25; p <= 100; p += 25) {
    int n = count(onBattery(p), color::kOk);
    TEST_ASSERT_TRUE(n > last);
    last = n;
  }
  // ...its colour the thresholds...
  TEST_ASSERT_EQUAL(0, count(onBattery(25), color::kWarn));
  TEST_ASSERT_TRUE(count(onBattery(20), color::kWarn) > 50);
  TEST_ASSERT_TRUE(count(onBattery(15), color::kWarn) > 50);
  TEST_ASSERT_TRUE(count(onBattery(10), color::kBad) > 50);
  TEST_ASSERT_TRUE(count(onBattery(0), color::kBad) > 50);
  // ...and external power looks like none of them.
  TEST_ASSERT_TRUE(count(onUsb(), color::kAccent) > 100);
  for (uint16_t c : {color::kOk, color::kWarn, color::kBad, color::kSeatName}) TEST_ASSERT_EQUAL(0, count(onUsb(), c));
  // Readable on both grounds it is drawn on.
  for (uint16_t ground : {color::kBg, color::kCenter})
    for (uint16_t c : {color::kSeatName, color::kWarn, color::kBad, color::kAccent})
      TEST_ASSERT_TRUE(contrast(c, ground) >= 3.9);
}

// The indicator and `version` (if any) centred on row `cy`: both texts pixel for
// pixel, how far it is filled (px; -1 = the USB bolt), and nothing but `ground`
// for 2 px around the row.
static void checkBatteryDrawn(App& app, uint64_t now, int cy, uint16_t ground, const std::string& version,
                              const BatteryStatus& b, const std::string& label, uint16_t col, int fill) {
  app.setBattery(b);
  std::vector<uint16_t> buf = rendered(app, now), ref(360 * 360, ground);
  int w = 26 + textWidth(label.size(), 1);  // body 20, nub 2, gap 4
  int row = version.empty() ? w : w + 8 + textWidth(version.size(), 1), x0 = 180 - row / 2;
  Canvas c(360, 360, ref.data());
  c.drawText(x0 + 26, cy, label, 1, col, Align::Left);
  c.drawText(x0 + w + 8, cy, version, 1, color::kDim, Align::Left);
  std::string what = label + " " + version + " at y=" + std::to_string(cy);
  int filled = 0, bolt = 0;
  for (int y = cy - 7; y < cy + 7; y++)
    for (int x = x0 - 2; x < x0 + row + 2; x++) {
      uint16_t p = buf[y * 360 + x];
      bool outside = y < cy - 5 || y >= cy + 5 || x < x0 || x >= x0 + 22;  // of the battery itself
      if (outside) TEST_ASSERT_EQUAL_HEX16_MESSAGE(ref[y * 360 + x], p, what.c_str());
      if (x <= x0 || x >= x0 + 19 || y <= cy - 5 || y >= cy + 4) continue;  // inside its outline:
      if (y == cy && p != ground) filled++;
      if (p == ground) bolt++;
    }
  if (fill >= 0) TEST_ASSERT_EQUAL_MESSAGE(fill, filled, what.c_str());
  else TEST_ASSERT_TRUE_MESSAGE(bolt >= 12 && bolt <= 40, what.c_str());  // dark on a solid body
}

void test_battery_label_fill_and_ground() {
  auto look = [](App& app, uint64_t now, int cy, uint16_t ground, const std::string& version) {
    checkBatteryDrawn(app, now, cy, ground, version, onBattery(0), "0%", color::kBad, 0);
    checkBatteryDrawn(app, now, cy, ground, version, onBattery(50), "50%", color::kSeatName, 8);
    checkBatteryDrawn(app, now, cy, ground, version, onBattery(75), "75%", color::kSeatName, 12);
    checkBatteryDrawn(app, now, cy, ground, version, onBattery(100), "100%", color::kSeatName, 16);
    checkBatteryDrawn(app, now, cy, ground, version, onUsb(), "USB", color::kAccent, -1);
  };
  BatteryRig other;
  look(other.app, other.now, 336, color::kBg, "v0.2.1");
  look(*other.apps[0], other.now, 336, color::kBg, "");
  const int kGameY[3] = {290, 180, 131};  // 1 and 2 seats: a pill of its own; 3: the centre disc
  for (int n = 1; n <= 3; n++) {
    BatteryRig r;
    r.openGame(std::vector<int>(n, 40));
    look(r.app, r.now, kGameY[n - 1], color::kCenter, "");
    BatteryRig local, over;
    local.openLocal(n, 40);
    look(local.app, local.now, kGameY[n - 1], color::kCenter, "");
    over.openLocalOver(n % 3 + 1, n, 40);
    look(over.app, over.now, kGameY[n - 1], color::kCenter, "");
  }
  BatteryRig form;
  form.gesture(GestureType::Tap, form.now, kOfflineButtonY);
  look(form.app, form.now, 336, color::kBg, "v0.2.1");
}

void test_battery_beside_a_long_version() {
  auto check = [](const std::string& firmware, const BatteryStatus& b, const std::string& label, uint16_t col,
                  int fill, const std::string& shown) {
    FakeStorage st;
    FakeRng rng;
    AppConfig cfg;
    cfg.firmware = "";
    App bare(cfg, st, rng);
    cfg.firmware = firmware;
    App app(cfg, st, rng);
    checkBatteryDrawn(app, 0, 336, color::kBg, shown, b, label, col, fill);
    checkBatteryIsClear(app, bare, 0, firmware);
  };
  check("10.20.30", onBattery(100), "100%", color::kSeatName, 16, "v10.20.30");  // whole
  // Cut, and the battery is not.
  check(std::string(60, 'W'), onBattery(100), "100%", color::kSeatName, 16, "vWWWWWWW..");
  check(std::string(60, 'W'), onUsb(), "USB", color::kAccent, -1, "vWWWWWWWW..");
}

// ---- voice print ------------------------------------------------------------------------

namespace {
// Two apps with the same game; only the second one may offer voice prints.
struct VoiceUi {
  FakeStorage st;
  FakeRng rng;
  std::unique_ptr<App> apps[2];
  App& app;
  uint64_t now = 1000;
  std::vector<int16_t> pcm = std::vector<int16_t>(16000, 1000);
  explicit VoiceUi(int seats, int life = 40) : app(make(1)) {
    make(0);
    for (auto& a : apps) {
      a->setWifi(WifiState::Up, now);
      StoredSettings s;
      s.server = s.tokenServer = "https://t.example";
      s.token = "tcgd_" + std::string(64, 'b');
      a->begin(s, now);
      answer(*a, Channel::Main, "{\"games\":[" + gameJson(42, "v", std::vector<int>(seats, life)) +
                                    "],\"voice_print\":true}");
      tap(*a, 180, 180);
    }
    TEST_ASSERT_TRUE(app.screen() == Screen::Game);
  }
  App& make(int i) {
    AppConfig cfg;
    cfg.firmware = "0.2.1";
    cfg.mic = i == 1;
    apps[i].reset(new App(cfg, st, rng));
    return *apps[i];
  }
  void answer(App& a, Channel ch, const std::string& body, int status = 200) {
    HttpRequest q;
    uint32_t t;
    TEST_ASSERT_TRUE(a.nextRequest(ch, now, q, t));
    a.onResponse(ch, resp(status, body), now);
  }
  void voice(const std::string& body, int status = 200) { answer(app, Channel::Voice, body, status); }
  void tap(App& a, int x, int y) {
    Gesture g;
    g.type = GestureType::Tap;
    g.x = x;
    g.y = y;
    a.onGesture(g, now);
  }
  void button(int side) {
    now += 1000;
    tap(app, 180 + side * kVoiceButtonDx, kVoiceButtonY);
  }
  void listen() {
    MicSpot m = micSpot(app.layout());
    tap(app, m.x, m.y);
    TEST_ASSERT_TRUE(app.screen() == Screen::VoiceListening);
  }
  void toThinking(const std::string& heard) {
    listen();
    uint32_t rec = app.voice().mic();
    tap(app, 180, 180);
    app.onMicClip(rec, pcm.data(), pcm.size(), false, now);
    voice("{\"text\":\"" + heard + "\"}");
  }
  void toReview(const std::string& message, const std::string& printers, const std::string& proposals) {
    toThinking("x");
    voice("{\"message\":\"" + message + "\",\"printers\":[" + printers + "],\"proposals\":[" + proposals + "]}");
    TEST_ASSERT_TRUE(app.screen() == Screen::VoiceReview);
  }
};

std::string printerJson(int id, const std::string& name, bool online) {
  return "{\"id\":" + std::to_string(id) + ",\"name\":\"" + name + "\",\"online\":" + (online ? "true" : "false") + "}";
}
std::string proposalJson(const std::string& id, const std::string& title, const std::string& detail) {
  return "{\"id\":\"" + id + "\",\"title\":\"" + title + "\",\"detail\":\"" + detail + "\",\"copies\":10}";
}

// Everything on a voice screen lies inside the round panel and its status ring.
void checkVoiceScreen(const App& app, uint64_t now, const std::string& what) {
  std::vector<uint16_t> buf = rendered(app, now);
  int inked = 0;
  for (int y = 0; y < 360; y++)
    for (int x = 0; x < 360; x++) {
      uint16_t p = buf[y * 360 + x];
      if (p == color::kBg) continue;
      float d = std::hypot(x + 0.5f - 180, y + 0.5f - 180);
      if (d >= 175) continue;  // the ring
      inked++;
      TEST_ASSERT_TRUE_MESSAGE(d < 172, (what + " touches the rim at " + std::to_string(x) + "," + std::to_string(y)).c_str());
    }
  TEST_ASSERT_TRUE_MESSAGE(inked > 300, what.c_str());
}
}  // namespace

// The microphone covers nothing but plain ground, whatever the totals, and
// without one every layout is what it always was.
void test_mic_is_clear_in_every_game() {
  for (int n = 1; n <= 12; n++)
    for (int life : {7, -120, 9999})
      for (int turned : {0, -13})
        for (int battery : {0, 1, 2}) {
          std::string what = std::to_string(n) + " seats at " + std::to_string(life);
          VoiceUi v(n, life);
          for (auto& a : v.apps) {
            a->onKnob(turned, v.now);
            // The battery is elsewhere with 2 seats: compared without it, then checked on its own.
            a->setBattery(battery == 0 ? BatteryStatus() : battery == 1 ? onBattery(100) : onUsb());
          }
          std::vector<uint16_t> bare = rendered(*v.apps[0], v.now), with = rendered(v.app, v.now);
          MicSpot m = micSpot(v.app.layout());
          int ink = 0;
          for (int y = 0; y < 360; y++)
            for (int x = 0; x < 360; x++) {
              size_t i = (size_t)y * 360 + x;
              // The button, or the icon with a pixel around it.
              bool small = v.app.layout().centerR <= 64;
              int w = m.button ? m.button + 1 : small ? 5 : 6, h = m.button ? m.button + 1 : small ? 7 : 9;
              bool spot = std::abs(x - m.x) <= w && std::abs(y - m.y) <= h;
              if (with[i] != bare[i]) {
                bool pill = n == 2 && battery && y >= 170 && y <= 190 && x >= 145 && x <= 285;
                TEST_ASSERT_TRUE_MESSAGE(spot || pill, (what + " outside at " + std::to_string(x) + "," + std::to_string(y)).c_str());
                ink += spot;
              }
              if (!spot || (n == 2 && battery)) continue;
              bool ground = bare[i] == color::kCenter;
              if (n <= 2)
                for (int s = 0; s < n; s++)
                  ground |= bare[i] == kSeatPalette[s].dim || bare[i] == kSeatPalette[s].selected;
              if (n == 2) ground |= bare[i] == color::kBg || bare[i] == color::kSeatOutline;
              TEST_ASSERT_TRUE_MESSAGE(ground, (what + " covers something at " + std::to_string(x) + "," + std::to_string(y)).c_str());
            }
          TEST_ASSERT_TRUE_MESSAGE(ink > 40, what.c_str());
          // Off again without Wi-Fi: the same picture as without a microphone.
          for (auto& a : v.apps) a->setWifi(WifiState::Connecting, v.now);
          TEST_ASSERT_TRUE_MESSAGE(rendered(*v.apps[0], v.now) == rendered(v.app, v.now), what.c_str());
        }
}

// The battery beside the microphone (2 seats) hides nothing of the totals.
void test_battery_beside_the_mic() {
  for (int life : {7, -120, 9999}) {
    VoiceUi v(2, life);
    std::vector<uint16_t> plain = rendered(v.app, v.now);
    v.app.setBattery(onBattery(100));
    std::vector<uint16_t> with = rendered(v.app, v.now);
    int ink = 0;
    for (int y = 0; y < 360; y++)
      for (int x = 0; x < 360; x++) {
        size_t i = (size_t)y * 360 + x;
        if (with[i] == plain[i]) continue;
        ink++;
        bool ground = plain[i] == color::kBg || plain[i] == color::kSeatOutline;
        for (int s = 0; s < 2; s++) ground |= plain[i] == kSeatPalette[s].dim || plain[i] == kSeatPalette[s].selected;
        TEST_ASSERT_TRUE_MESSAGE(ground, (std::to_string(x) + "," + std::to_string(y)).c_str());
      }
    TEST_ASSERT_TRUE(ink > 300);
  }
}

static int countRect(const VoiceUi& v, int x0, int y0, int x1, int y1, uint16_t color) {
  std::vector<uint16_t> buf = rendered(v.app, v.now);
  int n = 0;
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++) n += buf[(size_t)y * 360 + x] == color;
  return n;
}

// The longest message (300) is all there on its own page, down to the last word.
void test_whole_message_is_shown() {
  std::string text;
  while (text.size() < 290) text += "wonderful ";
  std::string dot = text.substr(0, 289), end = dot + " wwwwwwwwww";
  TEST_ASSERT_EQUAL(300, (int)end.size());
  std::vector<uint16_t> shown[2];
  for (int i = 0; i < 2; i++) {
    VoiceUi v(4);
    v.toReview(i ? end : dot + " wwwwwwwwwi", printerJson(3, "Kitchen", true), proposalJson("a", "Human", ""));
    v.tap(v.app, 180, kVoiceSaidBottom);
    shown[i] = rendered(v.app, v.now);
  }
  TEST_ASSERT_TRUE(shown[0] != shown[1]);  // so the last letter is on screen
  // One that fits has no cue.
  VoiceUi v(4);
  v.toReview("Two Humans.", printerJson(3, "Kitchen", true), proposalJson("a", "Human", ""));
  TEST_ASSERT_EQUAL(0, countRect(v, 40, 205, 320, 229, color::kAccent));
}

void test_voice_screens_fit() {
  const std::string w80(80, 'W'), words = "Jace, Vryn\xe2\x80\x99s Prodigy // Jace, Telepath Unbound of the Very Long Name in";
  const std::string longText = "I looked for that and found nothing that fits, so please say the whole name of the card or the "
                               "token once more, for example print two one one white Human tokens, and add the set if you want a "
                               "certain picture. You can also ask for several things at once, up to five.";
  {
    VoiceUi v(4);
    v.listen();
    checkVoiceScreen(v.app, v.now, "listening, no sound yet");
    for (int i = 0; i < VoiceFlow::kLevels; i++) v.app.onMicLevel(v.app.voice().mic(), 200 + i * 80, 100, v.now);
    checkVoiceScreen(v.app, v.now, "listening, loud");
  }
  for (const std::string& heard : {std::string("two humans"), longText + longText.substr(0, 200), std::string(500, 'W')}) {
    VoiceUi v(4);
    v.toThinking(heard);
    TEST_ASSERT_TRUE(v.app.screen() == Screen::VoiceWorking);
    checkVoiceScreen(v.app, v.now, "heard");
    v.voice("{\"error\":\"" + longText.substr(0, 260) + "\"}", 503);
    TEST_ASSERT_TRUE(v.app.screen() == Screen::VoiceMessage);
    checkVoiceScreen(v.app, v.now, "message");
  }
  for (const std::string& title : {std::string("Human"), words, w80})
    for (const std::string& detail : {std::string(), std::string("Token Creature \xe2\x80\x94 Human 1/1 (TMOM 1)"), w80})
      for (bool several : {false, true}) {
        VoiceUi v(4);
        std::string printers = printerJson(3, several ? w80.substr(0, 60) : "Kitchen", false);
        if (several) printers += "," + printerJson(4, "Attic", true);
        std::string p = proposalJson("a", title, detail);
        if (several) p += "," + proposalJson("b", title, detail) + "," + proposalJson("c", title, detail) + "," +
                          proposalJson("d", title, detail) + "," + proposalJson("e", title, detail);
        v.toReview(longText.substr(0, 260), printers, p);
        checkVoiceScreen(v.app, v.now, "review of " + title);
        TEST_ASSERT_TRUE(countRect(v, 40, 219, 320, 229, color::kAccent) > 40);  // "Tap: read all"
        v.tap(v.app, 180, kVoiceSaidBottom);
        TEST_ASSERT_TRUE(v.app.voice().reading());
        checkVoiceScreen(v.app, v.now, "whole message");
        v.now += 1000;
        v.tap(v.app, 180, 180);
        for (int i = 0; i < (several ? 5 : 1); i++) v.button(1);
        TEST_ASSERT_TRUE(v.app.screen() == Screen::VoicePrinting);
        checkVoiceScreen(v.app, v.now, "printing");
        if (several) v.voice("{\"error\":\"" + w80 + "\"}", 404);
        for (int i = several; i < (several ? 5 : 1); i++) v.voice("{\"duplicate\":false,\"job_id\":1}");
        TEST_ASSERT_TRUE(v.app.screen() == Screen::VoiceResult);
        checkVoiceScreen(v.app, v.now, "result");
      }
}

// The buttons are drawn where they are tapped.
void test_voice_buttons() {
  VoiceUi v(4);
  v.toReview("ok", printerJson(3, "Kitchen", true) + "," + printerJson(4, "Attic", false), proposalJson("a", "Human", ""));
  std::vector<uint16_t> buf = rendered(v.app, v.now);
  for (int x = 0; x < 360; x++) {
    uint16_t p = buf[kVoiceButtonY * 360 + x];
    if (p == color::kOk && std::abs(x - 180) < 130)  // not the ring
      TEST_ASSERT_EQUAL(1, voiceButtonAt(x, kVoiceButtonY));
    if (p == color::kSeat) TEST_ASSERT_EQUAL(0, voiceButtonAt(x, kVoiceButtonY));
    if (buf[kVoicePrinterRow.y * 360 + x] == color::kSeat) TEST_ASSERT_TRUE(voicePrinterRowAt(x, kVoicePrinterRow.y));
  }
  TEST_ASSERT_EQUAL(-1, voiceButtonAt(180, kVoiceButtonY));
  TEST_ASSERT_EQUAL(-1, voiceButtonAt(120, 180));
  for (int y = 0; y < 360; y++) TEST_ASSERT_FALSE(voiceButtonAt(120, y) >= 0 && voicePrinterRowAt(120, y));
}

void test_fold_and_wrap() {
  TEST_ASSERT_EQUAL_STRING("Lim-Dul's \"AEther\"...", foldText("Lim-D\xc3\xbbl\xe2\x80\x99s \xe2\x80\x9c\xc3\x86ther\xe2\x80\x9d\xe2\x80\xa6").c_str());
  TEST_ASSERT_EQUAL_STRING("1 - 2", foldText("1 \xe2\x80\x94 2").c_str());
  // Latin Extended-A from end to end, Romanian, and accents of their own.
  TEST_ASSERT_EQUAL_STRING("AaCcDdEeGgHhIiIJijJjKkkLlLlNn'nNnOoOEoeRrSsSsTtUuWwYyYZzs",
      foldText("\u0100\u0105\u010c\u0107\u010e\u0111\u0118\u011b\u011e\u0121\u0124\u0127\u0130\u0131\u0132\u0133\u0134"
               "\u0135\u0136\u0137\u0138\u0139\u013a\u0141\u0142\u0143\u0148\u0149\u014a\u014b\u0150\u0151\u0152\u0153\u0158"
               "\u0155\u0160\u015b\u015e\u015f\u0162\u0165\u016e\u0173\u0174\u0175\u0176\u0177\u0178\u0179\u017e\u017f").c_str());
  TEST_ASSERT_EQUAL_STRING("SsTt", foldText("\u0218\u0219\u021a\u021b").c_str());
  TEST_ASSERT_EQUAL_STRING("eon", foldText("e\u0301o\u0300\u036fn\u033f\u0340").c_str());
  TEST_ASSERT_EQUAL_STRING("\u0370", foldText("\u0370").c_str());  // the first one after them stays
  TEST_ASSERT_EQUAL_STRING("a\xc4", foldText("a\xc4").c_str());
  TEST_ASSERT_EQUAL_STRING("a\xc3", foldText("a\xc3").c_str());  // cut off in the middle: left alone
  bool cut = true;
  std::vector<std::string> l = wrapText("print two human tokens", {10}, 5, &cut);
  TEST_ASSERT_FALSE(cut);
  TEST_ASSERT_EQUAL(3, (int)l.size());
  TEST_ASSERT_EQUAL_STRING("print two", l[0].c_str());
  TEST_ASSERT_EQUAL_STRING("human", l[1].c_str());
  TEST_ASSERT_EQUAL_STRING("tokens", l[2].c_str());
  l = wrapText("print two human tokens", {10}, 2, &cut);
  TEST_ASSERT_TRUE(cut);
  TEST_ASSERT_EQUAL_STRING("human to..", l[1].c_str());
  l = wrapText("abcdefghijkl", {5}, 9);
  TEST_ASSERT_EQUAL(3, (int)l.size());
  TEST_ASSERT_EQUAL_STRING("abcde", l[0].c_str());
  TEST_ASSERT_EQUAL(0, (int)wrapText("   ", {5}, 3).size());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_mic_is_clear_in_every_game);
  RUN_TEST(test_battery_beside_the_mic);
  RUN_TEST(test_whole_message_is_shown);
  RUN_TEST(test_voice_screens_fit);
  RUN_TEST(test_voice_buttons);
  RUN_TEST(test_fold_and_wrap);
  RUN_TEST(test_layout_regions_inside_circle);
  RUN_TEST(test_layout_regions_do_not_overlap_and_cover);
  RUN_TEST(test_layout_every_seat_hittable_and_labels_fit);
  RUN_TEST(test_form_rows);
  RUN_TEST(test_knob_decoder);
  RUN_TEST(test_gestures);
  RUN_TEST(test_touch_transform);
  RUN_TEST(test_canvas_basics);
  RUN_TEST(test_region_map_matches_regions);
  RUN_TEST(test_seat_colors_distinct);
  RUN_TEST(test_seat_colors_readable);
  RUN_TEST(test_seat_color_follows_position);
  RUN_TEST(test_render_game_highlights_selected);
  RUN_TEST(test_render_every_screen);
  RUN_TEST(test_offline_button_is_clear);
  RUN_TEST(test_offline_label_is_clear_of_the_seats);
  RUN_TEST(test_render_offline_screens);
  RUN_TEST(test_setup_screen_hold_hint);
  RUN_TEST(test_wifi_setup_shows_firmware_version);
  RUN_TEST(test_version_on_every_screen_but_the_counters);
  RUN_TEST(test_version_on_the_local_game_screens);
  RUN_TEST(test_local_hints_and_messages_are_apart);
  RUN_TEST(test_version_on_finished_and_long);
  RUN_TEST(test_battery_clear_on_every_screen);
  RUN_TEST(test_battery_clear_in_settings);
  RUN_TEST(test_settings_rows_are_apart);
  RUN_TEST(test_battery_clear_in_every_game);
  RUN_TEST(test_battery_clear_on_the_local_game_screens);
  RUN_TEST(test_battery_clear_in_every_local_game);
  RUN_TEST(test_battery_look);
  RUN_TEST(test_battery_label_fill_and_ground);
  RUN_TEST(test_battery_beside_a_long_version);
  return UNITY_END();
}
