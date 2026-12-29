// Host tests: seat layout + hit-testing for 1..12 seats, knob decoding,
// touch gestures, the canvas and the screen renderer.
#include <unity.h>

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
  renderApp(app, 6000, c);  // offline badge + unsent count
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
    for (int y = 85; y <= 93; y++)
      for (int x = 130; x <= 230; x++)
        if (buf[(size_t)y * 360 + x] == color::kDim) n++;
    return n;
  };
  TEST_ASSERT_EQUAL_INT(0, bandInked(empty));
  TEST_ASSERT_TRUE(bandInked(a) > 20);
  TEST_ASSERT_TRUE(bandInked(e) > 20);
  TEST_ASSERT_TRUE(a != b);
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

// The indicator, with 2 px around it, must lie inside the status ring and cover
// nothing but the plain background of the screen `app` is showing.
static void checkBatteryIsClear(App& app, uint64_t now, const std::string& what) {
  app.setBattery(BatteryStatus());
  std::vector<uint16_t> plain = rendered(app, now);
  std::vector<uint16_t> grounds = {color::kBg};
  const GameSync* s = app.openSync();
  bool game = app.screen() == Screen::Game && s && s->hasGame();
  size_t seats = game ? s->game().players.size() : 0;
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
  TEST_ASSERT_TRUE_MESSAGE(rendered(app, now) == plain, what.c_str());  // unknown draws nothing
}

namespace {
struct UiRig {
  FakeStorage st;
  FakeRng rng;
  App app;
  uint64_t now = 1000;
  UiRig() : app(config(), st, rng) {
    StoredSettings s;
    s.server = "https://t.example";
    app.begin(s, now);
  }
  static AppConfig config() {
    AppConfig c;
    c.firmware = "0.2.1";
    return c;
  }
  void answer(const std::string& body) {
    HttpRequest q;
    uint32_t t;
    TEST_ASSERT_TRUE(app.nextRequest(Channel::Main, now, q, t));
    app.onResponse(Channel::Main, resp(200, body), now);
  }
  void gesture(GestureType type) {
    Gesture g;
    g.type = type;
    g.x = g.y = 180;
    app.onGesture(g, now);
  }
  void pair() {
    app.setWifi(WifiState::Up, now);
    answer(pairJson());
    now += 5000;
    answer(approvedJson());
  }
  // As it is, offline, and each with a message up.
  void check(const std::string& what) {
    WifiState wifi = app.wifi();
    now += 60000;  // the last message is gone
    checkBatteryIsClear(app, now, what);
    app.serverRejected("bad URL", now);
    checkBatteryIsClear(app, now, what + " + toast");
    if (wifi != WifiState::Up) return;
    app.setWifi(WifiState::Connecting, now);
    checkBatteryIsClear(app, now, what + " + offline + toast");
    now += 60000;
    checkBatteryIsClear(app, now, what + " + offline");
    app.setWifi(WifiState::Up, now);
  }
};
}  // namespace

void test_battery_clear_on_every_screen() {
  UiRig r;
  r.check("connecting");
  r.app.setPortalInfo("TCGLense-Life-ABCD", "abcdefghjk", "192.168.4.1");
  r.app.setWifi(WifiState::Portal, r.now);
  r.app.setPortalClosable(true);
  r.check("setup");
  r.app.setWifi(WifiState::Up, r.now);
  r.check("pairing, no code");
  r.answer(pairJson());
  checkBatteryIsClear(r.app, r.now, "pairing");
  checkBatteryIsClear(r.app, r.now + 700000, "pairing, expired");
  r.now += 5000;
  r.answer(approvedJson());
  r.check("picker, loading");
  r.answer("{\"games\":[" + gameJson(42, "v", std::vector<int>(12, 40)) + "," + gameJson(43, "v", {40}) + "]}");
  r.app.onKnob(1, r.now);
  r.check("picker");
  r.app.onKnob(1, r.now);
  r.gesture(GestureType::Tap);
  TEST_ASSERT_TRUE(r.app.screen() == Screen::NewGame);
  r.check("new game");
  r.gesture(GestureType::LongPress);
  r.gesture(GestureType::LongPress);
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Settings);
  for (int i = 0; i < App::kSettingsItems; i++, r.app.onKnob(1, r.now)) r.check("settings");
}

