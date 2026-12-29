// Host tests: the offline game - its rules and saved form, every way into it,
// the one saved game, and that Wi-Fi, pairing and server never touch it.
#include <unity.h>

#include <string>
#include <vector>

#include "app.h"
#include "fixtures.h"
#include "offline_game.h"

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
  App app;
  uint64_t now = 100000;
  static AppConfig config() {
    AppConfig c;
    c.ledRing = true;
    return c;
  }
  // `saved`, `led`: the offline game and the LED brightness found in flash.
  Rig(bool paired, WifiState wifi, const std::string& saved = "", int led = kLedBrightnessDefault)
      : app(config(), storage, rng, [this](const std::string& s) { logs.push_back(s); }) {
    StoredSettings s;
    s.server = kServer;
    if (paired) {
      s.token = kToken;
      s.tokenServer = kServer;
    }
    s.offlineGame = storage.offline = saved;
    s.ledBrightness = led;
    app.begin(s, now);
    app.setWifi(wifi, now);
  }
  bool next(Channel ch, HttpRequest& r) {
    uint32_t t;
    return app.nextRequest(ch, now, r, t);
  }
  bool idle() {
    HttpRequest r;
    return !next(Channel::Main, r) && !next(Channel::Poll, r);
  }
  void expect(Channel ch, const std::string& path) {
    HttpRequest r;
    TEST_ASSERT_TRUE_MESSAGE(next(ch, r), ("no request, expected " + path).c_str());
    TEST_ASSERT_EQUAL_STRING(path.c_str(), r.path.c_str());
  }
  void answer(Channel ch, int status, const std::string& body = "") { app.onResponse(ch, resp(status, body), now); }
  void tick(uint64_t ms) {
    now += ms;
    app.tick(now);
  }
  int count(const std::string& prefix) const {
    int n = 0;
    for (const auto& l : logs) n += l.compare(0, prefix.size(), prefix) == 0;
    return n;
  }
  void tap(int x, int y) {
    Gesture g;
    g.type = GestureType::Tap;
    g.x = x;
    g.y = y;
    app.onGesture(g, now);
  }
  void tap() { tap(180, 180); }
  void button() { tap(180, kOfflineButtonY); }
  void back(GestureType t = GestureType::SwipeRight) {
    Gesture g;
    g.type = t;
    g.x = g.y = 180;
    app.onGesture(g, now);
  }
  void knob(int n) { app.onKnob(n, now); }
  void on(Screen s) { TEST_ASSERT_EQUAL_STRING(screenName(s), screenName(app.screen())); }
  // From OfflineNew.
  void start() { tap(180, kOfflineFormRowY[2]); }
  void list(const std::vector<long long>& ids) {
    expect(Channel::Main, "/games?limit=12");
    std::string s;
    for (long long id : ids) s += (s.empty() ? "" : ",") + gameJson(id, "v1", {40, 40});
    answer(Channel::Main, 200, "{\"games\":[" + s + "]}");
  }
  std::string lives() const { return app.offlineGame().lives(); }
};

}  // namespace

// ---- the game itself ----------------------------------------------------------------

void test_game_turns_and_clamps() {
  OfflineGame g;
  TEST_ASSERT_FALSE(g.exists());
  TEST_ASSERT_FALSE(g.turn(1, 0));
  TEST_ASSERT_FALSE(g.select(0));
  g.start(3, 9998);
  TEST_ASSERT_EQUAL(3, g.seats());
  TEST_ASSERT_EQUAL_STRING("Player 3", g.game().players[2].name.c_str());
  TEST_ASSERT_TRUE(g.turn(5, 1000));
  TEST_ASSERT_EQUAL(kLifeMax, g.life(0));
  TEST_ASSERT_EQUAL(1, g.delta(0));  // what was applied, not what was turned
  TEST_ASSERT_FALSE(g.turn(1, 1100));
  TEST_ASSERT_FALSE(g.select(0));  // already is
  TEST_ASSERT_FALSE(g.select(3));
  TEST_ASSERT_FALSE(g.select(-1));
  TEST_ASSERT_TRUE(g.select(1));
  TEST_ASSERT_TRUE(g.turn(-100000, 2000));
  TEST_ASSERT_EQUAL(kLifeMin, g.life(1));
  TEST_ASSERT_EQUAL(-19997, g.delta(1));
  TEST_ASSERT_FALSE(g.turn(-1, 2000));
  TEST_ASSERT_EQUAL(9998, g.life(2));
  // Each seat's running change goes ~2 s after its own last turn.
  TEST_ASSERT_FALSE(g.tick(2999));
  TEST_ASSERT_TRUE(g.tick(3000));
  TEST_ASSERT_EQUAL(0, g.delta(0));
  TEST_ASSERT_EQUAL(-19997, g.delta(1));
  TEST_ASSERT_TRUE(g.tick(4000));
  TEST_ASSERT_EQUAL(0, g.delta(1));
  TEST_ASSERT_FALSE(g.tick(9000));
  g.start(40, 0);
  TEST_ASSERT_EQUAL(kMaxSeats, g.seats());
  TEST_ASSERT_EQUAL(1, g.life(11));
}

