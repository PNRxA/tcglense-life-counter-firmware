// lifesim - the life-counter firmware's core (lib/tcgd_core) on the host.
//
// The very App state machine, sync engine, layout and renderer the device
// runs, driven by a script instead of a touch panel and a knob, talking to a
// real (or mock) TCGLense server over plain-HTTP connections - one for the long
// poll, one for voice prints, one for everything else - exactly like the firmware.
//
//   lifesim --server http://127.0.0.1:18080 --script "wait APPROVED; select new; ..."
//   lifesim --server ... --stdin            (one command per line; "DONE <cmd>" after each)
//   lifesim --layouts docs/layouts [--ascii] (render the 1..12-seat game screens)
//
// Every App event is printed as one stable line (PAIR, APPROVED, GAMES, GAME,
// WRITE, DROPPED, FINISHED, GAME_GONE, UNAUTHORIZED, ...). Commands: run
// `lifesim --help`.
#include <ArduinoJson.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "app.h"
#include "battery.h"
#include "canvas.h"
#include "layout.h"
#include "png.h"
#include "posix_transport.h"
#include "screens.h"
#include "url.h"
#include "voice_audio.h"

using namespace tcgd;

namespace {

const char* kUsage = R"(lifesim - the TCGLense life-counter firmware core on the host

