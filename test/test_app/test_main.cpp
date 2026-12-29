// Host tests: the App state machine driven through its request/response
// interface - pairing, the picker, the game screen, the long poll and every
// error path of the device contract.
#include <unity.h>

#include <string>
#include <vector>

#include "app.h"
#include "canvas.h"
#include "feedback.h"
#include "fixtures.h"
#include "url.h"

using namespace tcgd;

void setUp() {}
void tearDown() {}

namespace {

const std::string kServer = "https://t.example";
const std::string kToken = "tcgd_" + std::string(64, 'b');

struct Rig {
  FakeStorage storage;
  FakeRng rng;
  std::vector<std::string> logs;
  int clearsAtUnauthorized = -1;  // storage.clears when UNAUTHORIZED was logged
  App app;
  uint64_t now = 1000;
  static AppConfig config(bool ring) {
    AppConfig c;
    c.ledRing = ring;
    return c;
  }
  Rig(bool paired = true, bool ring = false, int led = kLedBrightnessDefault,
      int screen = kScreenBrightnessDefault, int dim = kDimAfterDefault,
      int off = kScreenOffDefault, WifiState wifi = WifiState::Up)
      : app(config(ring), storage, rng, [this](const std::string& s) {
          logs.push_back(s);
          if (s.compare(0, 12, "UNAUTHORIZED") == 0) clearsAtUnauthorized = storage.clears;
        }) {
    StoredSettings s;
    s.server = kServer;
    s.ledBrightness = led;
    s.screenBrightness = screen;
    s.dimAfter = dim;
    s.screenOff = off;
    if (paired) {
      s.token = kToken;
      s.tokenServer = kServer;
      s.deviceId = 12;
      s.deviceName = "Kitchen table";
    }
    app.begin(s, now);
    app.setWifi(wifi, now);
  }
  bool next(Channel ch, HttpRequest& r) {
    uint32_t t;
    return app.nextRequest(ch, now, r, t);
  }
  HttpRequest expect(Channel ch, const char* method, const std::string& path) {
    HttpRequest r;
    bool ok = next(ch, r);
    TEST_ASSERT_TRUE_MESSAGE(ok, ("no request, expected " + path).c_str());
    TEST_ASSERT_EQUAL_STRING(method, r.method);
    TEST_ASSERT_EQUAL_STRING(path.c_str(), r.path.c_str());
    return r;
  }
  void answer(Channel ch, int status, const std::string& body = "", uint32_t retryAfter = 0) {
    app.onResponse(ch, resp(status, body, retryAfter), now);
  }
  void tick(uint64_t ms) {
    now += ms;
    app.tick(now);
  }
  bool logged(const std::string& prefix) const {
    for (const auto& l : logs)
      if (l.compare(0, prefix.size(), prefix) == 0) return true;
    return false;
  }
  void tap(int x, int y) {
    Gesture g;
    g.type = GestureType::Tap;
    g.x = x;
    g.y = y;
    app.onGesture(g, now);
  }
  void gesture(GestureType t) {
    Gesture g;
    g.type = t;
    g.x = 180;
    g.y = 180;
    app.onGesture(g, now);
  }
  // Paired, picker listed with one 4-seat game, game opened.
  void openGame42() {
    expect(Channel::Main, "GET", "/games?limit=12");
    answer(Channel::Main, 200, "{\"games\":[" + gameJson(42, "v1", {40, 40, 40, 40}) + "]}");
    TEST_ASSERT_TRUE(app.screen() == Screen::Picker);
    tap(180, 180);
    TEST_ASSERT_TRUE(app.screen() == Screen::Game);
    TEST_ASSERT_EQUAL(42, (int)app.openGameId());
  }
};

}  // namespace

void test_pairing_flow() {
  Rig r(false);
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Pairing);
  HttpRequest q = r.expect(Channel::Main, "POST", "/pair");
  TEST_ASSERT_EQUAL_STRING("", q.bearer.c_str());
  TEST_ASSERT_TRUE(q.body.find("\"model\":\"jc3636k718c\"") != std::string::npos);
  HttpRequest none;
  TEST_ASSERT_FALSE(r.next(Channel::Main, none));  // one outstanding per channel
  TEST_ASSERT_FALSE(r.next(Channel::Poll, none));  // never polls unpaired
  r.answer(Channel::Main, 200, pairJson());
  TEST_ASSERT_TRUE(r.app.havePairing());
  TEST_ASSERT_TRUE(r.logged("PAIR code=ABCD-EFGH url=https://t.example/life-devices/pair?code=ABCD-EFGH"));
  TEST_ASSERT_FALSE(r.next(Channel::Main, none));  // waits `interval`
  r.tick(5000);
  q = r.expect(Channel::Main, "POST", "/token");
  TEST_ASSERT_TRUE(q.body.find(std::string(64, 'a')) != std::string::npos);
  r.answer(Channel::Main, 200, "{\"status\":\"pending\"}");
  // Past our own countdown we keep polling: only the server's 401 ends it.
  r.tick(601000);
  TEST_ASSERT_EQUAL(0, r.app.pairSecondsLeft(r.now));
  r.expect(Channel::Main, "POST", "/token");
  r.answer(Channel::Main, 200, approvedJson());
  TEST_ASSERT_EQUAL(1, r.storage.saves);
  TEST_ASSERT_EQUAL_STRING(kToken.c_str(), r.storage.token.c_str());
  TEST_ASSERT_EQUAL_STRING(kServer.c_str(), r.storage.server.c_str());
  TEST_ASSERT_EQUAL(12, (int)r.storage.id);
  TEST_ASSERT_TRUE(r.app.paired());
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Picker);
  q = r.expect(Channel::Main, "GET", "/games?limit=12");
  TEST_ASSERT_EQUAL_STRING(kToken.c_str(), q.bearer.c_str());
}

void test_pairing_401_restarts_and_tap_abandons() {
  Rig r(false);
  r.expect(Channel::Main, "POST", "/pair");
  r.answer(Channel::Main, 200, pairJson());
  r.tick(5000);
  r.expect(Channel::Main, "POST", "/token");
  r.answer(Channel::Main, 401, "{\"error\":\"gone\"}");
  TEST_ASSERT_FALSE(r.app.havePairing());
  r.expect(Channel::Main, "POST", "/pair");
  r.answer(Channel::Main, 200, pairJson("WXYZ-2345"));
  // Tapping while the code is live does nothing; after the local countdown it
  // abandons the code for a fresh one.
  r.tap(180, 180);
  TEST_ASSERT_TRUE(r.app.havePairing());
  r.tick(600000);
  r.tap(180, 180);
  TEST_ASSERT_FALSE(r.app.havePairing());
  r.expect(Channel::Main, "POST", "/pair");
}

void test_pairing_errors_back_off() {
  Rig r(false);
  r.expect(Channel::Main, "POST", "/pair");
  r.answer(Channel::Main, 503);
  TEST_ASSERT_TRUE(r.app.backingOff(r.now));
  HttpRequest q;
  TEST_ASSERT_FALSE(r.next(Channel::Main, q));
  r.tick(2000);  // 2 s base, equal jitter => <= 2 s
  r.expect(Channel::Main, "POST", "/pair");
  r.answer(Channel::Main, 429, "", 7);
  r.tick(6000);
  TEST_ASSERT_FALSE(r.next(Channel::Main, q));
  r.tick(1000);
  r.expect(Channel::Main, "POST", "/pair");
  r.answer(Channel::Main, 200, pairJson());
  TEST_ASSERT_FALSE(r.app.backingOff(r.now));
}

void test_token_for_other_server_means_pairing() {
  FakeStorage st;
  FakeRng rng;
  App app(AppConfig(), st, rng);
  StoredSettings s;
  s.server = "https://other.example";
  s.token = kToken;
  s.tokenServer = kServer;
  app.begin(s, 0);
  app.setWifi(WifiState::Up, 0);
  TEST_ASSERT_FALSE(app.paired());
  TEST_ASSERT_TRUE(app.screen() == Screen::Pairing);
  // And a server change from the portal un-pairs too.
  Rig r;
  TEST_ASSERT_TRUE(r.app.paired());
  r.app.setServer("https://new.example", r.now);
  TEST_ASSERT_FALSE(r.app.paired());
  r.expect(Channel::Main, "POST", "/pair");
}