void test_encode_round_trip() {
  for (int n = 1; n <= kMaxSeats; n++) {
    OfflineGame g, h;
    g.start(n, 40);
    g.select(n - 1);
    g.turn(-n * 7, 0);
    TEST_ASSERT_TRUE(h.decode(g.encode()));
    TEST_ASSERT_EQUAL_STRING(g.encode().c_str(), h.encode().c_str());
    TEST_ASSERT_EQUAL(n, h.seats());
    TEST_ASSERT_EQUAL(n - 1, h.selected());
    TEST_ASSERT_EQUAL(40 - n * 7, h.life(n - 1));
    TEST_ASSERT_EQUAL(40, h.startingLife());
    TEST_ASSERT_EQUAL(0, h.delta(n - 1));
  }
  OfflineGame g;
  TEST_ASSERT_TRUE(g.decode("1;9999;11;-9999,-9999,-9999,-9999,-9999,-9999,-9999,-9999,-9999,-9999,-9999,-9999"));
  TEST_ASSERT_TRUE(g.decode("1;20;1;20,-3"));
  TEST_ASSERT_EQUAL(-3, g.life(1));
}

void test_decode_refuses_anything_else() {
  const char* bad[] = {"",
                       "1",
                       "garbage",
                       "2;40;0;40",  // another version
                       "1;0;0;40",
                       "1;10000;0;40",
                       "1;-5;0;40",
                       "1;40;-1;40",
                       "1;40;1;40",  // no such seat
                       "1;40;0;",
                       "1;40;0;40,",
                       "1;40;0;,40",
                       "1;40;0;40,,40",
                       "1;40;0;40,40;",
                       "1;40;0;40 ",
                       " 1;40;0;40",
                       "1;40;0;40x",
                       "1;40;0;040",
                       "1;40;0;+40",
                       "1;40;0;-0",
                       "1;40;0;-",
                       "1;40;0;10000",
                       "1;40;0;-10000",
                       "1;40;0;99999999999999999999",
                       "1;40;0;1,1,1,1,1,1,1,1,1,1,1,1,1"};
  for (const char* s : bad) {
    OfflineGame g;
    g.start(2, 40);
    TEST_ASSERT_FALSE_MESSAGE(g.decode(s), s);
    TEST_ASSERT_FALSE_MESSAGE(g.exists(), s);
  }
  OfflineGame g;
  TEST_ASSERT_FALSE(g.decode(std::string("1;40;0;40\0", 10)));
  TEST_ASSERT_FALSE(g.decode("1;40;0;" + std::string(5000, '1')));
}

// ---- ways in ------------------------------------------------------------------------