  lifesim --server URL [--state-file F] [--script "cmd; cmd; ..." | --script-file F | --stdin]
  lifesim --layouts DIR [--ascii]

Options:
  --server URL        http:// base URL of a TCGLense API (or tools/mock_server.py)
  --state-file F      where the token, the screen and LED settings and the
                      offline game are kept (default .lifesim.json, mode 0600)
  --wifi STATE        Wi-Fi at the start: up (default), down (connecting to a saved
                      one) or portal (first-time setup, never online)
  --no-mic            a board without a microphone: no voice prints
  --script S          commands separated by ';' or newlines
  --script-file F     commands from a file
  --stdin             commands from stdin, one per line; prints "DONE <cmd>" after each
  --keep-going        don't stop at the first failed command
  --quiet             don't echo commands to stderr
  --layouts DIR       write seats-01.png .. seats-12.png (the game screen) and exit
  --ascii             with --layouts: also print each layout as ASCII art

Commands:
  wait PREFIX [SECS]      wait (default 60 s) for an event line starting with PREFIX
                          (searches from just after the previous wait's match)
  sleep MS                let time pass
  wifi up|down|portal     simulate Wi-Fi coming and going, or the setup hotspot open
  battery MV|off          the battery rail reads MV millivolts (>= 4300: external power;
                          implausible, e.g. 0, or off: unknown, nothing is drawn)
  lose-response N        (test hook) the next N life writes reach the server but
                          their answers are dropped, as if the connection died
  poll off|on             (test hook) hold back the long-poll channel, e.g. to make a
                          write - not the poll - be the first to meet a finished game
  mic tone|silence|dead|broken|FILE [SPEED]
                          what the pretend microphone hears from now on: a wavering tone
                          (the default), nothing, no data at all, a driver error, or a
                          16 kHz mono 16-bit WAV / raw PCM file, repeated. SPEED: N times
                          faster than real time (default 1)
  lose-print N            (test hook) like lose-response, for voice prints
  voice [MS]              tap the microphone, let it listen for MS (default 1000), tap again
  voice-stop              tap while it listens
  voice-button left|right tap a button of the voice screens (Cancel / Next or Print,
                          Try again / Close), once it accepts taps
  voice-printer           tap the printer's row in the review
  voice-message           tap the assistant's message there: all of it, and back
  tap X Y | long | back | swipe-left|right|up|down
  knob N                  N detents (negative = the other way), 40 ms apart
  seat I                  tap seat I (0-based) on the game screen (also an offline game)
  turn I N                select seat I, then turn N detents
  select ID|new           on the game list: focus game ID (or "New game") and tap
  new-game P L [FORMAT]   from the game list: New game, P players, L life, start
  rematch                 on a finished game: choose Rematch and tap
  offline                 open the offline game's screens: the button, or the list's item
  offline-new P L         new offline game: P players, L life, start. With one saved it
                          stops at the warning (screen offline-replace)
  offline-replace         on the warning: delete the saved game and start the new one
  offline-keep            on the warning: keep the saved game (back to the form)
  offline-resume          resume the saved offline game
  expect-screen NAME      fail unless the screen is NAME (pairing, picker, game, finished, ...)
  expect-life I V         fail unless seat I shows V (server total + pending; or the offline game's total)
  expect-unsent N         fail unless N seats have changes buffered
  state                   print STATE screen=... game=... lives=... pending=...
  render FILE.png         write the current screen
  ascii                   print the current screen as ASCII art
  forget                  delete the state file (the next run pairs again)
  quit                    exit 0
"offline" here and in the event lines is what the screen calls a local game.
Exit codes: 0 ok, 2 a wait timed out, 3 an expectation failed, 4 bad usage.
)";

uint64_t g_t0 = 0;
uint64_t monoMs() {
  return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}
uint64_t nowMs() { return monoMs() - g_t0 + 1000; }

void sleepMs(uint64_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

struct RandomRng : Rng {
  std::random_device rd;
  uint32_t next32() override { return rd(); }
};

class FileStorage : public Storage {
 public:
  explicit FileStorage(std::string path) : path_(std::move(path)) {}
  void load(StoredSettings& s) {
    JsonDocument doc = read();
    s.token = doc["token"] | "";
    s.tokenServer = doc["token_server"] | "";
    s.deviceId = doc["device_id"] | 0LL;
    s.deviceName = doc["name"] | "";
    s.offlineGame = doc["offline_game"] | "";
    s.ledBrightness = doc["led_brightness"] | s.ledBrightness;
    s.screenBrightness = doc["screen_brightness"] | s.screenBrightness;
    s.dimAfter = doc["dim_after"] | s.dimAfter;
    s.screenOff = doc["screen_off"] | s.screenOff;
  }
  void saveCredential(const std::string& token, const std::string& server, long long id,
                      const std::string& name) override {
    JsonDocument doc = read();
    doc["token"] = token;
    doc["token_server"] = server;
    doc["device_id"] = id;
    doc["name"] = name;
    write(doc);
  }
  void clearCredential() override {
    JsonDocument doc = read();
    for (const char* k : {"token", "token_server", "device_id", "name"}) doc.remove(k);
    if (doc.size() == 0) unlink(path_.c_str());
    else write(doc);
  }
  void saveLedBrightness(int percent) override {
    JsonDocument doc = read();
    doc["led_brightness"] = percent;
    write(doc);
  }
  void saveScreenBrightness(int percent) override {
    JsonDocument doc = read();
    doc["screen_brightness"] = percent;
    write(doc);
  }
  void saveDimAfter(int seconds) override {
    JsonDocument doc = read();
    doc["dim_after"] = seconds;
    write(doc);
  }
  void saveScreenOff(int seconds) override {
    JsonDocument doc = read();
    doc["screen_off"] = seconds;
    write(doc);
  }
  bool saveOfflineGame(const std::string& encoded) override {
    JsonDocument doc = read();
    doc["offline_game"] = encoded;
    return write(doc);
  }
  void forget() { unlink(path_.c_str()); }

 private:
  JsonDocument read() const {
    JsonDocument doc;
    std::ifstream f(path_);
    std::stringstream ss;
    ss << f.rdbuf();
    if (deserializeJson(doc, ss.str())) doc.clear();
    return doc;
  }
  bool write(const JsonDocument& doc) const {
    std::string out;
    serializeJson(doc, out);
    std::string tmp = path_ + ".tmp";
    {
      std::ofstream f(tmp, std::ios::trunc);
      f << out << "\n";
      if (!f.flush()) return false;
    }
    chmod(tmp.c_str(), 0600);
    return rename(tmp.c_str(), path_.c_str()) == 0;
  }

  std::string path_;
};

std::string trim(const std::string& s) {
  size_t b = s.find_first_not_of(" \t\r\n"), e = s.find_last_not_of(" \t\r\n");
  return b == std::string::npos ? "" : s.substr(b, e - b + 1);
}

std::vector<std::string> words(const std::string& s) {
  std::istringstream is(s);
  std::vector<std::string> w;
  std::string x;
  while (is >> x) w.push_back(x);
  return w;
}

void printAscii(const Canvas& c) {
  // 72 x 36 cells of 5 x 10 px.
  for (int row = 0; row < 36; row++) {
    std::string line;
    for (int col = 0; col < 72; col++) {
      int textPx = 0, selPx = 0, seatPx = 0, otherPx = 0;
      for (int y = row * 10; y < row * 10 + 10; y += 2)
        for (int x = col * 5; x < col * 5 + 5; x++) {
          uint16_t p = c.at(x, y);
          if (p == color::kText) textPx++;
          else if (p == color::kSeatSelected) selPx++;
          else if (p == color::kSeat || p == color::kCenter) seatPx++;
          else if (p != color::kBg) otherPx++;
        }
      char ch = ' ';
      if (textPx >= 3) ch = '@';
      else if (otherPx >= 8) ch = '*';
      else if (selPx >= 8) ch = '#';
      else if (seatPx >= 8) ch = '.';
      line.push_back(ch);
    }
    while (!line.empty() && line.back() == ' ') line.pop_back();
    printf("%s\n", line.c_str());
  }
}

int renderLayouts(const std::string& dir, bool ascii) {
  std::vector<uint16_t> buf(kScreenW * kScreenH);
  Canvas c(kScreenW, kScreenH, buf.data());
  const int sample[12] = {40, 37, 21, 40, 8, 112, -3, 40, 19, 40, 1, 33};
  for (int n = 1; n <= 12; n++) {
    DeviceGame g;
    g.id = 1;
    g.version = "sample";
    g.status = GameStatus::Active;
    std::vector<int> lives, pend;
    for (int i = 0; i < n; i++) {
      DevicePlayer p;
      p.id = 100 + i;
      p.position = i;
      p.name = i == 0 ? "Alex" : i == 1 ? "Sam" : "Player " + std::to_string(i + 1);
      p.life = sample[i];
      g.players.push_back(p);
      lives.push_back(sample[i] + (i == 0 ? -2 : 0));
      pend.push_back(i == 0 ? -2 : 0);
    }
    c.fill(color::kBg);
    renderGame(g, lives.data(), pend.data(), 0, c);
    c.fillRing(180, 180, 175, 179, color::kOk);
    char name[64];
    snprintf(name, sizeof(name), "%s/seats-%02d.png", dir.c_str(), n);
    if (!writePng(name, buf.data(), kScreenW, kScreenH)) {
      fprintf(stderr, "can't write %s\n", name);
      return 1;
    }
    printf("LAYOUT seats=%d file=%s\n", n, name);
    if (ascii) printAscii(c);
  }
  return 0;
}

bool parseWifi(const std::string& s, WifiState& out) {
  if (s != "up" && s != "down" && s != "portal") return false;
  out = s == "up" ? WifiState::Up : s == "down" ? WifiState::Connecting : WifiState::Portal;
  return true;
}

class Sim {
 public:
  Sim(const std::string& server, const std::string& stateFile, bool quiet, WifiState wifi, bool mic)
      : storage_(stateFile), quiet_(quiet) {
    AppConfig cfg;
    cfg.model = "lifesim";
    cfg.firmware = TCGD_FIRMWARE_VERSION;
    cfg.ledRing = true;
    cfg.mic = mic;
    app_.reset(new App(cfg, storage_, rng_, [this](const std::string& s) { onLog(s); }));
    StoredSettings st;
    storage_.load(st);
    BaseUrl b = normalizeBaseUrl(server);
    st.server = b.ok ? b.url : server;
    server_ = st.server;
    app_->begin(st, nowMs());
    app_->setPortalInfo("TCGLense-Life-SIM0", "simulated1", "192.168.4.1");
    app_->setWifi(wifi, nowMs());
    setMic("tone", 1);
  }

  bool start(std::string& err) {
    for (int i = 0; i < kChannels; i++)
      if (!transport_[i].configure(server_, err)) return false;
    threads_.emplace_back([this] { micLoop(); });
    for (int i = 0; i < kChannels; i++) threads_.emplace_back([this, i] { netLoop((Channel)i); });
    threads_.emplace_back([this] { tickLoop(); });
    return true;
  }

  // Returns an exit code (0 = keep going).
  int run(const std::string& line) {
    std::vector<std::string> w = words(line);
    if (w.empty() || w[0][0] == '#') return 0;
    if (!quiet_) fprintf(stderr, "> %s\n", line.c_str());
    const std::string& c = w[0];
    auto arg = [&](size_t i) -> std::string { return i < w.size() ? w[i] : std::string(); };
    auto num = [&](size_t i) -> long long { return atoll(arg(i).c_str()); };
    if (c == "wait") {
      if (w.size() < 2) return usage(line);
      return waitFor(arg(1), w.size() > 2 ? (int)num(2) : 60) ? 0 : fail(2, "timed out waiting for " + arg(1));
    }
    if (c == "sleep") {
      sleepMs((uint64_t)num(1));
      return 0;
    }
    if (c == "wifi") {
      std::lock_guard<std::mutex> l(mu_);
      WifiState st;
      if (!parseWifi(arg(1), st)) return usage(line);
      app_->setWifi(st, nowMs());
      return 0;
    }
    if (c == "battery") {
      if (w.size() < 2) return usage(line);
      BatteryMonitor m;  // a fresh one: its first reading counts at once
      std::lock_guard<std::mutex> l(mu_);
      app_->setBattery(m.update((int)num(1), nowMs()));  // "off" reads as 0
      return 0;
    }
    if (c == "lose-response") {
      transport_[(int)Channel::Main].loseLifeResponses = (int)num(1);
      return 0;
    }
    if (c == "poll") {
      pollPaused_ = arg(1) == "off";
      return 0;
    }
    if (c == "lose-print") {
      transport_[(int)Channel::Voice].losePrintResponses = (int)num(1);
      return 0;
    }
    if (c == "mic") return setMic(arg(1), w.size() > 2 ? (int)num(2) : 1) ? 0 : usage(line);
    if (c == "voice") return voice(w.size() > 1 ? (int)num(1) : 1000);
    if (c == "voice-stop") {
      if (!waitScreen(Screen::VoiceListening, 1)) return fail(3, "not listening");
      return gesture(GestureType::Tap, 180, 180);
    }
    if (c == "voice-button") {
      if (arg(1) != "left" && arg(1) != "right") return usage(line);
      sleepMs(VoiceConfig().tapGuardMs + 50);
      return gesture(GestureType::Tap, 180 + (arg(1) == "left" ? -kVoiceButtonDx : kVoiceButtonDx), kVoiceButtonY);
    }
    if (c == "voice-message") return gesture(GestureType::Tap, 180, kVoiceSaidBottom - 10);
    if (c == "voice-printer") return gesture(GestureType::Tap, 180, kVoicePrinterRow.y);
    if (c == "tap") return gesture(GestureType::Tap, (int)num(1), (int)num(2));
    if (c == "long") return gesture(GestureType::LongPress, 180, 180);
    if (c == "back" || c == "swipe-right") return gesture(GestureType::SwipeRight, 60, 180);
    if (c == "swipe-left") return gesture(GestureType::SwipeLeft, 300, 180);
    if (c == "swipe-up") return gesture(GestureType::SwipeUp, 180, 300);
    if (c == "swipe-down") return gesture(GestureType::SwipeDown, 180, 60);
    if (c == "knob") return knob((int)num(1));
    if (c == "seat") return seat((int)num(1));
    if (c == "turn") {
      int r = seat((int)num(1));
      return r ? r : knob((int)num(2));
    }
    if (c == "select") return select(arg(1));
    if (c == "new-game") return newGame((int)num(1), (int)num(2), arg(3));
    if (c == "rematch") {
      {
        std::lock_guard<std::mutex> l(mu_);
        if (app_->screen() != Screen::Finished) return fail(3, "not on a finished game");
        if (!app_->finishedFocusRematch()) app_->onKnob(1, nowMs());
      }
      return gesture(GestureType::Tap, 180, 180);
    }
    if (c == "offline") return offline();
    if (c == "offline-new") return offlineNew((int)num(1), (int)num(2));
    if (c == "offline-resume") {
      int r = offline();
      if (r) return r;
      return offlineChoose(Screen::OfflineMenu, 0, kOfflineMenuRows[0], Screen::OfflineGame);
    }
    if (c == "offline-replace") return offlineChoose(Screen::OfflineReplace, 1, kOfflineReplaceRows[1], Screen::OfflineGame);
    if (c == "offline-keep") return offlineChoose(Screen::OfflineReplace, 0, kOfflineReplaceRows[0], Screen::OfflineNew);
    if (c == "expect-screen") {
      std::lock_guard<std::mutex> l(mu_);
      std::string s = screenName(app_->screen());
      return s == arg(1) ? 0 : fail(3, "screen is " + s + ", expected " + arg(1));
    }
    if (c == "expect-life") {
      std::lock_guard<std::mutex> l(mu_);
      if (app_->screen() == Screen::OfflineGame) {
        const OfflineGame& o = app_->offlineGame();
        if (num(1) < 0 || num(1) >= o.seats()) return fail(3, "no such seat");
        int v = o.life((int)num(1));
        return v == num(2) ? 0 : fail(3, "seat " + arg(1) + " shows " + std::to_string(v) + ", expected " + arg(2));
      }
      const GameSync* s = app_->openSync();
      if (!s || !s->hasGame() || (size_t)num(1) >= s->game().players.size()) return fail(3, "no such seat");
      int v = s->displayLife((size_t)num(1));
      return v == num(2) ? 0 : fail(3, "seat " + arg(1) + " shows " + std::to_string(v) + ", expected " + arg(2));
    }
    if (c == "expect-unsent") {
      std::lock_guard<std::mutex> l(mu_);
      size_t n = app_->unsentChanges();
      return (long long)n == num(1) ? 0 : fail(3, std::to_string(n) + " seats unsent, expected " + arg(1));
    }
    if (c == "state") {
      printState();
      return 0;
    }
    if (c == "render") return render(arg(1), false);
    if (c == "ascii") return render("", true);
    if (c == "forget") {
      std::lock_guard<std::mutex> l(mu_);
      storage_.forget();
      return 0;
    }
    if (c == "quit") return -1;
    return usage(line);
  }

 private:
  int usage(const std::string& line) {
    fprintf(stderr, "bad command: %s\n", line.c_str());
    return 4;
  }
  int fail(int code, const std::string& why) {
    printf("FAIL %s\n", why.c_str());
    fflush(stdout);
    return code;
  }

  void onLog(const std::string& s) {
    // Called with mu_ held (every App call is under it).
    printf("%s\n", s.c_str());
    fflush(stdout);
    std::lock_guard<std::mutex> l(logMu_);
    log_.push_back(s);
    logCv_.notify_all();
  }

  bool waitFor(const std::string& prefix, int secs) {
    std::unique_lock<std::mutex> l(logMu_);
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(secs);
    for (;;) {
      for (size_t i = cursor_; i < log_.size(); i++) {
        if (log_[i].compare(0, prefix.size(), prefix) == 0) {
          cursor_ = i + 1;
          return true;
        }
      }
      if (logCv_.wait_until(l, deadline) == std::cv_status::timeout) {
        for (size_t i = cursor_; i < log_.size(); i++)
          if (log_[i].compare(0, prefix.size(), prefix) == 0) {
            cursor_ = i + 1;
            return true;
          }
        return false;
      }
    }
  }

  int gesture(GestureType t, int x, int y) {
    std::lock_guard<std::mutex> l(mu_);
    Gesture g;
    g.type = t;
    g.x = x;
    g.y = y;
    app_->onGesture(g, nowMs());
    return 0;
  }

  int knob(int n) {
    int step = n < 0 ? -1 : 1;
    for (int i = 0; i < (n < 0 ? -n : n); i++) {
      {
        std::lock_guard<std::mutex> l(mu_);
        app_->onKnob(step, nowMs());
      }
      sleepMs(40);
    }
    return 0;
  }

  int seat(int i) {
    float x, y;
    {
      std::lock_guard<std::mutex> l(mu_);
      bool offline = app_->screen() == Screen::OfflineGame;
      if (!offline && app_->screen() != Screen::Game) return fail(3, "not on a game");
      Layout lay = offline ? layoutFor(app_->offlineGame().seats()) : app_->layout();
      if (i < 0 || i >= (int)lay.regions.size()) return fail(3, "no seat " + std::to_string(i));
      x = lay.regions[i].labelX;
      y = lay.regions[i].labelY;
    }
    return gesture(GestureType::Tap, (int)x, (int)y);
  }

  bool waitScreen(Screen s, int secs) {
    for (int i = 0; i < secs * 50; i++) {
      {
        std::lock_guard<std::mutex> l(mu_);
        if (app_->screen() == s && (s != Screen::Picker || app_->gamesLoaded())) return true;
      }
      sleepMs(20);
    }
    return false;
  }

  int select(const std::string& what) {
    if (!waitScreen(Screen::Picker, 30)) return fail(3, "not on the game list");
    {
      std::lock_guard<std::mutex> l(mu_);
      const auto& games = app_->games();
      int target = (int)games.size();
      if (what != "new") {
        target = -1;
        for (size_t i = 0; i < games.size(); i++)
          if (std::to_string(games[i].id) == what) target = (int)i;
        if (target < 0) return fail(3, "game " + what + " is not in the list");
      }
      app_->onKnob(target - app_->pickerFocus(), nowMs());
    }
    return gesture(GestureType::Tap, 180, 180);
  }

  int newGame(int players, int life, const std::string& format) {
    int r = select("new");
    if (r) return r;
    std::lock_guard<std::mutex> l(mu_);
    if (app_->screen() != Screen::NewGame) return fail(3, "New game didn't open");
    uint64_t t = nowMs();
    Gesture g;
    g.type = GestureType::Tap;
    g.x = 180;
    g.y = kFormRowY[0];
    app_->onGesture(g, t);
    app_->onKnob(players - app_->form().players, t);
    g.y = kFormRowY[1];
    app_->onGesture(g, t);
    // The life field steps 1/5 at a time; walk it to the target.
    for (int guard = 0; guard < 4000 && app_->form().life != life; guard++)
      app_->onKnob(app_->form().life < life ? 1 : -1, t);
    if (app_->form().life != life) return fail(3, "can't set starting life " + std::to_string(life));
    g.y = kFormRowY[2];
    app_->onGesture(g, t);
    std::string want = format == "none" ? "" : format;
    for (int i = 0; i < kFormatCount && kFormats[app_->form().formatIndex] != want; i++) app_->onKnob(1, t);
    g.y = kFormRowY[3];
    app_->onGesture(g, t);
    return 0;
  }

  // ---- voice prints --------------------------------------------------------------
  bool setMic(const std::string& what, int speed) {
    std::vector<int16_t> pcm;
    if (what == "tone") {
      // About as loud as speech at 1 m reads on the real microphone, DC offset included.
      for (int i = 0; i < (int)kVoiceRate * 2; i++) {
        double t = (double)i / kVoiceRate, swell = 0.55 + 0.45 * std::sin(t * 2 * M_PI * 1.5) * std::sin(t * 2 * M_PI * 0.5);
        pcm.push_back((int16_t)(1360 + 900 * swell * std::sin(t * 2 * M_PI * 220)));
      }
    } else if (what == "silence") {
      pcm.assign(kVoiceRate, 1360);
    } else if (what != "dead" && what != "broken") {
      std::ifstream f(what, std::ios::binary);
      std::stringstream ss;
      ss << f.rdbuf();
      std::string b = ss.str();
      size_t from = 0;
      if (b.compare(0, 4, "RIFF") == 0) {
        size_t d = b.find("data", 12);
        if (d == std::string::npos) return false;
        from = d + 8;
      }
      if (b.size() < from + 2) return false;
      pcm.resize((b.size() - from) / 2);
      memcpy(pcm.data(), b.data() + from, pcm.size() * 2);
    }
    std::lock_guard<std::mutex> l(mu_);
    mic_ = what;
    micPcm_ = pcm;
    micSpeed_ = speed < 1 ? 1 : speed;
    return true;
  }

  int voice(int ms) {
    {
      std::lock_guard<std::mutex> l(mu_);
      if (app_->screen() != Screen::Game || !app_->voiceAvailable()) return fail(3, "no voice print here");
      MicSpot m = micSpot(app_->layout());
      Gesture g;
      g.type = GestureType::Tap;
      g.x = m.x;
      g.y = m.y;
      app_->onGesture(g, nowMs());
      if (app_->screen() != Screen::VoiceListening) return fail(3, "it doesn't listen");
    }
    sleepMs((uint64_t)ms);
    return gesture(GestureType::Tap, 180, 180);
  }

  // The device's recorder (voice_audio.h) on pretend samples.
  void micLoop() {
    std::vector<int16_t> clip(kVoiceMaxSamples);
    for (;;) {
      sleepMs(10);
      std::unique_lock<std::mutex> l(mu_);
      uint32_t rec = app_->voice().mic();
      if (rec == 0) continue;
      std::string mic = mic_;
      std::vector<int16_t> pcm = micPcm_;
      int speed = micSpeed_;
      if (mic == "broken") {
        app_->onMicFailed(rec, "simulated", nowMs());
        continue;
      }
      VoiceRecorder r;
      r.begin(clip.data(), clip.size());
      size_t at = 0;
      while (app_->voice().mic() == rec && !r.full()) {
        l.unlock();
        std::vector<int16_t> chunk;
        for (int i = 0; i < (int)VoiceRecorder::kBlock * speed && !pcm.empty(); i++) chunk.push_back(pcm[at++ % pcm.size()]);
        r.feed(chunk.data(), chunk.size());
        sleepMs(50);
        l.lock();
        if (r.count() > 0) app_->onMicLevel(rec, r.ms(), r.level(), nowMs());
      }
      bool silent = r.silent();
      r.finish();
      app_->onMicClip(rec, clip.data(), r.count(), silent, nowMs());
    }
  }

  // From the button or the list's item to OfflineMenu / OfflineNew.
  int offline() {
    std::lock_guard<std::mutex> l(mu_);
    if (app_->offlineOpen()) return 0;
    Gesture g;
    g.type = GestureType::Tap;
    g.x = 180;
    g.y = kOfflineButtonY;
    if (app_->screen() == Screen::Picker) app_->onKnob(app_->pickerItems(), nowMs());
    else if (!hasOfflineButton(app_->screen())) return fail(3, "no offline game from here");
    app_->onGesture(g, nowMs());
    return app_->offlineOpen() ? 0 : fail(3, "the offline game didn't open");
  }

  // On `from`: turn the knob by `steps`, tap `row`, and be on `to`.
  int offlineChoose(Screen from, int steps, const TapRow& row, Screen to) {
    std::lock_guard<std::mutex> l(mu_);
    if (app_->screen() != from) return fail(3, std::string("not on ") + screenName(from));
    if (steps) app_->onKnob(steps, nowMs());
    Gesture g;
    g.type = GestureType::Tap;
    g.x = 180;
    g.y = row.y;
    app_->onGesture(g, nowMs());
    return app_->screen() == to ? 0 : fail(3, std::string("screen is ") + screenName(app_->screen()));
  }

  int offlineNew(int players, int life) {
    int r = offline();
    if (r) return r;
    std::lock_guard<std::mutex> l(mu_);
    uint64_t t = nowMs();
    Gesture g;
    g.type = GestureType::Tap;
    g.x = 180;
    if (app_->screen() == Screen::OfflineMenu) {
      g.y = kOfflineMenuRows[1].y;  // "New game"
      app_->onGesture(g, t);
    }
    if (app_->screen() != Screen::OfflineNew) return fail(3, "New local game didn't open");
    g.y = kOfflineFormRowY[0];
    app_->onGesture(g, t);
    app_->onKnob(players - app_->offlineForm().players, t);
    g.y = kOfflineFormRowY[1];
    app_->onGesture(g, t);
    for (int guard = 0; guard < 4000 && app_->offlineForm().life != life; guard++)
      app_->onKnob(app_->offlineForm().life < life ? 1 : -1, t);
    if (app_->offlineForm().life != life) return fail(3, "can't set starting life " + std::to_string(life));
    g.y = kOfflineFormRowY[2];
    app_->onGesture(g, t);
    return 0;
  }

  void printState() {
    std::lock_guard<std::mutex> l(mu_);
    std::string s = std::string("STATE screen=") + screenName(app_->screen()) +
                    " paired=" + (app_->paired() ? "true" : "false");
    const GameSync* g = app_->openSync();
    if (g && g->hasGame()) {
      std::string lives, pend;
      for (size_t i = 0; i < g->game().players.size(); i++) {
        lives += (i ? "," : "") + std::to_string(g->displayLife(i));
        pend += (i ? "," : "") + std::to_string(g->pending(g->game().players[i].id));
      }
      s += " game=" + std::to_string(g->gameId()) + " version=" + g->game().version + " lives=" + lives +
           " pending=" + pend + " selected=" + std::to_string(app_->selectedSeatIndex());
    }
    if (app_->offlineOpen() && app_->offlineGame().exists())
      s += " offline_lives=" + app_->offlineGame().lives() +
           " offline_selected=" + std::to_string(app_->offlineGame().selected());
    const VoiceFlow& v = app_->voice();
    if (app_->voiceAvailable()) s += " voice=available";
    if (v.state() == VoiceState::Review) {
      const VoiceProposal& p = v.reply().proposals[v.page()];
      s += " page=" + std::to_string(v.page() + 1) + "/" + std::to_string(v.pages()) + " title=\"" + p.title +
           "\" copies=" + std::to_string(p.copies) + " printer=\"" + v.printer().name + "\"";
    } else if (v.state() == VoiceState::Message) {
      s += " message=\"" + v.message() + "\"";
    } else if (v.state() == VoiceState::Thinking) {
      s += " heard=\"" + v.heard() + "\"";
    }
    s += " unsent=" + std::to_string(app_->unsentChanges()) + " led=" + std::to_string(app_->ledBrightness()) +
         " brightness=" + std::to_string(app_->screenBrightness()) +
         " dim_after=" + std::to_string(app_->dimAfter()) + " screen_off=" + std::to_string(app_->screenOff());
    printf("%s\n", s.c_str());
    fflush(stdout);
  }

  int render(const std::string& file, bool ascii) {
    std::vector<uint16_t> buf(kScreenW * kScreenH);
    Canvas c(kScreenW, kScreenH, buf.data());
    {
      std::lock_guard<std::mutex> l(mu_);
      renderApp(*app_, nowMs(), c);
    }
    if (ascii) {
      printAscii(c);
      fflush(stdout);
      return 0;
    }
    if (!writePng(file, buf.data(), kScreenW, kScreenH)) return fail(3, "can't write " + file);
    printf("RENDERED file=%s\n", file.c_str());
    fflush(stdout);
    return 0;
  }

  void netLoop(Channel ch) {
    for (;;) {
      if (ch == Channel::Poll && pollPaused_) {
        sleepMs(20);
        continue;
      }
      HttpRequest req;
      uint32_t timeout = 0;
      bool have;
      {
        std::lock_guard<std::mutex> l(mu_);
        have = app_->nextRequest(ch, nowMs(), req, timeout);
        if (have) transport_[(int)ch].abort = false;
      }
      if (!have) {
        sleepMs(20);
        continue;
      }
      HttpResponse r = transport_[(int)ch].send(req, timeout);
      std::lock_guard<std::mutex> l(mu_);
      app_->onResponse(ch, r, nowMs());
    }
  }

  void tickLoop() {
    for (;;) {
      {
        std::lock_guard<std::mutex> l(mu_);
        app_->tick(nowMs());
        transport_[(int)Channel::Voice].abort = app_->voice().abortRequest();
      }
      sleepMs(20);
    }
  }

  FileStorage storage_;
  bool quiet_;
  RandomRng rng_;
  std::unique_ptr<App> app_;
  std::string server_;
  std::mutex mu_;
  PosixTransport transport_[kChannels];
  std::string mic_;  // see setMic()
  std::vector<int16_t> micPcm_;
  int micSpeed_ = 1;
  std::vector<std::thread> threads_;
  std::atomic<bool> pollPaused_{false};
  std::mutex logMu_;
  std::condition_variable logCv_;
  std::vector<std::string> log_;
  size_t cursor_ = 0;
};

}  // namespace

int main(int argc, char** argv) {
  g_t0 = monoMs();
  setvbuf(stdout, nullptr, _IOLBF, 0);
  std::string server, stateFile = ".lifesim.json", script, layouts;
  WifiState wifi = WifiState::Up;
  bool mic = true, fromStdin = false, keepGoing = false, quiet = false, ascii = false;
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    auto val = [&]() -> std::string {
      if (i + 1 >= argc) {
        fprintf(stderr, "%s needs a value\n", a.c_str());
        exit(4);
      }
      return argv[++i];
    };
    if (a == "--server") server = val();
    else if (a == "--state-file") stateFile = val();
    else if (a == "--wifi") {
      std::string v = val();
      if (!parseWifi(v, wifi)) {
        fprintf(stderr, "--wifi is up, down or portal\n");
        return 4;
      }
    } else if (a == "--no-mic") mic = false;
    else if (a == "--script") script += val() + "\n";
    else if (a == "--script-file") {
      std::ifstream f(val());
      std::stringstream ss;
      ss << f.rdbuf();
      script += ss.str() + "\n";
    } else if (a == "--stdin") fromStdin = true;
    else if (a == "--keep-going") keepGoing = true;
    else if (a == "--quiet") quiet = true;
    else if (a == "--layouts") layouts = val();
    else if (a == "--ascii") ascii = true;
    else if (a == "-h" || a == "--help") {
      printf("%s", kUsage);
      return 0;
    } else {
      fprintf(stderr, "unknown option %s\n%s", a.c_str(), kUsage);
      return 4;
    }
  }
  if (!layouts.empty()) return renderLayouts(layouts, ascii);
  if (server.empty()) {
    fprintf(stderr, "--server is required\n%s", kUsage);
    return 4;
  }
  Sim sim(server, stateFile, quiet, wifi, mic);
  std::string err;
  if (!sim.start(err)) {
    fprintf(stderr, "%s\n", err.c_str());
    return 4;
  }
  auto finish = [](int code) {
    fflush(stdout);
    fflush(stderr);
    _exit(code);  // the network threads may be inside a 25 s long poll
  };
  int worst = 0;
  auto exec = [&](const std::string& line) {
    int r = sim.run(trim(line));
    if (r < 0) finish(worst);
    if (r > 0) {
      worst = worst ? worst : r;
      if (!keepGoing) finish(r);
    }
    if (fromStdin) {
      printf("DONE %s\n", trim(line).c_str());
      fflush(stdout);
    }
  };
  if (fromStdin) {
    std::string line;
    while (std::getline(std::cin, line)) exec(line);
  } else {
    std::string cmd;
    for (char ch : script) {
      if (ch == ';' || ch == '\n') {
        exec(cmd);
        cmd.clear();
      } else {
        cmd.push_back(ch);
      }
    }
    exec(cmd);
  }
  finish(worst);
}
