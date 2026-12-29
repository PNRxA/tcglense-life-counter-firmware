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
  if (app.offlineOpen()) {
    c.fillRing(kCx, kCy, 175, 179, color::kDim);  // no server in it: nothing to warn about
    return;
  }
  uint16_t col = color::kOk;
  std::string word;
  if (app.wifi() != WifiState::Up) {
    col = color::kBad;
    word = "NO WI-FI";
  } else if (app.backingOff(nowMs)) {
    col = color::kWarn;
    word = "RETRYING";
  } else if (app.unsentChanges() > 0) {
    col = color::kWarn;
  }
  c.fillRing(kCx, kCy, 175, 179, col);
  if (!word.empty()) {
    // Over a game: where the local game's label goes, clear of the seats' totals.
    bool game = app.screen() == Screen::Game;
    int y = game ? kOfflineLabelY : 24;
    c.fillPill(kCx, y, game ? kOfflineLabelW : 96, game ? kOfflineLabelH : 18, col);
    c.drawText(kCx, y, word, 1, color::kBg);
  }
}

void toast(const App& app, uint64_t nowMs, Canvas& c, int y = 318) {
  const std::string& m = app.message(nowMs);
  if (m.empty()) return;
  int hw = halfWidthAt(y + 12, 14);
  std::string s = fitText(m, 2 * hw - 16, 1);
  c.fillPill(kCx, y, textWidth(s.size(), 1) + 20, 20, rgb565(60, 64, 80));
  c.drawText(kCx, y, s, 1, color::kText);
}

void offlineButton(Canvas& c) {
  c.fillPill(kCx, kOfflineButtonY, kOfflineButtonW, kOfflineButtonH, color::kSeatSelected);
  c.drawText(kCx, kOfflineButtonY, "Local game", 2, color::kText);
}

void wifiSetup(const App& app, Canvas& c) {
  if (app.portalClosable()) text(c, 44, "Hold: back", 1, color::kDim);
  text(c, 70, "Wi-Fi setup", 2, color::kAccent);
  text(c, 110, "Join this Wi-Fi:", 1, color::kDim);
  text(c, 135, app.portalSsid().empty() ? std::string("(starting...)") : app.portalSsid(), 2, color::kText);
  text(c, 168, "Password:", 1, color::kDim);
  text(c, 190, app.portalPassword(), 2, color::kText);
  text(c, 218, "A setup page opens. If not,", 1, color::kDim);
  text(c, 233, "browse to " + (app.portalIp().empty() ? std::string("192.168.4.1") : app.portalIp()), 1,
       color::kDim);
  if (!app.serverError().empty()) {
    text(c, 257, "Server not changed:", 1, color::kWarn);
    text(c, 272, app.serverError(), 1, color::kWarn);
  } else {
    text(c, 257, "Pick your Wi-Fi, check the", 1, color::kDim);
    text(c, 272, "TCGLense server URL, save.", 1, color::kDim);
  }
  offlineButton(c);
}

void wifiConnecting(const App& app, uint64_t nowMs, Canvas& c) {
  int dots = (int)((nowMs / 500) % 4);
  text(c, 150, "Connecting" + std::string(dots, '.'), 2, color::kText);
  text(c, 190, "to Wi-Fi", 2, color::kDim);
  text(c, 240, hostOf(app.server()), 1, color::kDim);
  text(c, 268, "Hold: Wi-Fi setup", 1, color::kDim);
  offlineButton(c);
}