void test_from_every_unpaired_screen() {
  struct Case {
    Screen under;
    WifiState wifi;
  } cases[] = {{Screen::WifiSetup, WifiState::Portal},
               {Screen::WifiConnecting, WifiState::Connecting},
               {Screen::Pairing, WifiState::Up},    // getting a code
               {Screen::Pairing, WifiState::Up}};  // showing it
  for (int i = 0; i < 4; i++) {
    Rig r(false, cases[i].wifi);
    if (i == 3) {
      r.expect(Channel::Main, "/pair");
      r.answer(Channel::Main, 200, pairJson());
    }
    r.on(cases[i].under);
    TEST_ASSERT_TRUE(hasOfflineButton(r.app.screen()));
    r.tap(180, kOfflineButtonY - kOfflineButtonH);  // beside it
    r.tap(180 - kOfflineButtonW, kOfflineButtonY);
    r.on(cases[i].under);
    r.button();
    r.on(Screen::OfflineNew);
    r.back();  // nothing saved: straight back out
    r.on(cases[i].under);
    r.button();
    r.start();
    r.on(Screen::OfflineGame);
    TEST_ASSERT_EQUAL_STRING("40,40,40,40", r.lives().c_str());
    TEST_ASSERT_EQUAL_STRING("1;40;0;40,40,40,40", r.storage.offline.c_str());
    TEST_ASSERT_EQUAL(1, r.count("OFFLINE_START seats=4 life=40"));
    TEST_ASSERT_EQUAL(1, r.count("OFFLINE_SAVED lives=40,40,40,40"));
    r.back(GestureType::LongPress);
    r.on(cases[i].under);
    // The hold that left the game isn't also one for the screen underneath.
    TEST_ASSERT_FALSE(r.app.takePortalRequest());
    TEST_ASSERT_FALSE(r.app.takePortalCloseRequest());
  }
}

void test_other_gestures_still_work() {
  Rig p(false, WifiState::Up);
  p.expect(Channel::Main, "/pair");
  p.answer(Channel::Main, 200, pairJson());
  p.tick(600000);
  p.button();  // not "a new code"
  p.on(Screen::OfflineNew);
  p.back();
  TEST_ASSERT_TRUE(p.app.havePairing());
  p.tap();
  TEST_ASSERT_FALSE(p.app.havePairing());
  Gesture hold;
  hold.type = GestureType::LongPress;
  hold.x = 180;
  hold.y = kOfflineButtonY;  // a hold counts anywhere
  p.app.onGesture(hold, p.now);
  p.on(Screen::Settings);
  Rig c(false, WifiState::Connecting);
  c.app.onGesture(hold, c.now);
  TEST_ASSERT_TRUE(c.app.takePortalRequest());
}

void test_overlay_gestures_never_reach_the_portal() {
  Rig r(false, WifiState::Portal, "1;40;0;40,40");
  r.app.setPortalClosable(true);
  r.button();
  r.on(Screen::OfflineMenu);
  r.tap();
  r.on(Screen::OfflineGame);
  r.back(GestureType::LongPress);
  TEST_ASSERT_FALSE(r.app.takePortalCloseRequest());
  r.on(Screen::WifiSetup);
  r.back(GestureType::LongPress);
  TEST_ASSERT_TRUE(r.app.takePortalCloseRequest());
  // Nor the settings, which are behind a hold when there is no Wi-Fi to go back to.
  r.app.setPortalClosable(false);
  r.button();
  r.tap();
  r.back(GestureType::LongPress);
  r.on(Screen::WifiSetup);
  r.back(GestureType::LongPress);
  r.on(Screen::Settings);
  r.tap(180, kOfflineButtonY);  // no button here: the focused row's tap
  r.on(Screen::WifiSetup);
}

void test_from_the_picker() {
  Rig r(true, WifiState::Up);
  // Before the list is there - say, the server is unreachable.
  r.on(Screen::Picker);
  TEST_ASSERT_FALSE(r.app.gamesLoaded());
  r.knob(5);
  TEST_ASSERT_EQUAL(1, r.app.pickerFocus());
  r.tap();
  r.on(Screen::OfflineNew);
  r.back();
  r.on(Screen::Picker);
  // The focus stays on it while the list comes, grows and shrinks.
  r.list({42, 43});
  TEST_ASSERT_EQUAL(3, r.app.pickerFocus());
  r.tick(15000);
  r.list({42, 43, 44, 45});
  TEST_ASSERT_EQUAL(5, r.app.pickerFocus());
  r.tick(15000);
  r.list({42});
  TEST_ASSERT_EQUAL(2, r.app.pickerFocus());
  r.knob(-1);  // "New game" is still one before it
  r.tap();
  r.on(Screen::NewGame);
  r.back();
  r.knob(1);
  r.tap();
  r.on(Screen::OfflineNew);
  r.start();
  r.on(Screen::OfflineGame);
  r.back();
  r.on(Screen::Picker);
  r.list({42});  // refreshed on the way back
}