void test_request_carries_its_server_across_a_switch() {
  const std::string kNew = "https://new.example";
  Rig r;
  r.openGame42();
  // Both channels have a request for the old server under way at the switch:
  // they name that server, so its token can't end up at the new one.
  HttpRequest poll = r.expect(Channel::Poll, "GET", "/games/42?since=v1&wait=25");
  r.app.onKnob(-1, r.now);
  r.tick(700);
  HttpRequest write = r.expect(Channel::Main, "POST", "/games/42/players/101/life");
  r.app.setServer(kNew, r.now);
  for (const HttpRequest& q : {poll, write}) {
    TEST_ASSERT_EQUAL_STRING(kServer.c_str(), q.server.c_str());
    TEST_ASSERT_EQUAL_STRING(kToken.c_str(), q.bearer.c_str());
  }
  // With nothing to send, the transport still learns to drop the old server.
  HttpRequest idle;
  TEST_ASSERT_FALSE(r.next(Channel::Poll, idle));
  TEST_ASSERT_EQUAL_STRING(kNew.c_str(), idle.server.c_str());
  // The late answers do nothing - not even a 401 or a pairing code.
  r.answer(Channel::Poll, 401);
  r.answer(Channel::Main, 200, lifeOk(gameJson(42, "v2", {39, 40, 40, 40})));
  TEST_ASSERT_EQUAL(0, (int)r.app.openGameId());
  TEST_ASSERT_EQUAL(0, r.storage.clears);
  HttpRequest pair = r.expect(Channel::Main, "POST", "/pair");
  TEST_ASSERT_EQUAL_STRING(kNew.c_str(), pair.server.c_str());
  TEST_ASSERT_EQUAL_STRING("", pair.bearer.c_str());
  // Switching back while that is under way: the new server's code is dropped.
  r.app.setServer(kServer, r.now);
  r.answer(Channel::Main, 200, pairJson());
  TEST_ASSERT_FALSE(r.app.havePairing());
  TEST_ASSERT_EQUAL_STRING(kServer.c_str(), r.expect(Channel::Main, "POST", "/pair").server.c_str());
}

void test_rejected_server_is_shown_until_corrected() {
  Rig r;
  r.app.setWifi(WifiState::Portal, r.now);
  r.app.serverRejected("URL has no host", r.now);
  TEST_ASSERT_EQUAL_STRING("URL has no host", r.app.serverError().c_str());
  r.tick(60000);
  TEST_ASSERT_EQUAL_STRING("URL has no host", r.app.serverError().c_str());
  r.app.setServer(kServer, r.now);  // corrected, even to the same server
  TEST_ASSERT_EQUAL_STRING("", r.app.serverError().c_str());
  r.app.serverRejected("bad port", r.now);
  r.app.setWifi(WifiState::Up, r.now);
  TEST_ASSERT_EQUAL_STRING("", r.app.serverError().c_str());
  // Saved together with a Wi-Fi that joined: a short message, nothing left over.
  r.app.serverRejected("bad port", r.now);
  TEST_ASSERT_EQUAL_STRING("Server not changed", r.app.message(r.now).c_str());
  TEST_ASSERT_EQUAL_STRING("", r.app.serverError().c_str());
  TEST_ASSERT_TRUE(r.app.paired());
}

void test_wifi_screens_and_no_requests_offline() {
  FakeStorage st;
  FakeRng rng;
  App app(AppConfig(), st, rng);
  StoredSettings s;
  s.server = kServer;
  app.begin(s, 0);
  TEST_ASSERT_TRUE(app.screen() == Screen::WifiConnecting);
  Gesture hold;
  hold.type = GestureType::Tap;
  app.onGesture(hold, 0);
  TEST_ASSERT_FALSE(app.takePortalRequest());
  hold.type = GestureType::LongPress;  // no need to wait for it to fail
  app.onGesture(hold, 0);
  TEST_ASSERT_TRUE(app.takePortalRequest());
  app.setWifi(WifiState::Portal, 0);
  TEST_ASSERT_TRUE(app.screen() == Screen::WifiSetup);
  HttpRequest q;
  uint32_t t;
  TEST_ASSERT_FALSE(app.nextRequest(Channel::Main, 0, q, t));
  app.setWifi(WifiState::Up, 0);
  TEST_ASSERT_TRUE(app.screen() == Screen::Pairing);
  TEST_ASSERT_TRUE(app.nextRequest(Channel::Main, 0, q, t));
}

void test_open_game_turn_write_and_poll() {
  Rig r;
  r.openGame42();
  // Opened from the list's data: no read needed, the poll starts at once.
  HttpRequest p = r.expect(Channel::Poll, "GET", "/games/42?since=v1&wait=25");
  TEST_ASSERT_EQUAL_STRING(kToken.c_str(), p.bearer.c_str());
  // Tap seat 3 (wedge centred at 6 o'clock + 2*90 = 12 o'clock -> top).
  r.tap(180, 40);
  TEST_ASSERT_EQUAL(103, (int)r.app.selectedPlayer());
  r.app.onKnob(-1, r.now);
  r.app.onKnob(-1, r.now + 100);
  TEST_ASSERT_EQUAL(38, r.app.openSync()->displayLife(2));
  HttpRequest q;
  TEST_ASSERT_FALSE(r.next(Channel::Main, q));  // still coalescing
  r.tick(800);
  q = r.expect(Channel::Main, "POST", "/games/42/players/103/life");
  TEST_ASSERT_TRUE(q.body.find("\"delta\":-2") != std::string::npos);
  // The write's answer is adopted; the outstanding poll is now stale.
  r.answer(Channel::Main, 200, lifeOk(gameJson(42, "v2", {40, 40, 38, 40})));
  TEST_ASSERT_TRUE(r.logged("WRITE game=42 player=103 delta=-2"));
  r.answer(Channel::Poll, 200, "{\"changed\":true,\"game\":" + gameJson(42, "v1b", {40, 40, 40, 40}) + "}");
  TEST_ASSERT_TRUE(r.logged("POLL_STALE game=42"));
  TEST_ASSERT_EQUAL(38, r.app.openSync()->displayLife(2));
  // Next poll carries the write's version, immediately.
  r.expect(Channel::Poll, "GET", "/games/42?since=v2&wait=25");
  // A change made elsewhere arrives through the poll.
  r.answer(Channel::Poll, 200, "{\"changed\":true,\"game\":" + gameJson(42, "v3", {35, 40, 38, 40}) + "}");
  TEST_ASSERT_EQUAL(35, r.app.openSync()->displayLife(0));
  r.expect(Channel::Poll, "GET", "/games/42?since=v3&wait=25");
  r.answer(Channel::Poll, 200, "{\"changed\":false,\"game\":null}");
  r.expect(Channel::Poll, "GET", "/games/42?since=v3&wait=25");
}

void test_writes_are_spaced_and_main_is_separate_from_poll() {
  Rig r;
  r.openGame42();
  r.expect(Channel::Poll, "GET", "/games/42?since=v1&wait=25");  // left outstanding
  r.app.onKnob(1, r.now);
  r.tap(330, 180);  // seat 2 (9 o'clock + ... ) whichever: a different seat
  long long second = r.app.selectedPlayer();
  TEST_ASSERT_TRUE(second != 101);
  r.app.onKnob(1, r.now);
  r.tick(800);
  HttpRequest a = r.expect(Channel::Main, "POST", "/games/42/players/101/life");
  r.answer(Channel::Main, 503);
  r.tick(2000);
  HttpRequest b;
  TEST_ASSERT_TRUE(r.next(Channel::Main, b));
  TEST_ASSERT_TRUE(b.path.find("/life") != std::string::npos);
  r.answer(Channel::Main, 200, lifeOk(gameJson(42, "v2", {41, 40, 40, 40})));
  HttpRequest c;
  TEST_ASSERT_FALSE(r.next(Channel::Main, c));  // 250 ms spacing
  r.tick(250);
  TEST_ASSERT_TRUE(r.next(Channel::Main, c));
  TEST_ASSERT_TRUE(c.path.find("/life") != std::string::npos);
  TEST_ASSERT_TRUE(c.path != b.path || c.body == a.body);
}