void pairing(const App& app, uint64_t nowMs, Canvas& c) {
  offlineButton(c);
  if (!app.havePairing()) {
    text(c, 150, "Getting a", 2, color::kText);
    text(c, 180, "pairing code...", 2, color::kText);
    text(c, 230, hostOf(app.server()), 1, color::kDim);
    text(c, 268, "Hold: settings", 1, color::kDim);
    return;
  }
  const PairInfo& p = app.pairInfo();
  text(c, 44, "Pair this counter", 1, color::kDim);
  std::vector<uint8_t> qr;
  if (makeQr(p.verificationUrl, qr)) {
    int n = qrSize(qr);
    int module = 4;
    while (module > 1 && (n + 4) * module > 168) module--;
    int side = (n + 4) * module;
    c.drawQr(qr, kCx - side / 2, 138 - side / 2, module, color::kQrDark, color::kQrLight);
  }
  text(c, 238, p.userCode, 3, color::kText);
  uint32_t left = app.pairSecondsLeft(nowMs);
  if (left > 0) {
    char buf[40];
    snprintf(buf, sizeof(buf), "Scan, or type the code  %u:%02u", (unsigned)(left / 60), (unsigned)(left % 60));
    text(c, 260, buf, 1, color::kDim);
    text(c, 274, hostOf(app.server()) + "/life-devices/pair", 1, color::kDim);
  } else {
    text(c, 264, "Code expired - tap for a new one", 1, color::kWarn);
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
  const auto& games = app.games();
  int n = (int)games.size();
  int f = app.pickerFocus();
  auto title = [&](int i) { return i < n ? gameTitle(games[i]) : std::string(i == n ? "+ New game" : "Local game"); };
  // The focused item in the middle, its neighbours dimmed above and below.
  c.fillPill(kCx, 180, 300, 76, color::kSeatSelected);
  text(c, f < n ? 168 : 180, title(f), 2, color::kText);
  if (f < n) text(c, 196, gameSummary(games[f]), 1, color::kText);
  if (f > 0) text(c, 112, title(f - 1), 2, color::kDim);
  if (f + 1 < app.pickerItems()) text(c, 248, title(f + 1), 2, color::kDim);
  char pos[32];
  snprintf(pos, sizeof(pos), "%d / %d", f + 1, app.pickerItems());
  text(c, 290, pos, 1, color::kDim);
  if (app.starting()) text(c, 82, "Starting...", 1, color::kWarn);
  else if (!app.gamesLoaded()) text(c, 82, "Loading the list...", 1, color::kDim);
  else if (n == 0) text(c, 82, "No active games", 1, color::kDim);
}

void formRow(Canvas& c, int y, const char* label, const std::string& value, bool focus) {
  if (focus) c.fillPill(kCx, y, 280, 2 * kFormRowHalfH - 4, color::kSeatSelected);
  c.drawText(kCx - 120, y, label, 2, focus ? color::kText : color::kDim, Align::Left);
  c.drawText(kCx + 120, y, value, 2, color::kText, Align::Right);
}

void newGame(const App& app, uint64_t nowMs, Canvas& c) {
  const NewGameForm& f = app.form();
  text(c, 60, "New game", 2, color::kAccent);
  const char* labels[3] = {"Players", "Life", "Format"};
  std::string values[3] = {std::to_string(f.players), std::to_string(f.life),
                           kFormats[f.formatIndex][0] ? kFormats[f.formatIndex] : "none"};
  for (int i = 0; i < 3; i++) formRow(c, kFormRowY[i], labels[i], values[i], f.focus == i);
  bool sf = f.focus == NewGameForm::Start;
  c.fillPill(kCx, kFormRowY[3], 150, 44, app.starting() ? color::kDim : (sf ? color::kOk : rgb565(30, 90, 55)));
  c.drawText(kCx, kFormRowY[3], app.starting() ? "Starting" : "Start", 2, color::kText);
  if (app.message(nowMs).empty()) text(c, 322, "Turn: change  Tap: next", 1, color::kDim);
}

void settings(const App& app, uint64_t nowMs, Canvas& c) {
  text(c, 52, "Settings", 2, color::kAccent);
  text(c, 82, app.paired() ? "Paired as " + app.deviceName() : std::string("Not paired"), 1, color::kText);
  text(c, 98, hostOf(app.server()), 1, color::kDim);
  int n = app.settingsRows();
  int pitch = n > 3 ? 46 : 50;
  for (int i = 0; i < n; i++) {
    int y = (n > 3 ? 134 : 146) + i * pitch;
    bool focus = app.settingsFocus() == i;
    uint16_t col = focus ? color::kText : color::kDim;
    SettingsRow row = app.settingsRow(i);
    if (focus) c.fillPill(kCx, y, 260, 40, row == SettingsRow::Forget ? color::kBad : color::kSeatSelected);
    switch (row) {
      case SettingsRow::Wifi: c.drawText(kCx, y, "Wi-Fi & server", 2, col); break;
      case SettingsRow::Forget: c.drawText(kCx, y, "Forget pairing", 2, col); break;
      case SettingsRow::Back: c.drawText(kCx, y, "Back", 2, col); break;
      case SettingsRow::LedBrightness: {
        std::string v = app.ledBrightness() ? std::to_string(app.ledBrightness()) + "%" : "Off";
        if (app.editingBrightness()) {
          // Only the value stays lit: the knob now turns that.
          c.fillPill(kCx, y, 254, 34, color::kBg);
          c.fillPill(kCx + 90, y, 66, 32, color::kSeatSelected);
          col = color::kDim;
        }
        c.drawText(kCx - 118, y, "LED brightness", 2, col, Align::Left);
        c.drawText(kCx + 90, y, v, 2, focus ? color::kText : color::kDim);
        break;
      }
    }
  }
  if (app.editingBrightness() && app.message(nowMs).empty()) text(c, 308, "Turn: change  Tap: done", 1, color::kDim);
}

// `row` is where the touch handling takes it (layout.h).
void choiceRow(Canvas& c, const TapRow& row, const char* label, bool focus, uint16_t focusColor, int labelDy = 0) {
  if (focus) c.fillPill(kCx, row.y, row.w, row.h, focusColor);
  text(c, row.y + labelDy, label, 2, focus ? color::kText : color::kDim);
}

void choiceHint(Canvas& c) { text(c, 296, "Turn: choose  Tap: confirm", 1, color::kDim); }

void offlineMenu(const App& app, Canvas& c) {
  text(c, 66, "Local game", 2, color::kAccent);
  int f = app.offlineMenuFocus();
  const TapRow* rows = kOfflineMenuRows;
  choiceRow(c, rows[0], "Resume", f == 0, color::kSeatSelected, -12);
  c.drawText(kCx, rows[0].y + 14, fitText(gameSummary(app.offlineGame().game()), 270, 1), 1, f == 0 ? color::kText : color::kDim);
  choiceRow(c, rows[1], "New game", f == 1, color::kSeatSelected);
  choiceRow(c, rows[2], "Back", f == 2, color::kSeatSelected);
  choiceHint(c);
}

void offlineNew(const App& app, uint64_t nowMs, Canvas& c) {
  const OfflineForm& f = app.offlineForm();
  text(c, 66, "New local game", 2, color::kAccent);
  text(c, 90, "Kept on this counter only", 1, color::kDim);
  formRow(c, kOfflineFormRowY[0], "Players", std::to_string(f.players), f.focus == OfflineForm::Players);
  formRow(c, kOfflineFormRowY[1], "Life", std::to_string(f.life), f.focus == OfflineForm::Life);
  c.fillPill(kCx, kOfflineFormRowY[2], 150, 44, f.focus == OfflineForm::Start ? color::kOk : rgb565(30, 90, 55));
  c.drawText(kCx, kOfflineFormRowY[2], "Start", 2, color::kText);
  if (app.message(nowMs).empty()) text(c, 308, "Turn: change  Tap: next", 1, color::kDim);
}

void offlineReplace(const App& app, Canvas& c) {
  text(c, 66, "Replace game?", 2, color::kWarn);
  text(c, 98, "Only one local game is kept.", 1, color::kText);
  text(c, 114, "Starting a new one deletes this one:", 1, color::kText);
  text(c, 142, gameSummary(app.offlineGame().game()), 1, color::kWarn);
  bool rep = app.offlineReplaceFocused();
  choiceRow(c, kOfflineReplaceRows[0], "Keep saved game", !rep, color::kSeatSelected);
  choiceRow(c, kOfflineReplaceRows[1], "Delete, start new", rep, color::kBad);
  choiceHint(c);
}

void offlineGame(const OfflineGame& o, Canvas& c) {
  int lives[kMaxSeats] = {0}, delta[kMaxSeats] = {0};
  for (int i = 0; i < o.seats(); i++) {
    lives[i] = o.life(i);
    delta[i] = o.delta(i);
  }
  renderGame(o.game(), lives, delta, o.selected(), c);
  // At the rim, clear of every seat's total and name (tested in test_ui).
  c.fillPill(kCx, kOfflineLabelY, kOfflineLabelW, kOfflineLabelH, color::kDim);
  c.drawText(kCx, kOfflineLabelY, kOfflineLabel, 1, color::kBg);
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
  c.fillPill(kCx - 62, 288, 110, 36, rem ? color::kSeat : color::kSeatSelected);
  c.drawText(kCx - 62, 288, "Games", 2, color::kText);
  c.fillPill(kCx + 62, 288, 110, 36, rem ? color::kSeatSelected : color::kSeat);
  c.drawText(kCx + 62, 288, app.starting() ? "..." : "Rematch", 2, color::kText);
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
  bool counters = false;  // the life counters fill the screen: no room for anything else
  switch (app.screen()) {
    case Screen::WifiSetup: wifiSetup(app, c); break;
    case Screen::WifiConnecting: wifiConnecting(app, nowMs, c); break;
    case Screen::Pairing: pairing(app, nowMs, c); break;
    case Screen::Picker: picker(app, c); break;
    case Screen::NewGame: newGame(app, nowMs, c); break;
    case Screen::Settings: settings(app, nowMs, c); break;
    case Screen::Finished: finished(app, c); break;
    case Screen::OfflineMenu: offlineMenu(app, c); break;
    case Screen::OfflineNew: offlineNew(app, nowMs, c); break;
    case Screen::OfflineReplace: offlineReplace(app, c); break;
    case Screen::OfflineGame:
      counters = true;
      offlineGame(app.offlineGame(), c);
      break;
    case Screen::Game: {
      const GameSync* s = app.openSync();
      if (!s || !s->hasGame()) {
        text(c, 180, "Loading...", 2, color::kDim);
        break;
      }
      const DeviceGame& g = s->game();
      counters = !g.players.empty();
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
  const std::string& version = app.config().firmware;
  if (!counters && !version.empty()) text(c, 336, "v" + version, 1, color::kDim);
  statusRing(app, nowMs, c);
  // Clear of the "Local game" button and of the lower seats.
  bool top = hasOfflineButton(app.screen()) || app.screen() == Screen::Game || app.screen() == Screen::OfflineGame;
  toast(app, nowMs, c, top ? 52 : 318);
}

}  // namespace tcgd