void test_deleted_game_does_not_shift_the_focus_onto_it() {
  Rig r(true, WifiState::Up);
  r.list({42});
  r.tap();
  r.on(Screen::Game);
  r.expect(Channel::Poll, "/games/42?since=v1&wait=25");
  r.back();
  r.list({42});
  r.knob(1);  // "New game"
  r.answer(Channel::Poll, 404);
  r.tap();
  r.on(Screen::NewGame);
}

void test_from_the_picker_while_starting() {
  Rig r(true, WifiState::Up);
  r.list({});
  r.tap();
  r.tap(180, kFormRowY[3]);
  r.back();
  r.on(Screen::Picker);
  r.knob(1);
  // Queued, and stuck there while Wi-Fi is away: offline play must not wait.
  r.app.setWifi(WifiState::Connecting, r.now);
  TEST_ASSERT_TRUE(r.app.starting());
  r.tap();
  r.on(Screen::OfflineNew);
  r.back();
  // Sent: its answer opens a game any moment.
  r.app.setWifi(WifiState::Up, r.now);
  r.expect(Channel::Main, "/games");
  r.tap();
  r.on(Screen::Picker);
  r.answer(Channel::Main, 422);
  r.tap();
  r.on(Screen::OfflineNew);
}

// ---- the one saved game ----------------------------------------------------------------

void test_menu_resume_new_back() {
  Rig r(true, WifiState::Up, "1;20;1;20,13");
  TEST_ASSERT_EQUAL(1, r.count("OFFLINE_LOADED seats=2 lives=20,13"));
  r.knob(1);
  r.tap();
  r.on(Screen::OfflineMenu);
  r.knob(9);
  TEST_ASSERT_EQUAL(2, r.app.offlineMenuFocus());
  r.tap();  // Back
  r.on(Screen::Picker);
  r.tap();
  TEST_ASSERT_EQUAL(0, r.app.offlineMenuFocus());
  r.knob(1);
  r.tap();  // New game
  r.on(Screen::OfflineNew);
  r.back();
  r.on(Screen::OfflineMenu);
  r.back();
  r.on(Screen::Picker);
  r.tap();
  r.tap();  // Resume
  r.on(Screen::OfflineGame);
  TEST_ASSERT_EQUAL(1, r.app.offlineGame().selected());
  r.back();
  TEST_ASSERT_EQUAL(0, r.storage.offlineTries);  // nothing changed
}

void test_menu_rows_by_tap() {
  const Screen want[3] = {Screen::OfflineGame, Screen::OfflineNew, Screen::WifiConnecting};
  for (int focus = 0; focus < 3; focus++) {
    for (int row = 0; row < 3; row++) {
      const TapRow& t = kOfflineMenuRows[row];
      for (int dy : {-t.h / 2, 0, t.h / 2}) {
        Rig r(false, WifiState::Connecting, "1;20;1;20,13");
        r.button();
        r.knob(focus);
        r.tap(180, t.y + dy);
        r.on(want[row]);
        TEST_ASSERT_EQUAL_STRING("20,13", r.lives().c_str());
      }
    }
    // Anywhere else: the focused row.
    for (int y : {66, 180, 234, 320}) {
      Rig r(false, WifiState::Connecting, "1;20;1;20,13");
      r.button();
      r.knob(focus);
      r.tap(180, y);
      r.on(want[focus]);
    }
  }
}

void test_form() {
  Rig r(false, WifiState::Connecting);
  r.button();
  TEST_ASSERT_EQUAL(4, r.app.offlineForm().players);
  TEST_ASSERT_EQUAL(40, r.app.offlineForm().life);
  uint32_t rev = r.app.revision();
  r.knob(20);
  TEST_ASSERT_EQUAL(kMaxSeats, r.app.offlineForm().players);
  TEST_ASSERT_TRUE(r.app.revision() != rev);
  rev = r.app.revision();
  r.knob(1);  // the limit
  TEST_ASSERT_EQUAL(rev, r.app.revision());
  r.knob(-10);
  r.tap(180, 20);  // off the rows: the next field
  TEST_ASSERT_EQUAL((int)OfflineForm::Life, r.app.offlineForm().focus);
  r.knob(-4);
  r.tap(180, kOfflineFormRowY[0]);
  TEST_ASSERT_EQUAL((int)OfflineForm::Players, r.app.offlineForm().focus);
  r.start();
  TEST_ASSERT_EQUAL_STRING("20,20", r.lives().c_str());
  TEST_ASSERT_EQUAL(4, r.app.form().players);  // the online form is its own
}