void test_finished_by_poll_and_409() {
  Rig r;
  r.openGame42();
  r.expect(Channel::Poll, "GET", "/games/42?since=v1&wait=25");
  r.app.onKnob(-3, r.now);
  r.tick(800);
  r.expect(Channel::Main, "POST", "/games/42/players/101/life");
  r.answer(Channel::Main, 409, "{\"error\":\"finished\",\"code\":\"game_finished\"}");
  TEST_ASSERT_TRUE(r.logged("DROPPED kind=game game=42 player=101 delta=-3 code=game_finished"));
  // 409: re-read the game (on the main connection).
  r.expect(Channel::Main, "GET", "/games/42?wait=0");
  r.answer(Channel::Main, 200,
           "{\"changed\":true,\"game\":" + gameJson(42, "v9", {0, 12, 3, 40}, "finished",
                                                    {"loss", "loss", "loss", "win"}) + "}");
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Finished);
  TEST_ASSERT_TRUE(r.logged("FINISHED game=42 results=loss,loss,loss,win"));
  HttpRequest q;
  r.answer(Channel::Poll, 200, "{\"changed\":false,\"game\":null}");
  TEST_ASSERT_FALSE(r.next(Channel::Poll, q));  // a finished game is never polled
  // Knob picks "Rematch", tap starts it.
  r.app.onKnob(1, r.now);
  r.tap(180, 180);
  q = r.expect(Channel::Main, "POST", "/games");
  TEST_ASSERT_EQUAL_STRING("{\"from_game_id\":42}", q.body.c_str());
  r.answer(Channel::Main, 201, "{\"game\":" + gameJson(43, "n1", {40, 40, 40, 40}) + "}");
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Game);
  TEST_ASSERT_EQUAL(43, (int)r.app.openGameId());
}

void test_game_deleted_404() {
  Rig r;
  r.openGame42();
  r.expect(Channel::Poll, "GET", "/games/42?since=v1&wait=25");
  r.answer(Channel::Poll, 404, "{\"error\":\"not found\"}");
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Picker);
  TEST_ASSERT_EQUAL_STRING("That game was deleted", r.app.message(r.now).c_str());
  TEST_ASSERT_TRUE(r.logged("GAME_GONE game=42"));
  r.expect(Channel::Main, "GET", "/games?limit=12");
}

void test_write_404_rereads_then_gone() {
  Rig r;
  r.openGame42();
  r.app.onKnob(2, r.now);
  r.tick(800);
  r.expect(Channel::Main, "POST", "/games/42/players/101/life");
  r.answer(Channel::Main, 404);
  r.expect(Channel::Main, "GET", "/games/42?wait=0");
  r.answer(Channel::Main, 404);
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Picker);
}

void test_401_anywhere_wipes_and_repairs() {
  for (int where = 0; where < 3; where++) {
    Rig r;
    r.openGame42();
    r.app.onKnob(2, r.now);
    r.tick(800);
    if (where == 0) {
      r.expect(Channel::Poll, "GET", "/games/42?since=v1&wait=25");
      r.answer(Channel::Poll, 401);
    } else if (where == 1) {
      r.expect(Channel::Main, "POST", "/games/42/players/101/life");
      r.answer(Channel::Main, 401);
    } else {
      r.gesture(GestureType::LongPress);  // back to the picker; the change keeps draining
      TEST_ASSERT_TRUE(r.app.screen() == Screen::Picker);
      r.expect(Channel::Main, "POST", "/games/42/players/101/life");
      r.answer(Channel::Main, 503);
      r.tick(2000);
      r.expect(Channel::Main, "POST", "/games/42/players/101/life");  // writes go before the list
      r.answer(Channel::Main, 200, lifeOk(gameJson(42, "v2", {42, 40, 40, 40})));
      r.expect(Channel::Main, "GET", "/games?limit=12");
      r.answer(Channel::Main, 401);
    }
    TEST_ASSERT_EQUAL(1, r.storage.clears);
    TEST_ASSERT_FALSE(r.app.paired());
    TEST_ASSERT_EQUAL(0, (int)r.app.unsentChanges());
    TEST_ASSERT_TRUE(r.app.screen() == Screen::Pairing);
    TEST_ASSERT_TRUE(r.logged("UNAUTHORIZED"));
    TEST_ASSERT_EQUAL(1, r.clearsAtUnauthorized);  // already cleared when the line appears
    r.tick(1);
    r.expect(Channel::Main, "POST", "/pair");
  }
}

void test_answer_from_old_credential_is_ignored() {
  Rig r;
  r.openGame42();
  r.expect(Channel::Poll, "GET", "/games/42?since=v1&wait=25");
  r.app.onKnob(1, r.now);
  r.tick(800);
  r.expect(Channel::Main, "POST", "/games/42/players/101/life");
  r.answer(Channel::Main, 401);
  size_t n = r.logs.size();
  r.answer(Channel::Poll, 200, "{\"changed\":true,\"game\":" + gameJson(42, "v5", {1, 1, 1, 1}) + "}");
  TEST_ASSERT_EQUAL((int)n, (int)r.logs.size());
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Pairing);
}

namespace {
// Seat 1's total on screen and the ring's flashes, as src/main.cpp drives it.
struct Watch {
  Rig& r;
  RingLogic ring;
  std::vector<int> shown;
  int red = 0, green = 0;
  LedColor prev;
  explicit Watch(Rig& rig) : r(rig) { look(); }
  void look() {
    RingInput in;
    in.allowed = in.inGame = true;
    in.seatColor = rgb565(0, 0, 255);
    in.gameId = 42;
    in.seatId = 101;
    in.life = r.app.openSync()->displayLife(0);
    if (shown.empty() || shown.back() != in.life) shown.push_back(in.life);
    LedColor px;
    ring.update(in, r.now, &px, 1);
    if (!(px == prev)) {
      red += px == LedColor{255, 0, 0};
      green += px == LedColor{0, 255, 0};
    }
    prev = px;
  }
  void run(uint64_t ms) {
    for (uint64_t t = 0; t < ms; t += 10) {
      r.tick(10);
      look();
    }
  }
};
std::string changed(const std::string& game) { return "{\"changed\":true,\"game\":" + game + "}"; }
const char* kPollV1 = "/games/42?since=v1&wait=25";
const char* kPollV2 = "/games/42?since=v2&wait=25";
const char* kLifePath = "/games/42/players/101/life";
}  // namespace

// The long poll can report our own write before the write's answer is here.
void test_poll_before_write_answer_does_not_jump() {
  for (int d : {1, -1})
    for (bool lost : {false, true}) {
      std::string m = "delta " + std::to_string(d) + (lost ? ", answer lost" : "");
      Rig r;
      r.openGame42();
      Watch w(r);
      r.expect(Channel::Poll, "GET", kPollV1);
      r.app.onKnob(d, r.now);
      w.run(800);
      HttpRequest first = r.expect(Channel::Main, "POST", kLifePath);
      // Seat 2 also lost 3 in the app: that shows at once.
      std::string game = gameJson(42, "v2", {40 + d, 37, 40, 40});
      r.answer(Channel::Poll, 200, changed(game));
      w.look();
      TEST_ASSERT_EQUAL_MESSAGE(37, r.app.openSync()->displayLife(1), m.c_str());
      // The next poll waits for something newer: no loop.
      r.expect(Channel::Poll, "GET", kPollV2);
      w.run(1000);
      if (lost) {
        r.answer(Channel::Main, -1);
        w.run(5000);
        TEST_ASSERT_EQUAL_STRING(first.body.c_str(), r.expect(Channel::Main, "POST", kLifePath).body.c_str());
      }
      r.answer(Channel::Main, 200, lifeOk(game, lost));
      w.run(1000);
      TEST_ASSERT_EQUAL_MESSAGE(2, w.shown.size(), m.c_str());  // 40, then 40 + d
      TEST_ASSERT_EQUAL_MESSAGE(40 + d, w.shown.back(), m.c_str());
      TEST_ASSERT_EQUAL_MESSAGE(d > 0, w.green, m.c_str());
      TEST_ASSERT_EQUAL_MESSAGE(d < 0, w.red, m.c_str());
      TEST_ASSERT_EQUAL(0, (int)r.app.unsentChanges());
      // And the seat follows the app again.
      r.answer(Channel::Poll, 200, changed(gameJson(42, "v3", {12, 37, 40, 40})));
      if (r.app.openSync()->displayLife(0) != 12) {  // sent before the write's answer: asked again
        r.expect(Channel::Poll, "GET", kPollV2);
        r.answer(Channel::Poll, 200, changed(gameJson(42, "v3", {12, 37, 40, 40})));
      }
      TEST_ASSERT_EQUAL_MESSAGE(12, r.app.openSync()->displayLife(0), m.c_str());
      r.expect(Channel::Poll, "GET", "/games/42?since=v3&wait=25");
    }
}

