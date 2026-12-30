#include "app.h"

#include <algorithm>

#include "url.h"

namespace tcgd {

const char* const kFormats[] = {"", "Commander", "Standard", "Brawl"};

int stepLife(int life, int steps) {
  int v = life;
  int n = steps < 0 ? -steps : steps;
  for (int i = 0; i < n; i++) {
    if (steps > 0) v += v < 10 ? 1 : 5;
    else v -= v <= 10 ? 1 : 5;
    if (v > 10 && v % 5 != 0 && steps > 0) v -= v % 5;  // snap onto the 5s grid going up
    if (v < kStartLifeMin) v = kStartLifeMin;
    if (v > kStartLifeMax) v = kStartLifeMax;
  }
  return v;
}

const char* screenName(Screen s) {
  switch (s) {
    case Screen::WifiSetup: return "wifi-setup";
    case Screen::WifiConnecting: return "wifi-connecting";
    case Screen::Pairing: return "pairing";
    case Screen::Picker: return "picker";
    case Screen::NewGame: return "new-game";
    case Screen::Game: return "game";
    case Screen::Finished: return "finished";
    case Screen::Settings: return "settings";
    case Screen::OfflineMenu: return "offline-menu";
    case Screen::OfflineNew: return "offline-new";
    case Screen::OfflineReplace: return "offline-replace";
    case Screen::OfflineGame: return "offline-game";
    case Screen::VoiceListening: return "voice-listening";
    case Screen::VoiceWorking: return "voice-working";
    case Screen::VoiceReview: return "voice-review";
    case Screen::VoicePrinting: return "voice-printing";
    case Screen::VoiceResult: return "voice-result";
    case Screen::VoiceMessage: return "voice-message";
  }
  return "?";
}

namespace {

std::string livesOf(const DeviceGame& g) {
  std::string s;
  for (size_t i = 0; i < g.players.size(); i++) {
    if (i) s += ",";
    s += std::to_string(g.players[i].life);
  }
  return s;
}

const char* resultName(SeatResult r) {
  switch (r) {
    case SeatResult::None: return "none";
    case SeatResult::Win: return "win";
    case SeatResult::Loss: return "loss";
    case SeatResult::Draw: return "draw";
    case SeatResult::Unknown: return "?";
  }
  return "?";
}

const char* noticeName(SyncNotice::Kind k) {
  switch (k) {
    case SyncNotice::Kind::DroppedStale: return "stale";
    case SyncNotice::Kind::DroppedRejected: return "rejected";
    case SyncNotice::Kind::DroppedGame: return "game";
    case SyncNotice::Kind::DroppedFinished: return "finished";
    case SyncNotice::Kind::DroppedSeatGone: return "seat-gone";
  }
  return "?";
}

}  // namespace

App::App(const AppConfig& cfg, Storage& storage, Rng& rng, Logger log)
    : cfg_(cfg), storage_(storage), rng_(rng), log_(std::move(log)), ids_(rng),
      voice_(cfg.voice, rng, [this](const std::string& s) { this->log(s); }) {}

void App::log(const std::string& s) {
  if (log_) log_(s);
}

void App::toast(const std::string& m, uint64_t nowMs) {
  message_ = m;
  messageUntil_ = nowMs + cfg_.messageMs;
  touch();
}

void App::setScreen(Screen s) {
  if (s != screen_) {
    screen_ = s;
    touch();
  }
}

bool App::paired() const {
  return isValidDeviceToken(settings_.token) && settings_.tokenServer == settings_.server && !settings_.server.empty();
}

Screen App::screen() const {
  if (offlineOpen_) return offlineScreen_;
  switch (voice_.state()) {
    case VoiceState::Closed: break;
    case VoiceState::Listening: return Screen::VoiceListening;
    case VoiceState::Transcribing:
    case VoiceState::Thinking: return Screen::VoiceWorking;
    case VoiceState::Review: return Screen::VoiceReview;
    case VoiceState::Printing: return Screen::VoicePrinting;
    case VoiceState::Sent:
    case VoiceState::Report: return Screen::VoiceResult;
    case VoiceState::Message: return Screen::VoiceMessage;
  }
  if (setupSettings_) return Screen::Settings;
  if (wifi_ == WifiState::Portal) return Screen::WifiSetup;
  if (!everOnline_) return Screen::WifiConnecting;
  if (!paired() && screen_ != Screen::Settings) return Screen::Pairing;
  return screen_;
}

template <int N>
static int stepChoice(const int (&choices)[N], int value, int steps) {
  int i = (int)(std::find(choices, choices + N, value) - choices);
  return choices[std::max(0, std::min(N - 1, i + steps))];
}

template <int N>
static int validChoice(const int (&choices)[N], int value, int fallback) {
  return std::find(choices, choices + N, value) == choices + N ? fallback : value;
}

// `value` after so many detents on row `r`.
static int stepSetting(SettingsRow r, int value, int steps) {
  if (r == SettingsRow::DimAfter) return stepChoice(kDimAfterChoices, value, steps);
  if (r == SettingsRow::ScreenOff) return stepChoice(kScreenOffChoices, value, steps);
  int lowest = r == SettingsRow::ScreenBrightness ? kScreenBrightnessMin : 0;
  return std::max(lowest, std::min(100, value + steps * kBrightnessStep));
}

void App::begin(const StoredSettings& s, uint64_t nowMs) {
  settings_ = s;
  if (!paired()) {
    // A token for another server (or a malformed one) is useless here.
    settings_.token.clear();
    settings_.deviceId = 0;
    settings_.deviceName.clear();
  }
  // Whatever flash holds, only what the knob can set.
  for (SettingsRow r : {SettingsRow::ScreenBrightness, SettingsRow::LedBrightness}) {
    int v = stepSetting(r, setting(r), 0);
    setting(r) = (v + kBrightnessStep / 2) / kBrightnessStep * kBrightnessStep;
  }
  settings_.dimAfter = validChoice(kDimAfterChoices, settings_.dimAfter, kDimAfterDefault);
  settings_.screenOff = validChoice(kScreenOffChoices, settings_.screenOff, kScreenOffDefault);
  editing_.reset();
  setupSettings_ = false;
  screen_ = paired() ? Screen::Picker : Screen::Pairing;
  listStale_ = true;
  if (!s.offlineGame.empty()) {
    if (offline_.decode(s.offlineGame)) {
      offlineSaved_ = s.offlineGame;
      log("OFFLINE_LOADED seats=" + std::to_string(offline_.seats()) + " lives=" + offline_.lives());
    } else {
      log("OFFLINE_BAD");  // unreadable: as if there were none
    }
  }
  (void)nowMs;
  touch();
}

void App::serverRejected(const std::string& why, uint64_t nowMs) {
  if (wifi_ == WifiState::Portal) serverError_ = why;  // stays until corrected or left
  toast("Server not changed", nowMs);
}

void App::setServer(const std::string& url, uint64_t nowMs) {
  if (!serverError_.empty()) {
    serverError_.clear();
    touch();
  }
  if (url == settings_.server) return;
  settings_.server = url;
  credGen_++;
  syncs_.clear();
  openGameId_ = 0;
  pairing_ = Pairing();
  setGames({});
  gamesLoaded_ = false;
  voice_.close("server");
  voicePrint_ = false;
  start_ = StartRequest();
  for (int i = 0; i < 2; i++) {
    backoff_[i].reset();
    gate_[i] = 0;
    failing_[i] = false;
  }
  if (!paired()) {
    settings_.token.clear();
    settings_.deviceId = 0;
    settings_.deviceName.clear();
    log("SERVER url=" + url + " paired=false");
  } else {
    log("SERVER url=" + url + " paired=true");
  }
  setupSettings_ = false;
  screen_ = paired() ? Screen::Picker : Screen::Pairing;
  listStale_ = true;
  toast("Server: " + url, nowMs);
}

void App::setWifi(WifiState st, uint64_t nowMs) {
  if (st == wifi_) return;
  WifiState prev = wifi_;
  wifi_ = st;
  if (st != WifiState::Portal) serverError_.clear();
  else setupSettings_ = false;  // a new one covers the settings
  if (st == WifiState::Up) {
    everOnline_ = true;
    // Back online: try at once (the backoff counters keep their history).
    gate_[0] = gate_[1] = nowMs;
    if (prev != WifiState::Up) log("WIFI up");
  } else {
    log(st == WifiState::Portal ? "WIFI portal" : "WIFI down");
    if (st == WifiState::Portal) voice_.close("portal");  // the setup screen has to show
    else voice_.wifiLost(nowMs);
  }
  touch();
}

void App::setPortalInfo(const std::string& ssid, const std::string& password, const std::string& ip) {
  portalSsid_ = ssid;
  portalPassword_ = password;
  portalIp_ = ip;
  touch();
}

void App::setBattery(const BatteryStatus& s) {
  if (s == battery_) return;
  battery_ = s;
  touch();
}

void App::setPortalClosable(bool closable) {
  if (closable == portalClosable_) return;
  portalClosable_ = closable;
  touch();
}

bool App::takePortalCloseRequest() {
  bool v = portalCloseRequested_;
  portalCloseRequested_ = false;
  return v;
}

bool App::takePortalRequest() {
  bool v = portalRequested_;
  portalRequested_ = false;
  return v;
}

uint32_t App::pairSecondsLeft(uint64_t nowMs) const {
  if (!pairing_.active) return 0;
  uint64_t el = (nowMs - pairing_.startedMs) / 1000;
  return el >= pairing_.info.expiresInSec ? 0 : (uint32_t)(pairing_.info.expiresInSec - el);
}

const GameSync* App::openSync() const {
  for (const auto& s : syncs_)
    if (s->gameId() == openGameId_ && openGameId_ != 0) return s.get();
  return nullptr;
}

GameSync* App::syncFor(long long gameId) {
  for (auto& s : syncs_)
    if (s->gameId() == gameId) return s.get();
  return nullptr;
}

GameSync& App::ensureSync(long long gameId) {
  GameSync* s = syncFor(gameId);
  if (s) return *s;
  syncs_.emplace_back(new GameSync(gameId));
  syncs_.back()->ids = &ids_;
  return *syncs_.back();
}

int App::selectedSeatIndex() const {
  const GameSync* s = openSync();
  if (!s || !s->hasGame()) return -1;
  return s->game().seatIndexOf(selected_);
}

bool App::backingOff(uint64_t) const { return failing_[0] || failing_[1]; }

size_t App::unsentChanges() const {
  size_t n = 0;
  for (const auto& s : syncs_) n += s->bufferedCount();
  return n;
}

const std::string& App::message(uint64_t nowMs) const {
  return nowMs < messageUntil_ ? message_ : noMessage_;
}

// ---- network bookkeeping ----------------------------------------------------------

void App::netOk(Channel ch) {
  int i = (int)ch;
  backoff_[i].reset();
  if (failing_[i]) {
    failing_[i] = false;
    touch();
  }
}

void App::netFail(Channel ch, const char* what, const HttpResponse& r, uint64_t nowMs) {
  int i = (int)ch;
  if (r.status == 429) {
    uint32_t s = r.retryAfterSec ? r.retryAfterSec : 5;
    gate_[i] = nowMs + (uint64_t)s * 1000;
    log(std::string("RATE_LIMITED op=") + what + " retry_after=" + std::to_string(s));
    return;
  }
  uint32_t d = backoff_[i].nextDelayMs(rng_.next32());
  gate_[i] = nowMs + d;
  if (!failing_[i]) {
    failing_[i] = true;
    touch();
  }
  log(std::string("RETRY op=") + what + " http=" + std::to_string(r.status) + " delay_ms=" + std::to_string(d) +
      (r.error.empty() ? "" : " error=\"" + r.error + "\""));
}

void App::wipeCredential(const std::string& why, uint64_t nowMs) {
  size_t dropped = unsentChanges();
  // Clear before logging: whoever reads this line (the simulator's tests do)
  // may check at once that the stored credential is gone.
  storage_.clearCredential();
  log("UNAUTHORIZED why=\"" + why + "\" dropped=" + std::to_string(dropped));
  settings_.token.clear();
  settings_.tokenServer.clear();
  settings_.deviceId = 0;
  settings_.deviceName.clear();
  credGen_++;
  syncs_.clear();
  openGameId_ = 0;
  needRead_ = false;
  pairing_ = Pairing();
  setGames({});
  gamesLoaded_ = false;
  voice_.close("unpaired");
  voicePrint_ = false;
  start_ = StartRequest();
  setupSettings_ = false;
  screen_ = Screen::Pairing;
  gate_[0] = gate_[1] = nowMs;
  toast(why, nowMs);
}

// ---- games --------------------------------------------------------------------------

void App::drainNotices(GameSync& s, uint64_t nowMs) {
  for (const SyncNotice& n : s.takeNotices()) {
    log("DROPPED kind=" + std::string(noticeName(n.kind)) + " game=" + std::to_string(s.gameId()) +
        " player=" + std::to_string(n.playerId) + " delta=" + std::to_string(n.delta) +
        (n.code.empty() ? "" : " code=" + n.code));
    switch (n.kind) {
      case SyncNotice::Kind::DroppedStale:
        toast("An unsent change (12 h old) was dropped", nowMs);
        // It may have landed, and the seat was held at its old total.
        if (s.gameId() == openGameId_) needRead_ = true;
        break;
      case SyncNotice::Kind::DroppedRejected: toast("The server refused a change", nowMs); break;
      case SyncNotice::Kind::DroppedGame: toast("Unsent changes were dropped", nowMs); break;
      case SyncNotice::Kind::DroppedFinished: toast("Game over - unsent changes dropped", nowMs); break;
      case SyncNotice::Kind::DroppedSeatGone: toast("A seat was removed in the app", nowMs); break;
    }
  }
}

void App::adopted(GameSync& s, const char* src, uint64_t nowMs) {
  const DeviceGame& g = s.game();
  log("GAME id=" + std::to_string(g.id) + " version=" + g.version + " status=" +
      (g.finished() ? "finished" : "active") + " lives=" + livesOf(g) + " src=" + src);
  if (s.gameId() == openGameId_) {
    int n = (int)g.players.size();
    if (n != layoutSeats_) {
      layout_ = layoutFor(n);
      layoutSeats_ = n;
    }
    if (g.seatIndexOf(selected_) < 0) selected_ = g.players.empty() ? 0 : g.players[0].id;
    if (g.finished() && (screen_ == Screen::Game)) {
      std::string res;
      for (size_t i = 0; i < g.players.size(); i++) res += (i ? "," : "") + std::string(resultName(g.players[i].result));
      log("FINISHED game=" + std::to_string(g.id) + " results=" + res);
      finishedRematch_ = false;
      screen_ = Screen::Finished;
      closeVoice("game-finished", nowMs);
    }
  }
  touch();
}

void App::openGame(long long gameId, const DeviceGame* known, uint64_t nowMs) {
  GameSync& s = ensureSync(gameId);
  openGameId_ = gameId;
  layoutSeats_ = 0;
  selected_ = 0;
  if (known && !s.hasGame()) {
    s.adopt(*known);
    needRead_ = false;
  } else {
    // A sync we already had (changes still draining): its game may be older
    // or newer than the list's; versions aren't ordered, so read it afresh.
    needRead_ = true;
  }
  screen_ = Screen::Game;
  log("OPEN game=" + std::to_string(gameId));
  if (s.hasGame()) adopted(s, known && !needRead_ ? "list" : "cache", nowMs);
  drainNotices(s, nowMs);
  touch();
}

void App::toPicker(uint64_t) {
  screen_ = Screen::Picker;
  listStale_ = true;
  touch();
}

void App::leaveGame(uint64_t nowMs) {
  if (GameSync* s = syncFor(openGameId_)) s->freezeAll(nowMs);  // keeps draining in the background
  openGameId_ = 0;
  needRead_ = false;
  toPicker(nowMs);
}

void App::gameGone(long long gameId, uint64_t nowMs) {
  log("GAME_GONE game=" + std::to_string(gameId));
  if (GameSync* s = syncFor(gameId)) {
    s->dropAll(SyncNotice::Kind::DroppedGame);
    drainNotices(*s, nowMs);
  }
  if (openGameId_ == gameId) {
    openGameId_ = 0;
    needRead_ = false;
    toPicker(nowMs);
    toast("That game was deleted", nowMs);
    closeVoice("game-deleted", nowMs);
  }
  std::vector<DeviceGame> left = games_;
  left.erase(std::remove_if(left.begin(), left.end(), [&](const DeviceGame& g) { return g.id == gameId; }), left.end());
  setGames(std::move(left));
  reapSyncs();
}

void App::setGames(std::vector<DeviceGame> list) {
  // "Local game" keeps the focus, wherever it moves to.
  bool offline = pickerFocus_ > (int)games_.size();
  games_.swap(list);
  int newGame = (int)games_.size();
  if (offline) pickerFocus_ = newGame + 1;
  else if (pickerFocus_ > newGame) pickerFocus_ = newGame;
}

void App::reapSyncs() {
  syncs_.erase(std::remove_if(syncs_.begin(), syncs_.end(),
                              [&](const std::unique_ptr<GameSync>& s) {
                                if (s->gameId() == openGameId_) return false;
                                if (s->anyPending() || s->anySending()) return false;
                                for (const auto& o : out_)
                                  if (o.op != Op::None && o.gameId == s->gameId()) return false;
                                return true;
                              }),
               syncs_.end());
}

void App::requestStart(const std::string& body, uint64_t nowMs) {
  if (start_.pending || start_.inFlight) return;
  start_.pending = true;
  start_.body = body;
  start_.notBeforeMs = nowMs;
  touch();
}

bool App::pollWanted() const {
  if (offlineOpen_ || !paired() || screen_ != Screen::Game || needRead_) return false;
  const GameSync* s = openSync();
  return s && s->hasGame() && !s->game().finished();
}

// ---- tick ---------------------------------------------------------------------------

void App::tick(uint64_t nowMs) {
  for (auto& s : syncs_) {
    size_t before = s->bufferedCount() + s->frozenCount();
    s->tick(nowMs);
    drainNotices(*s, nowMs);
    if (s->bufferedCount() + s->frozenCount() != before) touch();
  }
  reapSyncs();
  voice_.tick(nowMs);
  if (offline_.tick(nowMs)) touch();
  if (offlineUnsaved_ && nowMs >= offlineRetryAtMs_ &&
      (nowMs - offlineLastTurnMs_ >= cfg_.offlineSaveQuietMs || nowMs - offlineFirstTurnMs_ >= cfg_.offlineSaveMaxMs))
    saveOffline(nowMs, true);
  // The settings can close under the user (portal, unpaired, another server).
  if (editing_ && (screen() != Screen::Settings || nowMs >= editUntil_)) finishEdit();
  if (screen_ == Screen::Picker && paired() && nowMs - listAtMs_ >= cfg_.listRefreshMs) listStale_ = true;
  // Repaint once a second for the pairing countdown, and when a toast expires.
  if (screen() == Screen::Pairing && nowMs / 1000 != lastSecond_) {
    lastSecond_ = nowMs / 1000;
    touch();
  }
  if (!message_.empty() && nowMs >= messageUntil_) {
    message_.clear();
    touch();
  }
}

// ---- requests -----------------------------------------------------------------------

bool App::nextRequest(Channel ch, uint64_t nowMs, HttpRequest& req, uint32_t& timeoutMs) {
  int i = (int)ch;
  req = HttpRequest();
  req.server = settings_.server;
  if (wifi_ != WifiState::Up) return false;
  if (out_[i].op != Op::None) return false;
  if (ch != Channel::Voice && nowMs < gate_[i]) return false;
  if (settings_.server.empty()) return false;
  Outstanding o;
  o.credGen = credGen_;

  if (ch == Channel::Voice) {
    if (!paired() || !voice_.nextRequest(nowMs, req, timeoutMs)) return false;
    req.bearer = settings_.token;
    o.op = Op::Voice;
    out_[i] = o;
    return true;
  }
  if (ch == Channel::Poll) {
    if (!pollWanted()) return false;
    GameSync* s = syncFor(openGameId_);
    o.op = Op::Poll;
    o.gameId = openGameId_;
    o.epoch = s->epoch();
    req.method = "GET";
    req.path = gamePath(openGameId_, s->game().version, kPollWaitSeconds);
    req.bearer = settings_.token;
    timeoutMs = cfg_.pollTimeoutMs;
    out_[i] = o;
    return true;
  }

  timeoutMs = cfg_.mainTimeoutMs;
  if (!paired()) {
    if (!pairing_.active) {
      if (offlineOpen_) return false;  // nobody would see the code
      o.op = Op::Pair;
      req.method = "POST";
      req.path = pairPath();
      req.body = pairRequestBody(cfg_.model, cfg_.firmware);
    } else if (nowMs >= pairing_.nextPollMs) {
      o.op = Op::Token;
      req.method = "POST";
      req.path = tokenPath();
      req.body = tokenRequestBody(pairing_.info.deviceSecret);
    } else {
      return false;
    }
    out_[i] = o;
    return true;
  }

  req.bearer = settings_.token;
  if (start_.pending && nowMs >= start_.notBeforeMs) {
    start_.pending = false;
    start_.inFlight = true;
    o.op = Op::Start;
    req.method = "POST";
    req.path = startGamePath();
    req.body = start_.body;
    out_[i] = o;
    touch();
    return true;
  }
  if (needRead_ && openGameId_ != 0) {
    o.op = Op::Read;
    o.gameId = openGameId_;
    if (const GameSync* s = syncFor(openGameId_)) o.epoch = s->epoch();
    req.method = "GET";
    req.path = gamePath(openGameId_, "", 0);
    out_[i] = o;
    return true;
  }
  if (!anyWrite_ || nowMs - lastWriteMs_ >= cfg_.minWriteSpacingMs) {
    // The open game first, then games left with changes still to send.
    std::vector<GameSync*> order;
    if (GameSync* s = syncFor(openGameId_)) order.push_back(s);
    for (auto& s : syncs_)
      if (s->gameId() != openGameId_) order.push_back(s.get());
    for (GameSync* s : order) {
      WriteRequest w;
      if (!s->nextWrite(nowMs, w)) continue;
      o.op = Op::Write;
      o.gameId = w.gameId;
      o.write = w;
      req.method = "POST";
      req.path = lifePath(w.gameId, w.playerId);
      req.body = w.body;
      lastWriteMs_ = nowMs;
      anyWrite_ = true;
      out_[i] = o;
      return true;
    }
  }
  if (screen_ == Screen::Picker && listStale_ && !offlineOpen_) {
    o.op = Op::List;
    req.method = "GET";
    req.path = gamesPath(cfg_.listLimit);
    listStale_ = false;
    listAtMs_ = nowMs;
    out_[i] = o;
    return true;
  }
  return false;
}

void App::onResponse(Channel ch, const HttpResponse& r, uint64_t nowMs) {
  Outstanding o = out_[(int)ch];
  out_[(int)ch] = Outstanding();
  if (o.op == Op::None) return;
  if (o.op == Op::Voice) {
    if (o.credGen == credGen_ && classifyStatus(r.status) == HttpOutcome::Unauthorized)
      wipeCredential("This device was removed - pair it again", nowMs);
    // Closed or cancelled meanwhile: dropped there.
    return voice_.onResponse(r, nowMs);
  }
  if (o.credGen != credGen_) {
    // Sent under a credential (or server) we no longer have: meaningless now.
    if (o.op == Op::Start) start_.inFlight = false;
    return;
  }
  if (ch == Channel::Poll) handlePoll(o, r, nowMs);
  else handleMain(o, r, nowMs);
  reapSyncs();
}

void App::handlePoll(Outstanding& o, const HttpResponse& r, uint64_t nowMs) {
  HttpOutcome oc = classifyStatus(r.status);
  if (oc == HttpOutcome::Unauthorized) return wipeCredential("This device was removed - pair it again", nowMs);
  if (oc == HttpOutcome::NotFound) {
    netOk(Channel::Poll);
    return gameGone(o.gameId, nowMs);
  }
  if (oc != HttpOutcome::Ok) return netFail(Channel::Poll, "poll", r, nowMs);
  PollResult p;
  std::string err;
  if (!parsePollResponse(r.body.data(), r.body.size(), p, err)) {
    HttpResponse e = r;
    e.error = err;
    return netFail(Channel::Poll, "poll", e, nowMs);
  }
  netOk(Channel::Poll);
  if (!p.changed) return;
  GameSync* s = syncFor(o.gameId);
  if (!s || p.game.id != o.gameId) return;
  if (s->epoch() != o.epoch) {
    // A write's answer was adopted after this poll was sent: this answer may
    // be older than what we hold. Drop it; the next poll (sent at once with
    // the newer version) answers immediately if anything is still different.
    log("POLL_STALE game=" + std::to_string(o.gameId));
    return;
  }
  s->adopt(p.game);
  adopted(*s, "poll", nowMs);
  drainNotices(*s, nowMs);
}

void App::handleMain(Outstanding& o, const HttpResponse& r, uint64_t nowMs) {
  HttpOutcome oc = classifyStatus(r.status);
  std::string err;
  switch (o.op) {
    case Op::Pair: {
      PairInfo p;
      if (oc == HttpOutcome::Ok && parsePairResponse(r.body.data(), r.body.size(), p, err)) {
        netOk(Channel::Main);
        pairing_.active = true;
        pairing_.info = p;
        pairing_.startedMs = nowMs;
        pairing_.nextPollMs = nowMs + (uint64_t)p.intervalSec * 1000;
        log("PAIR code=" + p.userCode + " url=" + p.verificationUrl + " expires_in=" +
            std::to_string(p.expiresInSec) + " interval=" + std::to_string(p.intervalSec));
        touch();
        return;
      }
      HttpResponse e = r;
      if (!err.empty()) e.error = err;
      return netFail(Channel::Main, "pair", e, nowMs);
    }
    case Op::Token: {
      if (oc == HttpOutcome::Unauthorized) {
        // Only the server ends a pairing (approval re-arms its expiry), so
        // this - never our own countdown - is what starts a new code.
        netOk(Channel::Main);
        log("PAIR_EXPIRED");
        pairing_ = Pairing();
        touch();
        return;
      }
      TokenInfo t;
      if (oc != HttpOutcome::Ok || !parseTokenResponse(r.body.data(), r.body.size(), t, err)) {
        HttpResponse e = r;
        if (!err.empty()) e.error = err;
        return netFail(Channel::Main, "token", e, nowMs);
      }
      netOk(Channel::Main);
      if (t.status == TokenStatus::Pending) {
        pairing_.nextPollMs = nowMs + (uint64_t)pairing_.info.intervalSec * 1000;
        return;
      }
      // Shown exactly once: persist it before anything else.
      storage_.saveCredential(t.token, settings_.server, t.deviceId, t.name);
      settings_.token = t.token;
      settings_.tokenServer = settings_.server;
      settings_.deviceId = t.deviceId;
      settings_.deviceName = t.name;
      credGen_++;
      pairing_ = Pairing();
      log("APPROVED device_id=" + std::to_string(t.deviceId) + " name=\"" + t.name + "\"");
      screen_ = Screen::Picker;
      listStale_ = true;
      toast(t.name.empty() ? std::string("Paired!") : "Paired as " + t.name, nowMs);
      return;
    }
    case Op::List: {
      if (oc == HttpOutcome::Unauthorized) return wipeCredential("This device was removed - pair it again", nowMs);
      std::vector<DeviceGame> list;
      bool voicePrint = false;
      if (oc != HttpOutcome::Ok || !parseGamesResponse(r.body.data(), r.body.size(), list, err, &voicePrint)) {
        listStale_ = true;
        HttpResponse e = r;
        if (!err.empty()) e.error = err;
        return netFail(Channel::Main, "list", e, nowMs);
      }
      netOk(Channel::Main);
      setGames(std::move(list));
      gamesLoaded_ = true;
      voicePrint_ = voicePrint;
      std::string ids;
      for (size_t i = 0; i < games_.size(); i++) ids += (i ? "," : "") + std::to_string(games_[i].id);
      log("GAMES n=" + std::to_string(games_.size()) + " ids=" + ids);
      touch();
      return;
    }
    case Op::Start: {
      start_.inFlight = false;
      touch();
      if (oc == HttpOutcome::Unauthorized) return wipeCredential("This device was removed - pair it again", nowMs);
      DeviceGame g;
      if (oc == HttpOutcome::Ok && parseGameEnvelope(r.body.data(), r.body.size(), g, err)) {
        netOk(Channel::Main);
        log("STARTED game=" + std::to_string(g.id) + " seats=" + std::to_string(g.players.size()));
        openGame(g.id, &g, nowMs);
        return;
      }
      ApiError ae = parseError(r.body.data(), r.body.size());
      log("START_FAILED http=" + std::to_string(r.status) + (ae.code.empty() ? "" : " code=" + ae.code));
      if (oc == HttpOutcome::RateLimited) {
        // Refused before it ran: safe to send again after Retry-After.
        start_.pending = true;
        start_.notBeforeMs = nowMs + (uint64_t)(r.retryAfterSec ? r.retryAfterSec : 5) * 1000;
        toast("Server busy - retrying", nowMs);
        return;
      }
      if (oc == HttpOutcome::Unprocessable) {
        netOk(Channel::Main);
        toast(ae.message.empty() ? std::string("The server refused the new game") : ae.message, nowMs);
        return;
      }
      if (oc == HttpOutcome::NotFound) {
        netOk(Channel::Main);
        toast("That game is gone", nowMs);
        toPicker(nowMs);
        return;
      }
      // Not idempotent: an unanswered start may have happened. Never resend;
      // re-list - a new game would be the newest.
      toast("Couldn't confirm the new game - check the list", nowMs);
      toPicker(nowMs);
      if (oc == HttpOutcome::Ok) {
        listStale_ = true;  // created, but the answer didn't parse
        return;
      }
      return netFail(Channel::Main, "start", r, nowMs);
    }
    case Op::Read: {
      if (oc == HttpOutcome::Unauthorized) return wipeCredential("This device was removed - pair it again", nowMs);
      if (oc == HttpOutcome::NotFound) {
        netOk(Channel::Main);
        if (o.gameId == openGameId_) needRead_ = false;
        return gameGone(o.gameId, nowMs);
      }
      PollResult p;
      if (oc != HttpOutcome::Ok || !parsePollResponse(r.body.data(), r.body.size(), p, err) || !p.changed ||
          p.game.id != o.gameId) {
        HttpResponse e = r;
        if (!err.empty()) e.error = err;
        return netFail(Channel::Main, "read", e, nowMs);
      }
      netOk(Channel::Main);
      GameSync* s = syncFor(o.gameId);
      if (s && s->epoch() != o.epoch && s->game().version != p.game.version) {
        // A poll sent earlier was adopted meanwhile; which is newer is unknown.
        // Read again, once: no poll goes out before that. A finish is final.
        if (o.gameId == openGameId_) needRead_ = !s->game().finished();
        log("READ_STALE game=" + std::to_string(o.gameId));
        return;
      }
      if (o.gameId == openGameId_) needRead_ = false;
      if (s) {
        s->adopt(p.game);
        adopted(*s, "read", nowMs);
        drainNotices(*s, nowMs);
      }
      return;
    }
    case Op::Write: {
      GameSync* s = syncFor(o.gameId);
      if (!s) {
        if (oc == HttpOutcome::Unauthorized) wipeCredential("This device was removed - pair it again", nowMs);
        return;
      }
      WriteVerdict v = s->onWriteResponse(o.write, r, nowMs);
      LifeResult lr;
      bool dup = r.status == 200 && parseLifeResponse(r.body.data(), r.body.size(), lr, err) && lr.duplicate;
      const char* vn = v == WriteVerdict::Applied         ? "applied"
                       : v == WriteVerdict::AppliedNoGame ? "applied-no-game"
                       : v == WriteVerdict::AppliedLate   ? "applied-late"
                       : v == WriteVerdict::Retry         ? "retry"
                       : v == WriteVerdict::Dropped       ? "dropped"
                       : v == WriteVerdict::DroppedGame   ? "dropped-game"
                                                          : "unauthorized";
      log("WRITE game=" + std::to_string(o.gameId) + " player=" + std::to_string(o.write.playerId) +
          " delta=" + std::to_string(o.write.delta) + " change_id=" + o.write.changeId +
          " http=" + std::to_string(r.status) + " result=" + vn + (r.status == 200 ? (dup ? " duplicate=true" : " duplicate=false") : ""));
      switch (v) {
        case WriteVerdict::Applied:
          netOk(Channel::Main);
          adopted(*s, "write", nowMs);
          break;
        case WriteVerdict::AppliedLate:
          netOk(Channel::Main);
          if (o.gameId == openGameId_ && !s->game().finished()) needRead_ = true;
          break;
        case WriteVerdict::AppliedNoGame:
        case WriteVerdict::Dropped:
        case WriteVerdict::DroppedGame:
          netOk(Channel::Main);
          if (o.gameId == openGameId_) needRead_ = true;
          break;
        case WriteVerdict::Retry:
          netFail(Channel::Main, "write", r, nowMs);
          break;
        case WriteVerdict::Unauthorized:
          return wipeCredential("This device was removed - pair it again", nowMs);
      }
      drainNotices(*s, nowMs);
      touch();
      return;
    }
    default:
      return;
  }
}

// ---- input ----------------------------------------------------------------------------

void App::onKnob(int steps, uint64_t nowMs) {
  if (steps == 0) return;
  if (offlineOpen_) return onOfflineKnob(steps, nowMs);
  if (voice_.isOpen()) return voice_.onKnob(steps, nowMs);
  switch (screen()) {
    case Screen::Picker: {
      int f = std::max(0, std::min(pickerItems() - 1, pickerFocus_ + steps));
      if (f != pickerFocus_) {
        pickerFocus_ = f;
        touch();
      }
      break;
    }
    case Screen::NewGame: {
      NewGameForm before = form_;
      switch (form_.focus) {
        case NewGameForm::Players: form_.players = std::max(1, std::min(kMaxSeats, form_.players + steps)); break;
        case NewGameForm::Life: form_.life = stepLife(form_.life, steps); break;
        case NewGameForm::Format:
          form_.formatIndex = ((form_.formatIndex + steps) % kFormatCount + kFormatCount) % kFormatCount;
          break;
        default: break;
      }
      if (form_.players != before.players || form_.life != before.life || form_.formatIndex != before.formatIndex) touch();
      break;
    }
    case Screen::Game: {
      GameSync* s = syncFor(openGameId_);
      if (s && s->turn(selected_, steps, nowMs)) touch();
      break;
    }
    case Screen::Finished:
      finishedRematch_ = !finishedRematch_;
      touch();
      break;
    case Screen::Settings: {
      if (editing_) {
        editUntil_ = nowMs + cfg_.editMs;
        int& value = setting(*editing_);
        int v = stepSetting(*editing_, value, steps);
        if (v != value) {
          value = v;
          touch();
        }
        break;
      }
      int f = std::max(0, std::min(settingsRows() - 1, settingsFocus_ + steps));
      if (f != settingsFocus_) {
        settingsFocus_ = f;
        touch();
      }
      break;
    }
    default:
      break;
  }
}

void App::onGesture(const Gesture& g, uint64_t nowMs) {
  if (g.type == GestureType::None) return;
  if (offlineOpen_) return onOfflineGesture(g, nowMs);
  if (voice_.isOpen()) return onVoiceGesture(g, nowMs);
  if (hasOfflineButton(screen()) && g.type == GestureType::Tap && offlineButtonAt(g.x, g.y)) return openOffline(nowMs);
  switch (screen()) {
    case Screen::WifiSetup:
      if (isBack(g) && portalClosable_) portalCloseRequested_ = true;
      else if (g.type == GestureType::LongPress) openSettings();
      break;
    case Screen::WifiConnecting:
      if (g.type == GestureType::LongPress) {
        portalRequested_ = true;
        log("PORTAL requested");
      }
      break;
    case Screen::Pairing:
      if (g.type == GestureType::LongPress) {
        openSettings();
      } else if (g.type == GestureType::Tap && pairing_.active && pairSecondsLeft(nowMs) == 0) {
        // The user asks for a fresh code once ours has run out locally.
        log("PAIR_ABANDONED");
        pairing_ = Pairing();
        touch();
      }
      break;
    case Screen::Picker: onPickerGesture(g, nowMs); break;
    case Screen::NewGame: onNewGameGesture(g, nowMs); break;
    case Screen::Game: onGameGesture(g, nowMs); break;
    case Screen::Finished: onFinishedGesture(g, nowMs); break;
    case Screen::Settings: onSettingsGesture(g, nowMs); break;
    default: break;
  }
}

void App::onPickerGesture(const Gesture& g, uint64_t nowMs) {
  if (g.type == GestureType::LongPress) return openSettings();
  if (g.type == GestureType::SwipeUp) return onKnob(1, nowMs);
  if (g.type == GestureType::SwipeDown) return onKnob(-1, nowMs);
  if (g.type != GestureType::Tap) return;
  if (pickerFocus_ > (int)games_.size()) {
    // A queued start can be stuck behind lost Wi-Fi or a backoff: it goes on
    // underneath. One already sent is answered or times out soon.
    if (!start_.inFlight) openOffline(nowMs);
    return;
  }
  if (starting()) return;
  if (pickerFocus_ < (int)games_.size()) {
    DeviceGame copy = games_[pickerFocus_];
    openGame(copy.id, &copy, nowMs);
  } else {
    form_.focus = NewGameForm::Players;
    setScreen(Screen::NewGame);
  }
}

void App::onNewGameGesture(const Gesture& g, uint64_t nowMs) {
  if (isBack(g)) return toPicker(nowMs);
  if (g.type != GestureType::Tap || starting()) return;
  int row = formRowAt(g.y);
  if (row < 0) row = (form_.focus + 1) % 4;  // a tap elsewhere moves to the next field
  if (row == NewGameForm::Start) {
    form_.focus = NewGameForm::Start;
    requestStart(startGameBody(form_.players, form_.life, kFormats[form_.formatIndex]), nowMs);
  } else {
    form_.focus = row;
  }
  touch();
}

void App::onGameGesture(const Gesture& g, uint64_t nowMs) {
  if (isBack(g)) return leaveGame(nowMs);
  if (g.type != GestureType::Tap) return;
  const GameSync* s = openSync();
  if (!s || !s->hasGame()) return;
  if (cfg_.mic && voicePrint_ && !s->game().players.empty() && micAt(layout_, (float)g.x, (float)g.y)) {
    if (voiceAvailable()) {
      // A cancelled request can take a moment to let go of its recording.
      if (voice_.requestOut()) return toast("Still cancelling - tap again", nowMs);
      return voice_.open(openGameId_, nowMs);
    }
    if (layout_.centerR > 0) return toast("No Wi-Fi: can't print by voice", nowMs);
    // With 1-2 seats there is no button then, only a seat.
  }
  int seat = hitTest(layout_, (float)g.x, (float)g.y);
  if (seat >= 0 && seat < (int)s->game().players.size()) {
    selected_ = s->game().players[seat].id;
    touch();
  }
}

bool App::voiceAvailable() const {
  if (!cfg_.mic || !voicePrint_ || !paired() || wifi_ != WifiState::Up || screen_ != Screen::Game) return false;
  const GameSync* s = openSync();
  return s && s->hasGame() && !s->game().finished() && !s->game().players.empty();
}

// The game under a voice print is gone or over. Prints already on their way
// don't depend on it, and neither does what is there to be read about them.
void App::closeVoice(const char* why, uint64_t nowMs) {
  VoiceState s = voice_.state();
  if (s == VoiceState::Closed || s == VoiceState::Printing || s == VoiceState::Sent || s == VoiceState::Report) return;
  voice_.close(why);
  if (openGameId_ != 0) toast("Game over - nothing was printed", nowMs);
}

void App::onVoiceGesture(const Gesture& g, uint64_t nowMs) {
  if (g.type == GestureType::Tap && voice_.printOrRetryAt(g.x, g.y)) {
    if (wifi_ != WifiState::Up) return toast("No Wi-Fi - try again in a moment", nowMs);
    if (voice_.state() == VoiceState::Message) {
      if (voice_.requestOut()) return toast("Still cancelling - tap again", nowMs);
      if (!voiceAvailable()) return voice_.close("done");  // the game ended meanwhile
    } else if (voice_.toPrint() == 0) {
      return toast("Nothing to print: every one is at 0", nowMs);
    }
  }
  voice_.onGesture(g, nowMs);
}

void App::onFinishedGesture(const Gesture& g, uint64_t nowMs) {
  if (isBack(g)) {
    openGameId_ = 0;
    return toPicker(nowMs);
  }
  if (g.type != GestureType::Tap || starting()) return;
  if (finishedRematch_) {
    requestStart(rematchBody(openGameId_), nowMs);
  } else {
    openGameId_ = 0;
    toPicker(nowMs);
  }
}

SettingsRow App::settingsRow(int i) const {
  if (i >= (int)SettingsRow::LedBrightness && !cfg_.ledRing) i++;
  return (SettingsRow)i;
}

int& App::setting(SettingsRow r) {
  return r == SettingsRow::ScreenBrightness ? settings_.screenBrightness
         : r == SettingsRow::DimAfter       ? settings_.dimAfter
         : r == SettingsRow::ScreenOff      ? settings_.screenOff
                                            : settings_.ledBrightness;
}

// Saves once per edit, not per detent: flash wears.
void App::finishEdit() {
  if (!editing_) return;
  SettingsRow row = *editing_;
  int v = setting(row);
  editing_.reset();
  if (v != editFrom_) {
    if (row == SettingsRow::ScreenBrightness) {
      storage_.saveScreenBrightness(v);
      log("SCREEN brightness=" + std::to_string(v));
    } else if (row == SettingsRow::DimAfter) {
      storage_.saveDimAfter(v);
      log("DIM after=" + std::to_string(v));
    } else if (row == SettingsRow::ScreenOff) {
      storage_.saveScreenOff(v);
      log("SCREEN off=" + std::to_string(v));
    } else {
      storage_.saveLedBrightness(v);
      log("LED brightness=" + std::to_string(v));
    }
  }
  touch();
}

void App::openSettings() {
  settingsFocus_ = 0;
  if (screen() == Screen::WifiSetup) setupSettings_ = true;
  else screen_ = Screen::Settings;
  touch();
}

void App::leaveSettings() {
  setupSettings_ = false;
  if (screen_ == Screen::Settings) screen_ = paired() ? Screen::Picker : Screen::Pairing;
  touch();
}

void App::onSettingsGesture(const Gesture& g, uint64_t nowMs) {
  if (editing_) {  // a tap or back ends the edit, not the settings
    if (g.type == GestureType::Tap || isBack(g)) finishEdit();
    return;
  }
  if (isBack(g)) return leaveSettings();
  if (g.type != GestureType::Tap) return;
  switch (settingsRow(settingsFocus_)) {
    case SettingsRow::Wifi:
      if (wifi_ != WifiState::Portal) {  // else it is open already, underneath
        portalRequested_ = true;
        log("PORTAL requested");
      }
      leaveSettings();
      break;
    case SettingsRow::ScreenBrightness:
    case SettingsRow::DimAfter:
    case SettingsRow::ScreenOff:
    case SettingsRow::LedBrightness:
      editing_ = settingsRow(settingsFocus_);
      editFrom_ = setting(*editing_);
      editUntil_ = nowMs + cfg_.editMs;
      touch();
      break;
    case SettingsRow::Forget:
      if (paired()) {
        wipeCredential("Pairing forgotten - also remove the device in TCGLense", nowMs);
      } else {
        leaveSettings();
      }
      break;
    case SettingsRow::Back:
      leaveSettings();
      break;
  }
}

// ---- the offline game --------------------------------------------------------------------

bool hasOfflineButton(Screen s) {
  return s == Screen::WifiSetup || s == Screen::WifiConnecting || s == Screen::Pairing;
}

void App::showOffline(Screen s) {
  offlineOpen_ = true;
  offlineScreen_ = s;
  touch();
}

void App::openOffline(uint64_t) {
  offlineMenuFocus_ = 0;
  offlineForm_.focus = OfflineForm::Players;
  showOffline(offline_.exists() ? Screen::OfflineMenu : Screen::OfflineNew);
}

void App::closeOffline(uint64_t) {
  offlineOpen_ = false;
  listStale_ = true;
  touch();
}

void App::startOffline(uint64_t nowMs) {
  offline_.start(offlineForm_.players, offlineForm_.life);
  log("OFFLINE_START seats=" + std::to_string(offline_.seats()) + " life=" + std::to_string(offline_.startingLife()));
  saveOffline(nowMs);
  showOffline(Screen::OfflineGame);
}

// `retry`: from tick(), so only the first failure of a row shows a message.
void App::saveOffline(uint64_t nowMs, bool retry) {
  std::string s = offline_.encode();
  if (s != offlineSaved_) {
    if (!storage_.saveOfflineGame(s)) {
      log("OFFLINE_SAVE_FAILED");
      if (!retry || offlineRetryAtMs_ == 0) toast("Couldn't save the local game", nowMs);
      offlineUnsaved_ = true;
      offlineRetryAtMs_ = nowMs + cfg_.offlineSaveRetryMs;
      return;
    }
    offlineSaved_ = s;
    log("OFFLINE_SAVED lives=" + offline_.lives());
  }
  offlineUnsaved_ = false;
  offlineRetryAtMs_ = 0;
}

void App::onOfflineKnob(int steps, uint64_t nowMs) {
  switch (offlineScreen_) {
    case Screen::OfflineMenu: {
      int f = std::max(0, std::min(kOfflineMenuItems - 1, offlineMenuFocus_ + steps));
      if (f != offlineMenuFocus_) {
        offlineMenuFocus_ = f;
        touch();
      }
      break;
    }
    case Screen::OfflineNew: {
      OfflineForm before = offlineForm_;
      if (offlineForm_.focus == OfflineForm::Players)
        offlineForm_.players = std::max(1, std::min(kMaxSeats, offlineForm_.players + steps));
      else if (offlineForm_.focus == OfflineForm::Life)
        offlineForm_.life = stepLife(offlineForm_.life, steps);
      if (offlineForm_.players != before.players || offlineForm_.life != before.life) touch();
      break;
    }
    case Screen::OfflineReplace:
      if ((steps > 0) != offlineReplaceFocus_) {
        offlineReplaceFocus_ = steps > 0;
        touch();
      }
      break;
    default:
      if (!offline_.turn(steps, nowMs)) break;
      if (!offlineUnsaved_) offlineFirstTurnMs_ = nowMs;
      offlineUnsaved_ = true;
      offlineLastTurnMs_ = nowMs;
      touch();
      break;
  }
}

void App::onOfflineGesture(const Gesture& g, uint64_t nowMs) {
  bool tap = g.type == GestureType::Tap;
  if (!tap && !isBack(g)) return;
  switch (offlineScreen_) {
    case Screen::OfflineMenu: {
      // A row's own tap; anywhere else, the focused row's.
      int row = tap ? tapRowAt(kOfflineMenuRows, g.x, g.y) : -1;
      if (row >= 0) offlineMenuFocus_ = row;
      if (!tap || offlineMenuFocus_ == 2) return closeOffline(nowMs);
      if (offlineMenuFocus_ == 0) {
        log("OFFLINE_RESUME seats=" + std::to_string(offline_.seats()) + " lives=" + offline_.lives());
        return showOffline(Screen::OfflineGame);
      }
      offlineForm_.focus = OfflineForm::Players;
      return showOffline(Screen::OfflineNew);
    }
    case Screen::OfflineNew: {
      if (!tap) return offline_.exists() ? showOffline(Screen::OfflineMenu) : closeOffline(nowMs);
      int row = offlineFormRowAt(g.y);
      if (row < 0) row = (offlineForm_.focus + 1) % 3;  // as on the New-game form
      offlineForm_.focus = row;
      touch();
      if (row != OfflineForm::Start) return;
      if (!offline_.exists()) return startOffline(nowMs);
      offlineReplaceFocus_ = false;
      return showOffline(Screen::OfflineReplace);
    }
    case Screen::OfflineReplace: {
      // Only a tap on "Delete" while it has the focus gives up the saved game.
      int row = tap ? tapRowAt(kOfflineReplaceRows, g.x, g.y) : 0;
      if (row < 0) return;
      if (row == 0) return showOffline(Screen::OfflineNew);
      if (offlineReplaceFocus_) return startOffline(nowMs);
      offlineReplaceFocus_ = true;
      return touch();
    }
    default:
      if (!tap) {
        saveOffline(nowMs);
        return closeOffline(nowMs);
      }
      if (offline_.select(hitTest(layoutFor(offline_.seats()), (float)g.x, (float)g.y))) touch();
      return;
  }
}

}  // namespace tcgd