void test_replace_warning() {
  const std::string saved = "1;20;0;20,13";
  Rig r(false, WifiState::Connecting, saved);
  auto toWarning = [&]() {
    r.button();
    r.knob(1);
    r.tap();
    r.on(Screen::OfflineNew);
    r.start();
    r.on(Screen::OfflineReplace);
    TEST_ASSERT_FALSE(r.app.offlineReplaceFocused());
  };
  auto untouched = [&]() {
    r.on(Screen::OfflineNew);
    TEST_ASSERT_EQUAL_STRING("20,13", r.lives().c_str());
    TEST_ASSERT_EQUAL_STRING(saved.c_str(), r.storage.offline.c_str());
    TEST_ASSERT_EQUAL(0, r.storage.offlineTries);
    r.back();
    r.back();
  };
  toWarning();
  r.tap();  // Keep has the focus
  untouched();
  toWarning();
  r.knob(1);
  TEST_ASSERT_TRUE(r.app.offlineReplaceFocused());
  r.knob(-1);
  r.tap();
  untouched();
  toWarning();
  r.knob(1);
  r.back();  // even with Replace focused
  untouched();
  toWarning();
  r.knob(1);
  r.back(GestureType::LongPress);
  untouched();
  const int keep = kOfflineReplaceRows[0].y, del = kOfflineReplaceRows[1].y;
  toWarning();
  r.knob(1);
  r.tap(180, keep);  // where the tap lands counts, not the focus
  untouched();
  // Off the rows - above, between, below, beside - nothing happens, whatever has the focus.
  toWarning();
  for (bool rep : {false, true}) {
    r.knob(rep ? 1 : -1);
    for (int y : {40, 142, (keep + del) / 2, 296, 340}) r.tap(180, y);
    r.tap(20, keep);
    r.tap(340, del);
    r.on(Screen::OfflineReplace);
    TEST_ASSERT_EQUAL(rep, r.app.offlineReplaceFocused());
    TEST_ASSERT_EQUAL(0, r.storage.offlineTries);
  }
  r.back();
  untouched();
  // The first tap on "Delete" only moves the focus there, the second one deletes.
  toWarning();
  uint32_t rev = r.app.revision();
  r.tap(180, del);
  r.on(Screen::OfflineReplace);
  TEST_ASSERT_TRUE(r.app.offlineReplaceFocused());
  TEST_ASSERT_TRUE(r.app.revision() != rev);  // redrawn
  TEST_ASSERT_EQUAL_STRING("20,13", r.lives().c_str());
  TEST_ASSERT_EQUAL(0, r.storage.offlineTries);
  r.tap(180, del);
  r.on(Screen::OfflineGame);
  TEST_ASSERT_EQUAL_STRING("1;40;0;40,40,40,40", r.storage.offline.c_str());
  TEST_ASSERT_EQUAL(1, r.storage.offlineSaves);
  // With the knob: one tap.
  r.back();
  toWarning();
  r.knob(1);
  r.tap(180, del);
  r.on(Screen::OfflineGame);
}

void test_corrupt_save_is_no_save() {
  Rig r(false, WifiState::Connecting, "1;40;0;40,40;junk");
  TEST_ASSERT_EQUAL(1, r.count("OFFLINE_BAD"));
  r.button();
  r.on(Screen::OfflineNew);
  r.start();
  r.on(Screen::OfflineGame);  // nothing to warn about
}