// However the write ends, the seat catches up with an app-side change that was
// held back meanwhile, and polling goes on.
void test_held_seat_catches_up_however_the_write_ends() {
  enum End { Applied, NoGame, Rejected, Conflict, NotFound, Expired, Reopened };
  for (int end = Applied; end <= Reopened; end++) {
    std::string m = "end " + std::to_string(end);
    Rig r;
    r.openGame42();
    r.expect(Channel::Poll, "GET", kPollV1);
    r.app.onKnob(1, r.now);
    r.tick(800);
    r.expect(Channel::Main, "POST", kLifePath);
    // Our +1 and an app-side -10 on the same seat.
    std::string game = gameJson(42, "v2", {31, 40, 40, 40});
    r.answer(Channel::Poll, 200, changed(game));
    TEST_ASSERT_EQUAL_MESSAGE(41, r.app.openSync()->displayLife(0), m.c_str());
    HttpRequest q;
    if (end == Applied) r.answer(Channel::Main, 200, lifeOk(game));
    if (end == NoGame) {
      r.answer(Channel::Main, 200, "{}");
      TEST_ASSERT_EQUAL(41, r.app.openSync()->displayLife(0));  // it did apply
    }
    if (end == Rejected) r.answer(Channel::Main, 422, "{\"error\":\"x\"}");
    if (end == Conflict) r.answer(Channel::Main, 409, "{\"error\":\"x\"}");
    if (end == NotFound) r.answer(Channel::Main, 404);
    if (end == Expired) {
      r.answer(Channel::Main, -1);
      r.app.setWifi(WifiState::Connecting, r.now);
      r.tick(kDropUnsentAfterMs);
      r.app.setWifi(WifiState::Up, r.now);
    }
    if (end == Reopened) {
      r.answer(Channel::Main, -1);
      r.gesture(GestureType::LongPress);
      r.tap(180, 180);
      TEST_ASSERT_TRUE(r.app.screen() == Screen::Game);
      TEST_ASSERT_EQUAL(41, r.app.openSync()->displayLife(0));
      r.tick(5000);
      r.expect(Channel::Main, "GET", "/games/42?wait=0");
      r.answer(Channel::Main, 200, changed(game));
      TEST_ASSERT_EQUAL(41, r.app.openSync()->displayLife(0));  // still unanswered
      r.expect(Channel::Main, "POST", kLifePath);
      r.answer(Channel::Main, 200, lifeOk(game, true));
    } else if (end != Applied) {
      r.expect(Channel::Main, "GET", "/games/42?wait=0");
      r.answer(Channel::Main, 200, changed(game));
    }
    TEST_ASSERT_EQUAL_MESSAGE(31, r.app.openSync()->displayLife(0), m.c_str());
    r.expect(Channel::Poll, "GET", kPollV2);
  }
}

// A poll sent after the write can be answered first, with a newer game. The
// write's answer then settles the change but not the game.
void test_overtaken_write_answer_keeps_finished_game() {
  Rig r;
  r.openGame42();
  r.expect(Channel::Poll, "GET", kPollV1);
  r.app.onKnob(1, r.now);
  r.tick(800);
  r.expect(Channel::Main, "POST", kLifePath);
  r.answer(Channel::Poll, 200, changed(gameJson(42, "v3", {41, 0, 0, 0}, "finished", {"win", "loss", "loss", "loss"})));
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Finished);
  r.answer(Channel::Main, 200, lifeOk(gameJson(42, "v2", {41, 40, 40, 40})));
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Finished);
  TEST_ASSERT_TRUE(r.app.openSync()->game().finished());
  TEST_ASSERT_TRUE(r.app.openSync()->game().players[0].result == SeatResult::Win);
  TEST_ASSERT_EQUAL(0, r.app.openSync()->displayLife(1));
  r.tick(5000);
  HttpRequest q;
  TEST_ASSERT_FALSE(r.next(Channel::Main, q));
  TEST_ASSERT_FALSE(r.next(Channel::Poll, q));
}

void test_overtaken_write_answer_keeps_new_seat() {
  Rig r;
  r.openGame42();
  r.expect(Channel::Poll, "GET", kPollV1);
  r.app.onKnob(1, r.now);
  r.tick(800);
  r.expect(Channel::Main, "POST", kLifePath);
  std::string now5 = gameJson(42, "v3", {41, 40, 40, 40, 40});
  r.answer(Channel::Poll, 200, changed(now5));  // seat 105 added in the app
  const SeatRegion& seat = r.app.layout().regions[4];
  r.tap((int)seat.labelX, (int)seat.labelY);
  TEST_ASSERT_EQUAL(105, (int)r.app.selectedPlayer());
  r.app.onKnob(-4, r.now);
  r.answer(Channel::Main, 200, lifeOk(gameJson(42, "v2", {41, 40, 40, 40})));
  TEST_ASSERT_EQUAL(5, (int)r.app.openSync()->game().players.size());
  TEST_ASSERT_EQUAL(105, (int)r.app.selectedPlayer());
  TEST_ASSERT_EQUAL(41, r.app.openSync()->displayLife(0));
  TEST_ASSERT_EQUAL(36, r.app.openSync()->displayLife(4));
  TEST_ASSERT_FALSE(r.logged("DROPPED"));
  r.expect(Channel::Main, "GET", "/games/42?wait=0");
  r.answer(Channel::Main, 200, changed(now5));
  r.tick(800);
  HttpRequest q = r.expect(Channel::Main, "POST", "/games/42/players/105/life");
  TEST_ASSERT_TRUE(q.body.find("\"delta\":-4") != std::string::npos);
}

void test_overtaken_write_answer_does_not_flash_or_loop() {
  Rig r;
  r.openGame42();
  Watch w(r);
  // Three writes in a row, each overtaken by a poll that has the write and an
  // app-side -1 on seat 2.
  int version = 1;
  for (int i = 1; i <= 3; i++) {
    r.expect(Channel::Poll, "GET", "/games/42?since=v" + std::to_string(version) + "&wait=25");
    r.app.onKnob(1, r.now);
    w.run(1000);
    r.expect(Channel::Main, "POST", kLifePath);
    std::string older = gameJson(42, "v" + std::to_string(version + 1), {40 + i, 41 - i, 40, 40});
    std::string newer = gameJson(42, "v" + std::to_string(version + 2), {40 + i, 40 - i, 40, 40});
    version += 2;
    r.answer(Channel::Poll, 200, changed(newer));
    w.look();
    r.expect(Channel::Poll, "GET", "/games/42?since=v" + std::to_string(version) + "&wait=25");
    r.answer(Channel::Main, 200, lifeOk(older));
    w.look();
    TEST_ASSERT_EQUAL(40 - i, r.app.openSync()->displayLife(1));
    r.expect(Channel::Main, "GET", "/games/42?wait=0");  // one re-read, even if the parked poll ends now
    r.answer(Channel::Poll, 200, "{\"changed\":false,\"game\":null}");
    r.answer(Channel::Main, 200, changed(newer));
    w.run(1000);
    HttpRequest q;
    TEST_ASSERT_FALSE(r.next(Channel::Main, q));
  }
  TEST_ASSERT_EQUAL(4, (int)w.shown.size());  // 40, 41, 42, 43
  TEST_ASSERT_EQUAL(43, w.shown.back());
  TEST_ASSERT_EQUAL(0, w.red);
  TEST_ASSERT_EQUAL(3, w.green);
}

// A poll answered before the write landed, but arriving after the change was
// settled without a readable game, must not take the change back.
void test_old_poll_after_settled_write_is_dropped() {
  Rig r;
  r.openGame42();
  Watch w(r);
  r.expect(Channel::Poll, "GET", kPollV1);
  r.app.onKnob(1, r.now);
  w.run(800);
  r.expect(Channel::Main, "POST", kLifePath);
  r.answer(Channel::Main, 200, "{}");
  r.answer(Channel::Poll, 200, changed(gameJson(42, "v2", {40, 37, 40, 40})));
  w.look();
  r.expect(Channel::Main, "GET", "/games/42?wait=0");
  r.answer(Channel::Main, 200, changed(gameJson(42, "v3", {41, 37, 40, 40})));
  w.run(1000);
  TEST_ASSERT_EQUAL(2, (int)w.shown.size());  // 40, 41
  TEST_ASSERT_EQUAL(0, w.red);
  TEST_ASSERT_EQUAL(37, r.app.openSync()->displayLife(1));
}

