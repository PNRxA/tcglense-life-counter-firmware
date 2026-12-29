#include "screens.h"

#include <cmath>
#include <cstdio>

#include "url.h"

namespace tcgd {

namespace {

constexpr int kCx = kScreenW / 2;
constexpr int kCy = kScreenH / 2;

// Half the chord width of the round screen at row y (minus a margin).
int halfWidthAt(int y, int margin = 10) {
  float dy = (float)(y - kCy);
  float r = 178.0f - margin;
  float h2 = r * r - dy * dy;
  return h2 > 0 ? (int)std::sqrt(h2) : 0;
}

void text(Canvas& c, int y, const std::string& s, int scale, uint16_t col) {
  int maxW = 2 * halfWidthAt(y + (y < kCy ? -4 * scale : 4 * scale));
  c.drawText(kCx, y, fitText(s, maxW, scale), scale, col, Align::Center);
}

std::string signedStr(int v) { return (v > 0 ? "+" : "") + std::to_string(v); }

std::string hostOf(const std::string& url) {
  size_t p = url.find("://");
  std::string h = p == std::string::npos ? url : url.substr(p + 3);
  return h;
}

// The outer status ring and the top status word.
void statusRing(const App& app, uint64_t nowMs, Canvas& c) {
  uint16_t col = color::kOk;
  std::string word;
  if (app.wifi() != WifiState::Up) {
    col = color::kBad;
    word = "OFFLINE";
  } else if (app.backingOff(nowMs)) {
    col = color::kWarn;
    word = "RETRYING";
  } else if (app.unsentChanges() > 0) {
    col = color::kWarn;
  }
  c.fillRing(kCx, kCy, 175, 179, col);
  if (!word.empty()) {
    c.fillPill(kCx, 24, 96, 18, col);
    c.drawText(kCx, 24, word, 1, color::kBg);
  }
}

// A battery filled to its level with the percentage, or on external power a
// solid one with a bolt and "USB": the voltage isn't the cell's then.
void battery(const App& app, Canvas& c) {
  const BatteryStatus& b = app.battery();
  if (b.source == PowerSource::Unknown) return;
  bool usb = b.source == PowerSource::External;
  std::string label = usb ? std::string("USB") : std::to_string(b.percent) + "%";
  constexpr int kBodyW = 20, kBodyH = 10, kNub = 2, kGap = 4;
  int w = kBodyW + kNub + kGap + textWidth(label.size(), 1);
  // A spot nothing else uses: the bottom, under the toast. In a game the centre
  // disc, above the seat's name; with 1-2 seats there is none, so it goes under
  // the name / on the line between the halves, on a dark pill of its own.
  int y = 343;
  uint16_t ground = color::kBg;
  const GameSync* s = app.screen() == Screen::Game ? app.openSync() : nullptr;
  if (s && s->hasGame()) {
    size_t n = s->game().players.size();
    y = n >= 3 ? 131 : n == 2 ? kCy : 290;
    ground = color::kCenter;
    if (n <= 2) c.fillPill(kCx, y, w + 16, 18, ground);
  }
  int x = kCx - w / 2, top = y - kBodyH / 2;
  uint16_t line = color::kSeatName, fill = color::kOk;
  if (usb) line = fill = color::kAccent;
  else if (b.percent <= kBatteryCritical) line = fill = color::kBad;
  else if (b.percent <= kBatteryLow) line = fill = color::kWarn;
  c.fillRect(x, top, kBodyW, kBodyH, line);
  c.fillRect(x + kBodyW, y - 2, kNub, 4, line);
  if (usb) {
    static const uint8_t kBolt[8] = {0x04, 0x0C, 0x18, 0x3E, 0x1F, 0x06, 0x0C, 0x08};  // 6 wide
    for (int r = 0; r < 8; r++)
      for (int i = 0; i < 6; i++)
        if (kBolt[r] >> (5 - i) & 1) c.setPixel(x + 7 + i, top + 1 + r, ground);
  } else {
    c.fillRect(x + 1, top + 1, kBodyW - 2, kBodyH - 2, ground);
    constexpr int kFull = kBodyW - 4;
    c.fillRect(x + 2, top + 2, (b.percent * kFull + 99) / 100, kBodyH - 4, fill);
  }
  c.drawText(x + kBodyW + kNub + kGap, y, label, 1, line, Align::Left);
}

void toast(const App& app, uint64_t nowMs, Canvas& c, int y = 318) {
  const std::string& m = app.message(nowMs);
  if (m.empty()) return;
  int hw = halfWidthAt(y + 12, 14);
  std::string s = fitText(m, 2 * hw - 16, 1);
  c.fillPill(kCx, y, textWidth(s.size(), 1) + 20, 20, rgb565(60, 64, 80));
  c.drawText(kCx, y, s, 1, color::kText);
}

void wifiSetup(const App& app, Canvas& c) {
  if (app.portalClosable()) text(c, 44, "Hold: back", 1, color::kDim);
  text(c, 70, "Wi-Fi setup", 2, color::kAccent);
  if (!app.config().firmware.empty()) text(c, 89, "v" + app.config().firmware, 1, color::kDim);
  text(c, 110, "Join this Wi-Fi:", 1, color::kDim);
  text(c, 135, app.portalSsid().empty() ? std::string("(starting...)") : app.portalSsid(), 2, color::kText);
  text(c, 168, "Password:", 1, color::kDim);
  text(c, 193, app.portalPassword(), 2, color::kText);
  text(c, 232, "A setup page opens. If not,", 1, color::kDim);
  text(c, 248, "browse to " + (app.portalIp().empty() ? std::string("192.168.4.1") : app.portalIp()), 1,
       color::kDim);
  if (!app.serverError().empty()) {
    text(c, 272, "Server not changed:", 1, color::kWarn);
    text(c, 288, app.serverError(), 1, color::kWarn);
  } else {
    text(c, 272, "Pick your Wi-Fi, check the", 1, color::kDim);
    text(c, 288, "TCGLense server URL, save.", 1, color::kDim);
  }
}

void wifiConnecting(const App& app, uint64_t nowMs, Canvas& c) {
  int dots = (int)((nowMs / 500) % 4);
  text(c, 150, "Connecting" + std::string(dots, '.'), 2, color::kText);
  text(c, 190, "to Wi-Fi", 2, color::kDim);
  text(c, 240, hostOf(app.server()), 1, color::kDim);
  text(c, 300, "Hold: Wi-Fi setup", 1, color::kDim);
}

void pairing(const App& app, uint64_t nowMs, Canvas& c) {
  if (!app.havePairing()) {
    text(c, 150, "Getting a", 2, color::kText);
    text(c, 180, "pairing code...", 2, color::kText);
    text(c, 230, hostOf(app.server()), 1, color::kDim);
    text(c, 300, "Hold: settings", 1, color::kDim);
    return;
  }
  const PairInfo& p = app.pairInfo();
  text(c, 44, "Pair this counter", 1, color::kDim);
  std::vector<uint8_t> qr;
  if (makeQr(p.verificationUrl, qr)) {
    int n = qrSize(qr);
    int module = (n + 4) * 4 <= 176 ? 4 : 3;
    int side = (n + 4) * module;
    c.drawQr(qr, kCx - side / 2, 152 - side / 2, module, color::kQrDark, color::kQrLight);
  }
  text(c, 262, p.userCode, 3, color::kText);
  uint32_t left = app.pairSecondsLeft(nowMs);
  if (left > 0) {
    char buf[40];
    snprintf(buf, sizeof(buf), "Scan, or type the code  %u:%02u", (unsigned)(left / 60), (unsigned)(left % 60));
    text(c, 292, buf, 1, color::kDim);
    text(c, 308, hostOf(app.server()) + "/life-devices/pair", 1, color::kDim);
  } else {
    text(c, 296, "Code expired - tap for a new one", 1, color::kWarn);
  }
}

std::string gameTitle(const DeviceGame& g) {
  if (!g.name.empty()) return g.name;
  return "Game #" + std::to_string(g.id);
}

std::string gameSummary(const DeviceGame& g) {
  std::string s = std::to_string(g.players.size()) + (g.players.size() == 1 ? " seat: " : " seats: ");
  for (size_t i = 0; i < g.players.size(); i++) s += (i ? "/" : "") + std::to_string(g.players[i].life);
  return s;
}

void picker(const App& app, Canvas& c) {
  text(c, 52, "Games", 2, color::kAccent);
  if (!app.gamesLoaded()) {
    text(c, 180, "Loading...", 2, color::kDim);
    return;
  }
  const auto& games = app.games();
  int n = (int)games.size();
  int f = app.pickerFocus();
  auto title = [&](int i) { return i < n ? gameTitle(games[i]) : std::string("+ New game"); };
  // The focused item in the middle, its neighbours dimmed above and below.
  c.fillPill(kCx, 180, 300, 76, color::kSeatSelected);
  text(c, f < n ? 168 : 180, title(f), 2, color::kText);
  if (f < n) text(c, 196, gameSummary(games[f]), 1, color::kText);
  if (f > 0) text(c, 112, title(f - 1), 2, color::kDim);
  if (f + 1 <= n) text(c, 248, title(f + 1), 2, color::kDim);
  char pos[32];
  snprintf(pos, sizeof(pos), "%d / %d", f + 1, n + 1);
  text(c, 290, pos, 1, color::kDim);
  if (n == 0) text(c, 82, "No active games", 1, color::kDim);
  if (app.starting()) text(c, 82, "Starting...", 1, color::kWarn);
}

void newGame(const App& app, Canvas& c) {
  const NewGameForm& f = app.form();
  text(c, 60, "New game", 2, color::kAccent);
  const char* labels[3] = {"Players", "Life", "Format"};
  std::string values[3] = {std::to_string(f.players), std::to_string(f.life),
                           kFormats[f.formatIndex][0] ? kFormats[f.formatIndex] : "none"};
  for (int i = 0; i < 3; i++) {
    int y = kFormRowY[i];
    bool focus = f.focus == i;
    if (focus) c.fillPill(kCx, y, 280, 2 * kFormRowHalfH - 4, color::kSeatSelected);
    c.drawText(kCx - 120, y, labels[i], 2, focus ? color::kText : color::kDim, Align::Left);
    c.drawText(kCx + 120, y, values[i], 2, color::kText, Align::Right);
  }
  bool sf = f.focus == NewGameForm::Start;
  c.fillPill(kCx, kFormRowY[3], 150, 44, app.starting() ? color::kDim : (sf ? color::kOk : rgb565(30, 90, 55)));
  c.drawText(kCx, kFormRowY[3], app.starting() ? "Starting" : "Start", 2, color::kText);
  text(c, 330, "Turn: change  Tap: next / start", 1, color::kDim);
}

void settings(const App& app, Canvas& c) {
  text(c, 60, "Settings", 2, color::kAccent);
  text(c, 92, app.paired() ? "Paired as " + app.deviceName() : std::string("Not paired"), 1, color::kText);
  text(c, 108, hostOf(app.server()), 1, color::kDim);
  text(c, 124, "Firmware " + app.config().firmware, 1, color::kDim);
  const char* items[App::kSettingsItems] = {"Wi-Fi & server", "Forget pairing", "Back"};
  for (int i = 0; i < App::kSettingsItems; i++) {
    int y = 170 + i * 50;
    bool focus = app.settingsFocus() == i;
    if (focus) c.fillPill(kCx, y, 260, 40, i == 1 ? color::kBad : color::kSeatSelected);
    c.drawText(kCx, y, items[i], 2, focus ? color::kText : color::kDim);
  }
}

uint16_t resultColor(SeatResult r) {
  switch (r) {
    case SeatResult::Win: return color::kWin;
    case SeatResult::Loss: return color::kLoss;
    case SeatResult::Draw: return color::kWarn;
    default: return color::kDim;
  }
}

const char* resultWord(SeatResult r) {
  switch (r) {
    case SeatResult::Win: return "WIN";
    case SeatResult::Loss: return "LOSS";
    case SeatResult::Draw: return "DRAW";
    default: return "";
  }
}

void finished(const App& app, Canvas& c) {
  const GameSync* s = app.openSync();
  text(c, 50, "Game over", 2, color::kAccent);
  if (!s || !s->hasGame()) return;
  const DeviceGame& g = s->game();
  int n = (int)g.players.size();
  int scale = n <= 6 ? 2 : 1;
  int rowH = scale == 2 ? 26 : 16;
  int top = 180 - (n * rowH) / 2 - 10;
  for (int i = 0; i < n; i++) {
    const DevicePlayer& p = g.players[i];
    int y = top + i * rowH + rowH / 2;
    int hw = halfWidthAt(y, 24);
    c.drawText(kCx - hw, y, fitText(p.name, hw, scale), scale, seatColors(p.position).text, Align::Left);
    c.drawText(kCx + hw / 3, y, std::to_string(p.life), scale, color::kText, Align::Right);
    c.drawText(kCx + hw, y, resultWord(p.result), scale, resultColor(p.result), Align::Right);
  }
  bool rem = app.finishedFocusRematch();
  c.fillPill(kCx - 62, 300, 110, 36, rem ? color::kSeat : color::kSeatSelected);
  c.drawText(kCx - 62, 300, "Games", 2, color::kText);
  c.fillPill(kCx + 62, 300, 110, 36, rem ? color::kSeatSelected : color::kSeat);
  c.drawText(kCx + 62, 300, app.starting() ? "..." : "Rematch", 2, color::kText);
}

}  // namespace

void renderGame(const DeviceGame& g, const int* lives, const int* pending, int selected, Canvas& c) {
  int n = (int)g.players.size();
  if (n == 0) {
    c.drawText(kCx, kCy, "No seats", 2, color::kDim);
    return;
  }
  Layout l = layoutFor(n);
  // The region map is cached per seat count (one game is shown at a time).
  static RegionMap map;
  if (!map.builtFor(n) || c.width() != kScreenW || c.height() != kScreenH) map.build(l, c.width(), c.height(), kRegionGap);
  uint16_t colors[kMaxSeats];
  for (int i = 0; i < n; i++) {
    const SeatColors& sc = seatColors(g.players[i].position);
    colors[i] = i == selected ? sc.selected : sc.dim;
  }
  // With one seat there is nothing to tell the selection from.
  map.paint(c, colors, n > 1 ? selected : -1, color::kSeatOutline);
  for (int i = 0; i < n; i++) {
    const SeatRegion& r = l.regions[i];
    bool sel = i == selected;
    std::string life = std::to_string(lives[i]);
    int scale = fitScale(l, r, life.size(), r.lifeScale);
    if (scale >= 4 && scale % 2) scale--;  // even scales get the smoothed font
    if (scale < 1) scale = 1;
    c.drawText((int)r.labelX, (int)r.labelY, life, scale, color::kText);
    if (r.nameScale > 0) {
      int maxW = n <= 2 ? 220 : (int)(2 * (r.rOut - r.rIn) * 0.55f);
      c.drawText((int)r.labelX, (int)r.nameY, fitText(g.players[i].name, maxW, r.nameScale), r.nameScale,
                 sel ? color::kText : color::kSeatName);
    }
    if (pending[i] != 0 && l.centerR == 0) {
      // 1-2 seats: the running delta sits above the total.
      int y = (int)(r.labelY - digitHeight(scale) / 2.0f - 14);
      std::string d = signedStr(pending[i]);
      c.fillPill((int)r.labelX, y, textWidth(d.size(), 2) + 20, 22, color::kCenter);  // amber needs a dark ground
      c.drawText((int)r.labelX, y, d, 2, color::kWarn);
    }
  }
  if (l.centerR > 0) {
    c.fillCircle(l.cx, l.cy, l.centerR - kRegionGap, color::kCenter);
    if (selected >= 0 && selected < n) {
      c.drawText(kCx, kCy - 34, fitText(g.players[selected].name, (int)(1.6f * l.centerR), 1), 1,
                 seatColors(g.players[selected].position).text);
      std::string life = std::to_string(lives[selected]);
      int scale = life.size() <= 2 ? 6 : (life.size() == 3 ? 4 : 3);
      c.drawText(kCx, kCy + 4, life, scale, color::kText);
      if (pending[selected] != 0) c.drawText(kCx, kCy + 40, signedStr(pending[selected]), 2, color::kWarn);
    }
  }
}

void renderApp(const App& app, uint64_t nowMs, Canvas& c) {
  c.fill(color::kBg);
  switch (app.screen()) {
    case Screen::WifiSetup: wifiSetup(app, c); break;
    case Screen::WifiConnecting: wifiConnecting(app, nowMs, c); break;
    case Screen::Pairing: pairing(app, nowMs, c); break;
    case Screen::Picker: picker(app, c); break;
    case Screen::NewGame: newGame(app, c); break;
    case Screen::Settings: settings(app, c); break;
    case Screen::Finished: finished(app, c); break;
    case Screen::Game: {
      const GameSync* s = app.openSync();
      if (!s || !s->hasGame()) {
        text(c, 180, "Loading...", 2, color::kDim);
        break;
      }
      const DeviceGame& g = s->game();
      int lives[kMaxSeats] = {0}, pend[kMaxSeats] = {0};
      for (size_t i = 0; i < g.players.size() && i < (size_t)kMaxSeats; i++) {
        lives[i] = s->displayLife(i);
        pend[i] = s->pending(g.players[i].id);
      }
      renderGame(g, lives, pend, app.selectedSeatIndex(), c);
      if (app.unsentChanges() > 0 && app.wifi() != WifiState::Up) {
        c.fillPill(kCx, 340, 110, 16, color::kWarn);
        c.drawText(kCx, 340, std::to_string(app.unsentChanges()) + " unsent", 1, color::kBg);
      }
      break;
    }
  }
  battery(app, c);
  statusRing(app, nowMs, c);
  toast(app, nowMs, c, app.screen() == Screen::Game ? 52 : 318);
}

}  // namespace tcgd