void test_save_is_debounced() {
  Rig r(false, WifiState::Connecting);
  r.button();
  r.start();
  TEST_ASSERT_EQUAL(1, r.storage.offlineSaves);
  r.knob(-1);
  r.tick(1000);
  r.knob(-1);
  r.tick(1999);
  TEST_ASSERT_EQUAL(1, r.storage.offlineSaves);
  r.tick(1);
  TEST_ASSERT_EQUAL(2, r.storage.offlineSaves);
  TEST_ASSERT_EQUAL_STRING("1;40;0;38,40,40,40", r.storage.offline.c_str());
  r.tick(60000);
  TEST_ASSERT_EQUAL(2, r.storage.offlineSaves);
  // Turning without a pause: every ~10 s.
  for (int i = 0; i < 100; i++) {
    r.knob(1);
    r.tick(250);
  }
  TEST_ASSERT_EQUAL(4, r.storage.offlineSaves);
  r.tick(2000);
  TEST_ASSERT_EQUAL(5, r.storage.offlineSaves);
  // There and back again isn't a change.
  r.knob(1);
  r.knob(-1);
  r.tick(5000);
  TEST_ASSERT_EQUAL(5, r.storage.offlineSaves);
  // Leaving saves at once.
  r.knob(1);
  r.back();
  TEST_ASSERT_EQUAL(6, r.storage.offlineSaves);
  r.tick(20000);
  TEST_ASSERT_EQUAL(6, r.storage.offlineTries);
}

void test_failed_save_is_retried_slowly() {
  Rig r(false, WifiState::Connecting);
  r.storage.offlineFails = true;
  r.button();
  r.start();
  r.on(Screen::OfflineGame);  // playable all the same
  TEST_ASSERT_EQUAL_STRING("Couldn't save the local game", r.app.message(r.now).c_str());
  TEST_ASSERT_EQUAL(1, r.storage.offlineTries);
  for (int i = 0; i < 119; i++) {  // turning for 29.75 s
    r.knob(1);
    r.tick(250);
  }
  TEST_ASSERT_EQUAL(1, r.storage.offlineTries);
  r.tick(5000);
  TEST_ASSERT_EQUAL(2, r.storage.offlineTries);
  TEST_ASSERT_EQUAL_STRING("", r.app.message(r.now).c_str());  // said once
  r.back();  // leaving tries at once, and says so again
  TEST_ASSERT_EQUAL(3, r.storage.offlineTries);
  TEST_ASSERT_TRUE(!r.app.message(r.now).empty());
  r.storage.offlineFails = false;
  r.tick(29000);
  TEST_ASSERT_EQUAL(3, r.storage.offlineTries);
  r.tick(1000);  // also with the game closed
  TEST_ASSERT_EQUAL_STRING("1;40;0;159,40,40,40", r.storage.offline.c_str());
  r.tick(60000);
  TEST_ASSERT_EQUAL(4, r.storage.offlineTries);
}

void test_survives_a_reboot() {
  Rig a(false, WifiState::Portal);
  a.button();
  a.start();
  a.tap(180, 40);  // seat 3 (12 o'clock)
  a.knob(-7);
  a.tick(2000);
  Rig b(false, WifiState::Connecting, a.storage.offline);  // no goodbye: the power went
  b.on(Screen::WifiConnecting);
  b.button();
  b.tap();
  b.on(Screen::OfflineGame);
  TEST_ASSERT_EQUAL_STRING("40,40,33,40", b.lives().c_str());
  TEST_ASSERT_EQUAL(2, b.app.offlineGame().selected());
}

// ---- everything else goes on underneath ------------------------------------------------

void test_wifi_changes_do_not_leave_the_game() {
  Rig r(false, WifiState::Portal);
  r.button();
  r.start();
  for (WifiState w : {WifiState::Connecting, WifiState::Up, WifiState::Connecting, WifiState::Portal, WifiState::Up}) {
    r.app.setWifi(w, r.now);
    r.tick(500);
    r.on(Screen::OfflineGame);
    r.knob(-1);
  }
  TEST_ASSERT_EQUAL_STRING("35,40,40,40", r.lives().c_str());
  TEST_ASSERT_EQUAL(0, (int)r.app.unsentChanges());
  r.back();
  r.on(Screen::Pairing);
}