// The same for a re-read that a poll sent earlier overtakes.
void test_overtaken_read_is_repeated_once() {
  for (bool finished : {false, true}) {
    Rig r;
    r.openGame42();
    r.expect(Channel::Poll, "GET", kPollV1);
    r.app.onKnob(1, r.now);
    r.tick(800);
    r.expect(Channel::Main, "POST", kLifePath);
    r.answer(Channel::Main, 422, "{\"error\":\"x\"}");
    r.expect(Channel::Main, "GET", "/games/42?wait=0");
    std::string newer = gameJson(42, "v3", {40, 30, 40, 40}, finished ? "finished" : "active");
    r.answer(Channel::Poll, 200, changed(newer));
    r.answer(Channel::Main, 200, changed(gameJson(42, "v2", {40, 35, 40, 40})));
    TEST_ASSERT_EQUAL(30, r.app.openSync()->displayLife(1));
    HttpRequest q;
    if (finished) {
      TEST_ASSERT_TRUE(r.app.screen() == Screen::Finished);
      TEST_ASSERT_TRUE(r.app.openSync()->game().finished());
      TEST_ASSERT_FALSE(r.next(Channel::Main, q));
      continue;
    }
    TEST_ASSERT_FALSE(r.next(Channel::Poll, q));
    r.expect(Channel::Main, "GET", "/games/42?wait=0");
    r.answer(Channel::Main, 200, changed(newer));
    TEST_ASSERT_FALSE(r.next(Channel::Main, q));
    r.expect(Channel::Poll, "GET", "/games/42?since=v3&wait=25");
  }
}

// Writes failing for a long time don't hide the rest of the game, or its end.
void test_poll_during_write_backoff() {
  Rig r;
  r.openGame42();
  std::string version = "v1";
  r.app.onKnob(1, r.now);
  r.tick(800);
  for (int i = 2; i < 12; i++) {
    r.expect(Channel::Poll, "GET", "/games/42?since=" + version + "&wait=25");
    HttpRequest q;
    if (r.next(Channel::Main, q)) r.answer(Channel::Main, 503);
    version = "v" + std::to_string(i);
    r.answer(Channel::Poll, 200, changed(gameJson(42, version, {41, 40 - i, 40, 40})));
    TEST_ASSERT_EQUAL(41, r.app.openSync()->displayLife(0));
    TEST_ASSERT_EQUAL(40 - i, r.app.openSync()->displayLife(1));
    r.tick(30000);
  }
  r.expect(Channel::Poll, "GET", "/games/42?since=" + version + "&wait=25");
  r.answer(Channel::Poll, 200, changed(gameJson(42, "v99", {41, 0, 0, 0}, "finished", {"win", "loss", "loss", "loss"})));
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Finished);
  TEST_ASSERT_EQUAL(41, r.app.openSync()->displayLife(0));
  TEST_ASSERT_EQUAL(0, (int)r.app.unsentChanges());
}

void test_offline_buffers_and_replays() {
  Rig r;
  r.openGame42();
  r.app.setWifi(WifiState::Connecting, r.now);
  for (int i = 0; i < 5; i++) r.app.onKnob(-1, r.now + i * 100);
  r.tick(1500);
  for (int i = 0; i < 3; i++) r.app.onKnob(-1, r.now + i * 100);
  r.tick(1000);
  HttpRequest q;
  TEST_ASSERT_FALSE(r.next(Channel::Main, q));
  TEST_ASSERT_FALSE(r.next(Channel::Poll, q));
  TEST_ASSERT_EQUAL(32, r.app.openSync()->displayLife(0));
  TEST_ASSERT_EQUAL(1, (int)r.app.unsentChanges());
  r.app.setWifi(WifiState::Up, r.now);
  q = r.expect(Channel::Main, "POST", "/games/42/players/101/life");
  TEST_ASSERT_TRUE(q.body.find("\"delta\":-5") != std::string::npos);
  // Meanwhile someone else took 10 off in the app: deltas compose.
  r.answer(Channel::Main, 200, lifeOk(gameJson(42, "v2", {25, 40, 40, 40})));
  TEST_ASSERT_EQUAL(22, r.app.openSync()->displayLife(0));
  r.tick(250);
  q = r.expect(Channel::Main, "POST", "/games/42/players/101/life");
  TEST_ASSERT_TRUE(q.body.find("\"delta\":-3") != std::string::npos);
}

// revision() moving is what makes a detent click (src/main.cpp).
void test_revision_moves_only_when_a_detent_does_something() {
  Rig r;
  auto moved = [&](int steps) {
    uint32_t before = r.app.revision();
    r.app.onKnob(steps, r.now);
    return r.app.revision() != before;
  };
  r.openGame42();
  TEST_ASSERT_TRUE(moved(-1));  // a life change
  r.gesture(GestureType::LongPress);
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Picker);
  moved(20);
  TEST_ASSERT_FALSE(moved(1));  // the end of the list
  moved(-1);  // from "Local game" to "New game"
  r.tap(180, 180);
  TEST_ASSERT_TRUE(r.app.screen() == Screen::NewGame);
  r.tap(180, kFormRowY[0]);
  moved(-20);
  TEST_ASSERT_TRUE(moved(1));
  moved(20);
  TEST_ASSERT_EQUAL(12, r.app.form().players);
  TEST_ASSERT_FALSE(moved(1));  // the limit
  r.app.onKnob(-8, r.now);
  for (int row = 1; row <= 2; row++) {
    r.tap(180, kFormRowY[row]);
    TEST_ASSERT_EQUAL(row, (int)r.app.form().focus);
    TEST_ASSERT_TRUE(moved(1));  // life, format
  }
  r.tap(180, 20);  // off the rows: on to the next field
  TEST_ASSERT_EQUAL((int)NewGameForm::Start, (int)r.app.form().focus);
  TEST_ASSERT_FALSE(moved(1));
}

void test_battery_bumps_revision_only_when_visible() {
  Rig r;
  auto moved = [&](PowerSource source, int percent) {
    BatteryStatus s;
    s.source = source;
    s.percent = percent;
    uint32_t before = r.app.revision();
    r.app.setBattery(s);
    return r.app.revision() != before;
  };
  TEST_ASSERT_FALSE(moved(PowerSource::Unknown, 0));  // as it starts
  TEST_ASSERT_TRUE(moved(PowerSource::Battery, 80));
  TEST_ASSERT_FALSE(moved(PowerSource::Battery, 80));
  TEST_ASSERT_TRUE(moved(PowerSource::Battery, 75));
  TEST_ASSERT_TRUE(moved(PowerSource::External, 0));
  TEST_ASSERT_FALSE(moved(PowerSource::External, 40));  // no level is shown
  TEST_ASSERT_TRUE(moved(PowerSource::Unknown, 0));
}

void test_new_game_form_and_start_not_resent() {
  Rig r;
  r.expect(Channel::Main, "GET", "/games?limit=12");
  r.answer(Channel::Main, 200, "{\"games\":[]}");
  TEST_ASSERT_EQUAL(0, r.app.pickerFocus());  // "New game" is the only item
  r.tap(180, 180);
  TEST_ASSERT_TRUE(r.app.screen() == Screen::NewGame);
  r.app.onKnob(2, r.now);  // players 4 -> 6
  r.tap(180, kFormRowY[1]);  // focus life
  r.app.onKnob(-4, r.now);  // 40 -> 20
  r.tap(180, kFormRowY[2]);
  r.app.onKnob(-1, r.now);  // Commander -> none
  TEST_ASSERT_EQUAL(6, r.app.form().players);
  TEST_ASSERT_EQUAL(20, r.app.form().life);
  r.tap(180, kFormRowY[3]);
  HttpRequest q = r.expect(Channel::Main, "POST", "/games");
  TEST_ASSERT_EQUAL_STRING("{\"player_count\":6,\"starting_life\":20}", q.body.c_str());
  r.answer(Channel::Main, 500);
  // Not idempotent: back to the list (which shows any new game), never resent.
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Picker);
  r.tick(10000);
  q = r.expect(Channel::Main, "GET", "/games?limit=12");
  TEST_ASSERT_TRUE(r.logged("START_FAILED http=500"));
}