void test_battery_clear_in_every_game() {
  for (int n = 1; n <= 12; n++)
    for (int life : {7, -120, 9999}) {
      std::string what = std::to_string(n) + " seats at " + std::to_string(life);
      UiRig r;
      r.pair();
      std::vector<int> lives(n, life);
      r.answer("{\"games\":[" + gameJson(42, "v", lives) + "]}");
      r.gesture(GestureType::Tap);
      TEST_ASSERT_TRUE(r.app.screen() == Screen::Game);
      r.check(what);
      for (int seat = 0; seat < std::min(n, 2); seat++) {  // with two, both halves
        Gesture g;
        g.type = GestureType::Tap;
        g.x = (int)r.app.layout().regions[seat].labelX;
        g.y = (int)r.app.layout().regions[seat].labelY;
        r.app.onGesture(g, r.now);
        TEST_ASSERT_EQUAL(seat, r.app.selectedSeatIndex());
        r.app.onKnob(-13, r.now);
        r.check(what + ", changes unsent");
      }
      std::string over = gameJson(42, "v2", lives, "finished", std::vector<std::string>(n, "loss"));
      HttpRequest q;
      uint32_t t;
      TEST_ASSERT_TRUE(r.app.nextRequest(Channel::Poll, r.now, q, t));
      r.app.onResponse(Channel::Poll, resp(200, "{\"changed\":true,\"game\":" + over + "}"), r.now);
      TEST_ASSERT_TRUE(r.app.screen() == Screen::Finished);
      r.check(what + ", finished");
    }
}

void test_battery_look() {
  UiRig r;
  auto count = [&](const BatteryStatus& b, uint16_t col) {
    r.app.setBattery(b);
    std::vector<uint16_t> buf = rendered(r.app, r.now);
    int n = 0;
    for (int y = 336; y <= 348; y++) n += (int)std::count(&buf[y * 360 + 140], &buf[y * 360 + 220], col);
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

// The indicator centred on row `cy`: its label pixel for pixel, how far it is
// filled (px; -1 = the USB bolt), and nothing but `ground` for 2 px around it.
static void checkBatteryDrawn(App& app, uint64_t now, int cy, uint16_t ground, const BatteryStatus& b,
                              const std::string& label, uint16_t col, int fill) {
  app.setBattery(b);
  std::vector<uint16_t> buf = rendered(app, now), ref(360 * 360, ground);
  int w = 26 + textWidth(label.size(), 1), x0 = 180 - w / 2;  // body 20, nub 2, gap 4
  Canvas(360, 360, ref.data()).drawText(x0 + 26, cy, label, 1, col, Align::Left);
  std::string what = label + " at y=" + std::to_string(cy);
  int filled = 0, bolt = 0;
  for (int y = cy - 7; y < cy + 7; y++)
    for (int x = x0 - 2; x < x0 + w + 2; x++) {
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
  auto look = [](App& app, uint64_t now, int cy, uint16_t ground) {
    checkBatteryDrawn(app, now, cy, ground, onBattery(0), "0%", color::kBad, 0);
    checkBatteryDrawn(app, now, cy, ground, onBattery(50), "50%", color::kSeatName, 8);
    checkBatteryDrawn(app, now, cy, ground, onBattery(75), "75%", color::kSeatName, 12);
    checkBatteryDrawn(app, now, cy, ground, onBattery(100), "100%", color::kSeatName, 16);
    checkBatteryDrawn(app, now, cy, ground, onUsb(), "USB", color::kAccent, -1);
  };
  UiRig other;
  look(other.app, other.now, 343, color::kBg);
  const int kGameY[3] = {290, 180, 131};  // 1 and 2 seats: a pill of its own; 3: the centre disc
  for (int n = 1; n <= 3; n++) {
    UiRig r;
    r.pair();
    r.answer("{\"games\":[" + gameJson(42, "v", std::vector<int>(n, 40)) + "]}");
    r.gesture(GestureType::Tap);
    TEST_ASSERT_TRUE(r.app.screen() == Screen::Game);
    look(r.app, r.now, kGameY[n - 1], color::kCenter);
  }
}

int main(int, char**) {
  UNITY_BEGIN();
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
  RUN_TEST(test_wifi_setup_shows_firmware_version);
  RUN_TEST(test_battery_clear_on_every_screen);
  RUN_TEST(test_battery_clear_in_every_game);
  RUN_TEST(test_battery_look);
  RUN_TEST(test_battery_label_fill_and_ground);
  return UNITY_END();
}