void test_pairing_goes_on_but_no_new_code() {
  Rig r(false, WifiState::Up);
  r.button();
  r.start();
  TEST_ASSERT_TRUE(r.idle());  // nobody would see the code
  r.back();
  r.expect(Channel::Main, "/pair");
  r.answer(Channel::Main, 200, pairJson());
  r.button();
  r.tap();
  r.on(Screen::OfflineGame);
  r.tick(5000);
  r.expect(Channel::Main, "/token");
  r.answer(Channel::Main, 200, "{\"status\":\"pending\"}");
  r.tick(5000);
  r.expect(Channel::Main, "/token");
  r.answer(Channel::Main, 200, approvedJson());  // approved mid-game
  r.on(Screen::OfflineGame);
  TEST_ASSERT_TRUE(r.app.paired());
  r.tick(20000);
  TEST_ASSERT_TRUE(r.idle());  // the list isn't on screen
  r.back();
  r.on(Screen::Picker);
  r.list({42});
  // An expired code isn't replaced either until the game is left.
  Rig e(false, WifiState::Up);
  e.expect(Channel::Main, "/pair");
  e.answer(Channel::Main, 200, pairJson());
  e.button();
  e.start();
  e.tick(5000);
  e.expect(Channel::Main, "/token");
  e.answer(Channel::Main, 401);
  e.on(Screen::OfflineGame);
  TEST_ASSERT_TRUE(e.idle());
  e.back();
  e.expect(Channel::Main, "/pair");
}

void test_server_game_drains_without_polling() {
  Rig r(true, WifiState::Up);
  r.list({42});
  r.tap();
  r.on(Screen::Game);
  r.knob(-3);
  // The hotspot opens over a server game that lost its Wi-Fi.
  r.app.setWifi(WifiState::Portal, r.now);
  r.button();
  r.start();
  r.app.setWifi(WifiState::Up, r.now);
  r.tick(1000);
  r.expect(Channel::Main, "/games/42/players/101/life");
  HttpRequest q;
  TEST_ASSERT_FALSE(r.next(Channel::Poll, q));
  // Its game is gone and has to be read: that goes on too.
  r.answer(Channel::Main, 409, "{\"code\":\"game_finished\"}");
  r.expect(Channel::Main, "/games/42?wait=0");
  r.answer(Channel::Main, 200, "{\"changed\":true,\"game\":" + gameJson(42, "v2", {40, 40}, "finished") + "}");
  r.on(Screen::OfflineGame);
  TEST_ASSERT_TRUE(r.idle());
  TEST_ASSERT_EQUAL_STRING("40,40,40,40", r.lives().c_str());
  r.back();
  r.on(Screen::Finished);
}

void test_poll_answer_and_resume_polling() {
  Rig r(true, WifiState::Up);
  r.list({42});
  r.tap();
  r.expect(Channel::Poll, "/games/42?since=v1&wait=25");
  r.app.setWifi(WifiState::Portal, r.now);
  r.button();
  r.app.setWifi(WifiState::Up, r.now);
  r.answer(Channel::Poll, 200, "{\"changed\":true,\"game\":" + gameJson(42, "v2", {30, 40}) + "}");
  r.on(Screen::OfflineNew);
  TEST_ASSERT_TRUE(r.idle());
  r.back();
  r.on(Screen::Game);
  TEST_ASSERT_EQUAL(30, r.app.openSync()->displayLife(0));
  r.expect(Channel::Poll, "/games/42?since=v2&wait=25");
}

void test_kept_through_wipe_and_server_change() {
  Rig r(true, WifiState::Up, "1;20;0;20,13");
  r.expect(Channel::Main, "/games?limit=12");
  r.knob(1);
  r.tap();
  r.tap();
  r.on(Screen::OfflineGame);
  r.answer(Channel::Main, 401);  // removed in the app
  TEST_ASSERT_FALSE(r.app.paired());
  TEST_ASSERT_EQUAL(1, r.storage.clears);
  r.on(Screen::OfflineGame);
  r.app.setServer("https://new.example", r.now);
  r.on(Screen::OfflineGame);
  r.knob(1);
  r.tick(2000);
  TEST_ASSERT_EQUAL_STRING("1;20;0;21,13", r.storage.offline.c_str());
  r.back();
  r.on(Screen::Pairing);
  // "Forget pairing" keeps it too.
  Rig f(true, WifiState::Up, "1;20;0;20,13");
  f.back(GestureType::LongPress);
  f.on(Screen::Settings);
  f.knob(5);
  TEST_ASSERT_TRUE(f.app.settingsRow(f.app.settingsFocus()) == SettingsRow::Forget);
  f.tap();
  TEST_ASSERT_FALSE(f.app.paired());
  TEST_ASSERT_EQUAL_STRING("1;20;0;20,13", f.storage.offline.c_str());
  f.button();
  f.on(Screen::OfflineMenu);
}