void test_start_429_is_retried() {
  Rig r;
  r.expect(Channel::Main, "GET", "/games?limit=12");
  r.answer(Channel::Main, 200, "{\"games\":[]}");
  r.tap(180, 180);
  r.tap(180, kFormRowY[3]);
  r.expect(Channel::Main, "POST", "/games");
  r.answer(Channel::Main, 429, "", 2);
  r.tick(2000);
  r.expect(Channel::Main, "POST", "/games");
  r.answer(Channel::Main, 422, "{\"error\":\"too many games\"}");
  TEST_ASSERT_EQUAL_STRING("too many games", r.app.message(r.now).c_str());
  TEST_ASSERT_TRUE(r.app.screen() == Screen::NewGame);
}

void test_back_keeps_draining_and_settings() {
  Rig r;
  r.openGame42();
  r.app.onKnob(4, r.now);
  r.gesture(GestureType::SwipeRight);  // back: freezes the run at once
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Picker);
  HttpRequest q = r.expect(Channel::Main, "POST", "/games/42/players/101/life");
  TEST_ASSERT_TRUE(q.body.find("\"delta\":4") != std::string::npos);
  r.answer(Channel::Main, 200, lifeOk(gameJson(42, "v2", {44, 40, 40, 40})));
  TEST_ASSERT_EQUAL(0, (int)r.app.unsentChanges());
  // Long press on the picker opens settings; "Wi-Fi & server" asks for the portal.
  r.gesture(GestureType::LongPress);
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Settings);
  r.tap(180, 170);
  TEST_ASSERT_TRUE(r.app.takePortalRequest());
  TEST_ASSERT_FALSE(r.app.takePortalRequest());
  // The setup screen shows over a working Wi-Fi, and holding leaves it when
  // there is a saved Wi-Fi to go back to.
  r.app.setWifi(WifiState::Portal, r.now);
  TEST_ASSERT_TRUE(r.app.screen() == Screen::WifiSetup);
  r.gesture(GestureType::SwipeRight);
  TEST_ASSERT_TRUE(r.app.screen() == Screen::WifiSetup);
  TEST_ASSERT_FALSE(r.app.takePortalCloseRequest());
  r.app.setPortalClosable(true);
  r.gesture(GestureType::LongPress);
  TEST_ASSERT_TRUE(r.app.takePortalCloseRequest());
  TEST_ASSERT_FALSE(r.app.takePortalCloseRequest());
  r.app.setPortalClosable(false);
  r.app.setWifi(WifiState::Up, r.now);
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Picker);
  r.gesture(GestureType::LongPress);
  r.app.onKnob(4, r.now);  // "Forget pairing"
  r.tap(180, 220);
  TEST_ASSERT_FALSE(r.app.paired());
  TEST_ASSERT_EQUAL(1, r.storage.clears);
}

// Wi-Fi was never set up: holding the setup screen opens the settings.
void test_settings_from_the_setup_screen() {
  struct Fresh : Rig {
    Fresh()
        : Rig(false, true, kLedBrightnessDefault, kScreenBrightnessDefault, kDimAfterDefault, kScreenOffDefault,
              WifiState::Portal) {}
    void on(Screen want, const std::string& m) {
      TEST_ASSERT_EQUAL_STRING_MESSAGE(screenName(want), screenName(app.screen()), m.c_str());
    }
    void open() {
      on(Screen::WifiSetup, "before the hold");
      uint32_t rev = app.revision();
      gesture(GestureType::LongPress);
      on(Screen::Settings, "hold");
      TEST_ASSERT_TRUE(app.revision() != rev);
      TEST_ASSERT_EQUAL(0, app.settingsFocus());
    }
  };
  const std::string kOther = "https://other.example";
  // Every way out, with the hotspot still open, closed again, and Wi-Fi up.
  for (WifiState wifi : {WifiState::Portal, WifiState::Connecting, WifiState::Up})
    for (int how = 0; how < 6; how++) {
      std::string m = "wifi " + std::to_string((int)wifi) + ", way " + std::to_string(how);
      Fresh r;
      r.open();
      r.app.onKnob(3, r.now);
      r.app.setWifi(wifi, r.now);
      r.tick(100);
      r.on(Screen::Settings, m);
      TEST_ASSERT_EQUAL(3, r.app.settingsFocus());
      if (wifi == WifiState::Up) r.expect(Channel::Main, "POST", "/pair");  // goes on underneath
      uint32_t rev = r.app.revision();
      if (how == 0) r.gesture(GestureType::LongPress);
      if (how == 1) r.gesture(GestureType::SwipeRight);
      if (how >= 2 && how <= 4) {
        r.app.onKnob(-9, r.now);
        r.app.onKnob(how == 2 ? 0 : how == 3 ? 5 : 6, r.now);  // Wi-Fi & server, Forget pairing, Back
        rev = r.app.revision();
        r.tap(180, 180);
      }
      if (how == 5) r.app.setServer(kOther, r.now);
      TEST_ASSERT_TRUE_MESSAGE(r.app.revision() != rev, m.c_str());
      r.on(wifi == WifiState::Portal       ? Screen::WifiSetup
           : wifi == WifiState::Connecting ? Screen::WifiConnecting
                                           : Screen::Pairing, m);
      // The hotspot that is open already isn't asked for again.
      TEST_ASSERT_EQUAL_MESSAGE(how == 2 && wifi != WifiState::Portal, r.app.takePortalRequest(), m.c_str());
      TEST_ASSERT_FALSE(r.app.takePortalCloseRequest());
      r.app.setWifi(WifiState::Up, r.now);
      r.on(Screen::Pairing, m);
    }
  {  // Opened again: from the top, not on "Forget pairing".
    Fresh r;
    r.open();
    r.app.onKnob(5, r.now);
    r.gesture(GestureType::LongPress);
    r.open();
  }
  // An edit is saved however it ends; the hotspot closing doesn't end it.
  for (int how = 0; how < 4; how++) {
    std::string m = "way " + std::to_string(how);
    Fresh r;
    r.open();
    r.app.onKnob(4, r.now);
    r.tap(180, 180);
    TEST_ASSERT_TRUE(r.app.editing(SettingsRow::LedBrightness));
    r.app.onKnob(3, r.now);
    if (how == 0) r.app.setWifi(WifiState::Up, r.now);
    r.tick(100);
    TEST_ASSERT_TRUE(r.app.editing());
    if (how == 0) r.tap(180, 180);
    if (how == 1) r.gesture(GestureType::LongPress);
    if (how == 2) r.tick(30000);
    if (how == 3) r.app.setServer(kOther, r.now);
    r.tick(10);
    TEST_ASSERT_FALSE_MESSAGE(r.app.editing(), m.c_str());
    TEST_ASSERT_EQUAL_MESSAGE(1, r.storage.ledSaves, m.c_str());
    TEST_ASSERT_EQUAL_MESSAGE(30, r.storage.led, m.c_str());
    r.on(how == 3 ? Screen::WifiSetup : Screen::Settings, m);
  }
  // A hotspot that opens later, by itself, shows as over any other settings.
  Fresh r;
  r.open();
  r.app.setWifi(WifiState::Up, r.now);
  r.app.setWifi(WifiState::Connecting, r.now);
  r.on(Screen::Settings, "Wi-Fi lost again");
  r.app.setWifi(WifiState::Portal, r.now);
  r.on(Screen::WifiSetup, "opened by itself");
  // With a Wi-Fi to go back to the hold leaves instead.
  r.app.setPortalClosable(true);
  r.gesture(GestureType::LongPress);
  r.on(Screen::WifiSetup, "closable");
  TEST_ASSERT_TRUE(r.app.takePortalCloseRequest());
}