// The two settings that outlive the pairing don't get in each other's way.
void test_brightness_and_game_are_kept_side_by_side() {
  Rig a(true, WifiState::Up, "1;20;1;20,13");
  a.list({42});
  auto settings = [](Rig& r) { r.back(GestureType::LongPress); };
  settings(a);
  a.on(Screen::Settings);
  a.knob(4);
  a.tap();
  a.knob(-1);
  TEST_ASSERT_TRUE(a.app.editing(SettingsRow::LedBrightness));
  // The hotspot opens, and the game is resumed before the edit was finished.
  a.app.setWifi(WifiState::Portal, a.now);
  a.button();
  a.on(Screen::OfflineMenu);
  a.tap(180, kOfflineMenuRows[0].y);
  a.on(Screen::OfflineGame);
  a.knob(-2);  // the seat's total, not the brightness
  TEST_ASSERT_EQUAL(10, a.app.ledBrightness());
  TEST_ASSERT_EQUAL_STRING("20,11", a.lives().c_str());
  a.tick(3000);
  TEST_ASSERT_FALSE(a.app.editing(SettingsRow::LedBrightness));
  TEST_ASSERT_EQUAL(1, a.storage.ledSaves);
  TEST_ASSERT_EQUAL(10, a.storage.led);
  TEST_ASSERT_EQUAL_STRING("1;20;1;20,11", a.storage.offline.c_str());

  Rig b(true, WifiState::Up, a.storage.offline, a.storage.led);
  TEST_ASSERT_EQUAL(10, b.app.ledBrightness());
  TEST_ASSERT_EQUAL_STRING("20,11", b.lives().c_str());
  // Neither goes with the pairing or the server.
  settings(b);
  b.knob(5);
  TEST_ASSERT_TRUE(b.app.settingsRow(b.app.settingsFocus()) == SettingsRow::Forget);
  b.tap();
  TEST_ASSERT_FALSE(b.app.paired());
  b.app.setServer("https://other.example", b.now);
  TEST_ASSERT_EQUAL(10, b.app.ledBrightness());
  TEST_ASSERT_EQUAL_STRING("20,11", b.lives().c_str());
  TEST_ASSERT_EQUAL(0, b.storage.ledSaves + b.storage.offlineTries);
}

void test_running_change_clears() {
  Rig r(false, WifiState::Connecting);
  r.button();
  r.start();
  r.knob(-3);
  r.tick(1500);
  r.knob(-1);
  r.tick(1999);
  TEST_ASSERT_EQUAL(-4, r.app.offlineGame().delta(0));
  uint32_t rev = r.app.revision();
  r.tick(1);
  TEST_ASSERT_EQUAL(0, r.app.offlineGame().delta(0));
  TEST_ASSERT_TRUE(r.app.revision() != rev);  // and it is drawn
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_game_turns_and_clamps);
  RUN_TEST(test_encode_round_trip);
  RUN_TEST(test_decode_refuses_anything_else);
  RUN_TEST(test_from_every_unpaired_screen);
  RUN_TEST(test_other_gestures_still_work);
  RUN_TEST(test_overlay_gestures_never_reach_the_portal);
  RUN_TEST(test_from_the_picker);
  RUN_TEST(test_deleted_game_does_not_shift_the_focus_onto_it);
  RUN_TEST(test_from_the_picker_while_starting);
  RUN_TEST(test_menu_resume_new_back);
  RUN_TEST(test_menu_rows_by_tap);
  RUN_TEST(test_form);
  RUN_TEST(test_replace_warning);
  RUN_TEST(test_corrupt_save_is_no_save);
  RUN_TEST(test_save_is_debounced);
  RUN_TEST(test_failed_save_is_retried_slowly);
  RUN_TEST(test_survives_a_reboot);
  RUN_TEST(test_wifi_changes_do_not_leave_the_game);
  RUN_TEST(test_pairing_goes_on_but_no_new_code);
  RUN_TEST(test_server_game_drains_without_polling);
  RUN_TEST(test_poll_answer_and_resume_polling);
  RUN_TEST(test_kept_through_wipe_and_server_change);
  RUN_TEST(test_brightness_and_game_are_kept_side_by_side);
  RUN_TEST(test_running_change_clears);
  return UNITY_END();
}