// Paired, but without a Wi-Fi to go back to.
void test_setup_settings_when_paired() {
  Rig r;
  r.expect(Channel::Main, "GET", "/games?limit=12");
  auto open = [&]() {
    r.app.setWifi(WifiState::Portal, r.now);
    r.gesture(GestureType::LongPress);
    TEST_ASSERT_TRUE(r.app.screen() == Screen::Settings);
  };
  open();
  r.app.setWifi(WifiState::Up, r.now);
  r.gesture(GestureType::SwipeRight);
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Picker);
  open();
  r.app.setWifi(WifiState::Up, r.now);
  r.answer(Channel::Main, 401);
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Pairing);
  Rig f;
  f.app.setWifi(WifiState::Portal, f.now);
  f.gesture(GestureType::LongPress);
  f.app.onKnob(4, f.now);
  f.tap(180, 180);
  TEST_ASSERT_FALSE(f.app.paired());
  TEST_ASSERT_TRUE(f.app.screen() == Screen::WifiSetup);
  // Over the ordinary settings: both are left at once.
  Rig s;
  s.gesture(GestureType::LongPress);
  s.app.setWifi(WifiState::Portal, s.now);
  TEST_ASSERT_TRUE(s.app.screen() == Screen::WifiSetup);
  s.gesture(GestureType::LongPress);
  s.gesture(GestureType::LongPress);
  TEST_ASSERT_TRUE(s.app.screen() == Screen::WifiSetup);
  s.app.setWifi(WifiState::Up, s.now);
  TEST_ASSERT_TRUE(s.app.screen() == Screen::Picker);
}

void test_led_brightness_setting() {
  Rig r(true, true);
  r.gesture(GestureType::LongPress);
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Settings);
  r.app.onKnob(4, r.now);
  TEST_ASSERT_TRUE(r.app.settingsRow(r.app.settingsFocus()) == SettingsRow::LedBrightness);
  r.app.onKnob(-1, r.now);
  r.app.onKnob(1, r.now);
  TEST_ASSERT_EQUAL(15, r.app.ledBrightness());  // turning only moves the focus
  r.tap(180, 180);
  TEST_ASSERT_TRUE(r.app.editing(SettingsRow::LedBrightness));
  // A detent that changes something moves the revision (the haptic click).
  uint32_t rev = r.app.revision();
  r.app.onKnob(1, r.now);
  TEST_ASSERT_TRUE(r.app.revision() != rev);
  TEST_ASSERT_EQUAL(20, r.app.ledBrightness());
  r.app.onKnob(50, r.now);
  TEST_ASSERT_EQUAL(100, r.app.ledBrightness());
  rev = r.app.revision();
  r.app.onKnob(1, r.now);  // the limit: no click
  TEST_ASSERT_EQUAL_UINT32(rev, r.app.revision());
  r.app.onKnob(-3, r.now);
  TEST_ASSERT_TRUE(r.app.revision() != rev);
  TEST_ASSERT_EQUAL(85, r.app.ledBrightness());  // live, for the preview
  r.app.onKnob(-50, r.now);
  TEST_ASSERT_EQUAL(0, r.app.ledBrightness());
  rev = r.app.revision();
  r.app.onKnob(-1, r.now);
  TEST_ASSERT_EQUAL_UINT32(rev, r.app.revision());
  r.app.onKnob(8, r.now);
  r.tick(100);
  TEST_ASSERT_EQUAL(0, r.storage.ledSaves);  // not per detent
  r.tap(180, 180);
  TEST_ASSERT_FALSE(r.app.editing(SettingsRow::LedBrightness));
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Settings);
  TEST_ASSERT_EQUAL(1, r.storage.ledSaves);
  TEST_ASSERT_EQUAL(40, r.storage.led);
  // Back ends the edit first, then the settings. Unchanged: nothing to save.
  r.tap(180, 180);
  r.gesture(GestureType::SwipeRight);
  TEST_ASSERT_FALSE(r.app.editing(SettingsRow::LedBrightness));
  TEST_ASSERT_TRUE(r.app.screen() == Screen::Settings);
  TEST_ASSERT_EQUAL(1, r.storage.ledSaves);
  // The other rows still do their thing, and unpairing keeps the brightness.
  r.app.onKnob(1, r.now);
  r.tap(180, 180);
  TEST_ASSERT_FALSE(r.app.paired());
  TEST_ASSERT_EQUAL(40, r.app.ledBrightness());
  TEST_ASSERT_EQUAL(1, r.storage.ledSaves);
}

void test_settings_saved_however_it_ends() {
  for (int i = 0; i < 16; i++) {
    int how = i % 4;
    SettingsRow row = (SettingsRow)((int)SettingsRow::ScreenBrightness + i / 4);
    Rig r(true, true);
    if (how == 2) TEST_ASSERT_TRUE(r.app.paired());
    HttpRequest list;
    if (how == 2) list = r.expect(Channel::Main, "GET", "/games?limit=12");
    r.gesture(GestureType::LongPress);
    r.app.onKnob((int)row, r.now);
    r.tap(180, 180);
    r.app.onKnob(1, r.now);
    if (how == 3) r.tick(20000);
    r.app.onKnob(1, r.now);  // each detent restarts the timeout
    if (how == 0) {
      r.app.setWifi(WifiState::Portal, r.now);
      TEST_ASSERT_TRUE(r.app.screen() == Screen::WifiSetup);
    }
    if (how == 1) r.app.setServer("https://other.example", r.now);
    if (how == 2) r.answer(Channel::Main, 401);
    if (how == 3) {
      r.tick(29000);
      TEST_ASSERT_TRUE(r.app.editing(row));
      r.tick(1000);  // left alone
    }
    r.tick(10);
    std::string m = "row " + std::to_string((int)row) + ", way " + std::to_string(how);
    TEST_ASSERT_FALSE_MESSAGE(r.app.editing(), m.c_str());
    // Once, and none of the others.
    int saves = r.storage.screenSaves + r.storage.dimSaves + r.storage.offSaves + r.storage.ledSaves;
    TEST_ASSERT_EQUAL_MESSAGE(1, saves, m.c_str());
    TEST_ASSERT_EQUAL_MESSAGE(row == SettingsRow::ScreenBrightness ? 35 : -1, r.storage.screen, m.c_str());
    TEST_ASSERT_EQUAL_MESSAGE(row == SettingsRow::DimAfter ? 60 : -1, r.storage.dim, m.c_str());
    TEST_ASSERT_EQUAL_MESSAGE(row == SettingsRow::ScreenOff ? 0 : -1, r.storage.off, m.c_str());
    TEST_ASSERT_EQUAL_MESSAGE(row == SettingsRow::LedBrightness ? 25 : -1, r.storage.led, m.c_str());
  }
}

void test_screen_brightness_setting() {
  for (bool ring : {false, true}) {
    Rig r(true, ring);
    r.gesture(GestureType::LongPress);
    r.app.onKnob(1, r.now);
    TEST_ASSERT_TRUE(r.app.settingsRow(r.app.settingsFocus()) == SettingsRow::ScreenBrightness);
    TEST_ASSERT_EQUAL(25, r.app.screenBrightness());
    r.tap(180, 180);
    TEST_ASSERT_TRUE(r.app.editing(SettingsRow::ScreenBrightness));
    TEST_ASSERT_FALSE(r.app.editing(SettingsRow::LedBrightness));
    r.app.onKnob(1, r.now);
    TEST_ASSERT_EQUAL(30, r.app.screenBrightness());  // live: the panel is the preview
    r.app.onKnob(50, r.now);
    TEST_ASSERT_EQUAL(100, r.app.screenBrightness());
    r.app.onKnob(-50, r.now);
    TEST_ASSERT_EQUAL(10, r.app.screenBrightness());  // never dark
    uint32_t rev = r.app.revision();
    r.app.onKnob(-1, r.now);  // the limit: no click
    TEST_ASSERT_EQUAL_UINT32(rev, r.app.revision());
    r.app.onKnob(6, r.now);
    r.tick(100);
    TEST_ASSERT_EQUAL(0, r.storage.screenSaves);  // not per detent
    r.tap(180, 180);
    TEST_ASSERT_FALSE(r.app.editing());
    TEST_ASSERT_EQUAL(1, r.storage.screenSaves);
    TEST_ASSERT_EQUAL(40, r.storage.screen);
    // There and back again, and ended by a swipe: nothing to save.
    r.tap(180, 180);
    r.app.onKnob(3, r.now);
    r.app.onKnob(-3, r.now);
    r.gesture(GestureType::SwipeRight);
    TEST_ASSERT_FALSE(r.app.editing());
    TEST_ASSERT_TRUE(r.app.screen() == Screen::Settings);
    TEST_ASSERT_EQUAL(1, r.storage.screenSaves);
    // The LEDs are left alone, and unpairing keeps the brightness.
    TEST_ASSERT_EQUAL(15, r.app.ledBrightness());
    TEST_ASSERT_EQUAL(0, r.storage.ledSaves);
    r.app.onKnob(ring ? 4 : 3, r.now);
    r.tap(180, 180);
    TEST_ASSERT_FALSE(r.app.paired());
    TEST_ASSERT_EQUAL(40, r.app.screenBrightness());
  }
}

void test_screen_brightness_loaded() {
  const int cases[][2] = {{100, 100}, {80, 80}, {10, 10}, {0, 10}, {-7, 10}, {2000, 100}, {12, 10}, {13, 15}, {99, 100}};
  TEST_ASSERT_EQUAL(25, StoredSettings().screenBrightness);  // nothing stored
  for (auto& c : cases)
    TEST_ASSERT_EQUAL(c[1], Rig(true, false, kLedBrightnessDefault, c[0]).app.screenBrightness());
}

void test_screen_delay_settings() {
  for (bool ring : {false, true})
    for (SettingsRow row : {SettingsRow::DimAfter, SettingsRow::ScreenOff}) {
      bool dim = row == SettingsRow::DimAfter;
      Rig r(true, ring);
      r.gesture(GestureType::LongPress);
      r.app.onKnob((int)row, r.now);
      TEST_ASSERT_TRUE(r.app.settingsRow(r.app.settingsFocus()) == row);
      r.tap(180, 180);
      TEST_ASSERT_TRUE(r.app.editing(row));
      auto turn = [&](int steps, int want, bool changed = true) {
        uint32_t rev = r.app.revision();
        r.app.onKnob(steps, r.now);
        TEST_ASSERT_EQUAL(want, dim ? r.app.dimAfter() : r.app.screenOff());
        TEST_ASSERT_EQUAL(changed, r.app.revision() != rev);
      };
      const int* choices = dim ? kDimAfterChoices : kScreenOffChoices;
      turn(9, 0);
      turn(-9, choices[0]);
      turn(-1, choices[0], false);  // the limits: no click
      for (int i = 1; i < 6; i++) turn(1, choices[i]);
      turn(1, 0, false);
      turn(-9, choices[0]);
      turn(9, 0);
      TEST_ASSERT_EQUAL(0, r.storage.dimSaves + r.storage.offSaves);
      r.tap(180, 180);
      TEST_ASSERT_EQUAL(dim, r.storage.dimSaves);
      TEST_ASSERT_EQUAL(!dim, r.storage.offSaves);
      TEST_ASSERT_EQUAL(0, dim ? r.storage.dim : r.storage.off);
      r.app.onKnob((int)SettingsRow::Forget - (ring ? 0 : 1) - (int)row, r.now);
      r.tap(180, 180);
      TEST_ASSERT_FALSE(r.app.paired());
      TEST_ASSERT_EQUAL(dim ? 0 : 15, r.app.dimAfter());  // the other one is left alone
      TEST_ASSERT_EQUAL(dim ? 600 : 0, r.app.screenOff());
      TEST_ASSERT_EQUAL(0, r.storage.screenSaves + r.storage.ledSaves);
    }
}

void test_screen_delays_loaded() {
  TEST_ASSERT_EQUAL(15, StoredSettings().dimAfter);  // nothing stored
  TEST_ASSERT_EQUAL(600, StoredSettings().screenOff);
  for (int s : kDimAfterChoices) TEST_ASSERT_EQUAL(s, Rig(true, false, 25, 80, s).app.dimAfter());
  for (int s : kScreenOffChoices) TEST_ASSERT_EQUAL(s, Rig(true, false, 25, 80, 30, s).app.screenOff());
  for (int s : {-1, 1, 29, 100, 301, 2000000000}) {
    Rig r(true, false, 25, 80, s, s);
    TEST_ASSERT_EQUAL(15, r.app.dimAfter());
    TEST_ASSERT_EQUAL(600, r.app.screenOff());
  }
}

void test_led_brightness_loaded_and_hidden() {
  const int cases[][2] = {{100, 100}, {0, 0}, {25, 25}, {30, 30}, {-7, 0}, {2000, 100}, {47, 45}, {48, 50}, {5, 5}, {99, 100}};
  TEST_ASSERT_EQUAL(15, StoredSettings().ledBrightness);  // nothing stored
  for (auto& c : cases) TEST_ASSERT_EQUAL(c[1], Rig(true, true, c[0]).app.ledBrightness());
  // No ring: no row.
  Rig r(true, false);
  TEST_ASSERT_EQUAL(6, r.app.settingsRows());
  for (int i = 0; i < 6; i++) TEST_ASSERT_TRUE(r.app.settingsRow(i) != SettingsRow::LedBrightness);
  TEST_ASSERT_TRUE(r.app.settingsRow(5) == SettingsRow::Back);
  Rig q(true, true);
  TEST_ASSERT_EQUAL(7, q.app.settingsRows());
  TEST_ASSERT_TRUE(q.app.settingsRow(6) == SettingsRow::Back);
}

void test_step_life() {
  TEST_ASSERT_EQUAL(45, stepLife(40, 1));
  TEST_ASSERT_EQUAL(20, stepLife(40, -4));
  TEST_ASSERT_EQUAL(9, stepLife(10, -1));
  TEST_ASSERT_EQUAL(1, stepLife(3, -10));
  TEST_ASSERT_EQUAL(15, stepLife(10, 1));
  TEST_ASSERT_EQUAL(10, stepLife(9, 1));
  TEST_ASSERT_EQUAL(9999, stepLife(9995, 10));
  TEST_ASSERT_EQUAL(25, stepLife(23, 1));  // snaps onto the 5s
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_pairing_flow);
  RUN_TEST(test_pairing_401_restarts_and_tap_abandons);
  RUN_TEST(test_pairing_errors_back_off);
  RUN_TEST(test_token_for_other_server_means_pairing);
  RUN_TEST(test_wifi_screens_and_no_requests_offline);
  RUN_TEST(test_request_carries_its_server_across_a_switch);
  RUN_TEST(test_rejected_server_is_shown_until_corrected);
  RUN_TEST(test_open_game_turn_write_and_poll);
  RUN_TEST(test_writes_are_spaced_and_main_is_separate_from_poll);
  RUN_TEST(test_finished_by_poll_and_409);
  RUN_TEST(test_game_deleted_404);
  RUN_TEST(test_write_404_rereads_then_gone);
  RUN_TEST(test_401_anywhere_wipes_and_repairs);
  RUN_TEST(test_answer_from_old_credential_is_ignored);
  RUN_TEST(test_poll_before_write_answer_does_not_jump);
  RUN_TEST(test_held_seat_catches_up_however_the_write_ends);
  RUN_TEST(test_overtaken_write_answer_keeps_finished_game);
  RUN_TEST(test_overtaken_write_answer_keeps_new_seat);
  RUN_TEST(test_overtaken_write_answer_does_not_flash_or_loop);
  RUN_TEST(test_old_poll_after_settled_write_is_dropped);
  RUN_TEST(test_overtaken_read_is_repeated_once);
  RUN_TEST(test_poll_during_write_backoff);
  RUN_TEST(test_offline_buffers_and_replays);
  RUN_TEST(test_revision_moves_only_when_a_detent_does_something);
  RUN_TEST(test_battery_bumps_revision_only_when_visible);
  RUN_TEST(test_new_game_form_and_start_not_resent);
  RUN_TEST(test_start_429_is_retried);
  RUN_TEST(test_back_keeps_draining_and_settings);
  RUN_TEST(test_settings_from_the_setup_screen);
  RUN_TEST(test_setup_settings_when_paired);
  RUN_TEST(test_led_brightness_setting);
  RUN_TEST(test_settings_saved_however_it_ends);
  RUN_TEST(test_screen_delay_settings);
  RUN_TEST(test_screen_delays_loaded);
  RUN_TEST(test_screen_brightness_setting);
  RUN_TEST(test_screen_brightness_loaded);
  RUN_TEST(test_led_brightness_loaded_and_hidden);
  RUN_TEST(test_step_life);
  return UNITY_END();
}
