// Host tests: voice prints - the recording's clean-up, and the whole flow driven
// through App: listen, transcribe, assist, review, print, and all the ways out.
#include <unity.h>

#include <cmath>
#include <string>
#include <vector>

#include "app.h"
#include "fixtures.h"
#include "voice_audio.h"

using namespace tcgd;

void setUp() {}
void tearDown() {}

namespace {

const std::string kServer = "https://t.example";
const std::string kToken = "tcgd_" + std::string(64, 'b');
#define EXPECT_SCREEN(want, app) TEST_ASSERT_EQUAL_STRING(want, screenName((app).screen()))

std::string proposal(const std::string& id, const std::string& title, int copies = 1) {
  return "{\"id\":\"" + id + "\",\"title\":\"" + title + "\",\"detail\":\"Token\",\"copies\":" + std::to_string(copies) + "}";
}
std::string assistJson(const std::string& proposals, bool twoPrinters = false) {
  return std::string("{\"message\":\"Here you go.\",\"printers\":[{\"id\":3,\"name\":\"Kitchen\",\"online\":true}") +
         (twoPrinters ? ",{\"id\":4,\"name\":\"Attic\",\"online\":false}" : "") + "],\"proposals\":[" + proposals + "]}";
}
const std::string kPrinted = "{\"duplicate\":false,\"job_id\":41}";

struct Rig {
  FakeStorage storage;
  FakeRng rng;
  std::vector<std::string> logs;
  App app;
  uint64_t now = 1000;
  std::vector<int16_t> pcm = std::vector<int16_t>(16000, 1000);
  static AppConfig config(bool mic) {
    AppConfig c;
    c.mic = mic;
    return c;
  }
  explicit Rig(int seats = 4, const std::string& flag = ",\"voice_print\":true", bool mic = true)
      : app(config(mic), storage, rng, [this](const std::string& s) { logs.push_back(s); }) {
    StoredSettings s;
    s.server = s.tokenServer = kServer;
    s.token = kToken;
    s.deviceId = 12;
    s.deviceName = "Kitchen table";
    app.begin(s, now);
    app.setWifi(WifiState::Up, now);
    expect(Channel::Main, "GET", "/games?limit=12");
    answer(Channel::Main, 200, "{\"games\":[" + gameJson(42, "v1", std::vector<int>(seats, 40)) + "]" + flag + "}");
    tap(180, 180);
    EXPECT_SCREEN("game", app);
  }
  bool next(Channel ch, HttpRequest& r) {
    uint32_t t;
    return app.nextRequest(ch, now, r, t);
  }
  bool idle(Channel ch = Channel::Voice) {
    HttpRequest r;
    return !next(ch, r);
  }
  HttpRequest expect(Channel ch, const char* method, const std::string& path) {
    HttpRequest r;
    bool ok = next(ch, r);
    TEST_ASSERT_TRUE_MESSAGE(ok, ("no request, expected " + path).c_str());
    TEST_ASSERT_EQUAL_STRING(method, r.method);
    TEST_ASSERT_EQUAL_STRING(path.c_str(), r.path.c_str());
    if (ch == Channel::Voice) {
      TEST_ASSERT_EQUAL_STRING(kToken.c_str(), r.bearer.c_str());
      TEST_ASSERT_EQUAL_STRING(kServer.c_str(), r.server.c_str());
      TEST_ASSERT_TRUE(idle());  // one at a time
    }
    return r;
  }
  HttpRequest expectVoice(const std::string& path) { return expect(Channel::Voice, "POST", path); }
  void answer(Channel ch, int status, const std::string& body = "", uint32_t retryAfter = 0) {
    app.onResponse(ch, resp(status, body, retryAfter), now);
  }
  void voice(int status, const std::string& body = "", uint32_t retryAfter = 0) {
    answer(Channel::Voice, status, body, retryAfter);
  }
  void tick(uint64_t ms) {
    now += ms;
    app.tick(now);
  }
  void tap(int x, int y) { gesture(GestureType::Tap, x, y); }
  void gesture(GestureType t, int x = 180, int y = 180) {
    Gesture g;
    g.type = t;
    g.x = x;
    g.y = y;
    app.onGesture(g, now);
  }
  void left() { button(-1); }
  void right() { button(1); }
  void button(int side) {
    tick(1000);  // past the guard against a tap meant for the page before
    tap(180 + side * kVoiceButtonDx, kVoiceButtonY);
  }
  int logged(const std::string& prefix) const {
    int n = 0;
    for (const auto& l : logs) n += l.compare(0, prefix.size(), prefix) == 0;
    return n;
  }
  bool toast(const std::string& part) const { return app.message(now).find(part) != std::string::npos; }
  bool said(const std::string& part) const { return app.voice().message().find(part) != std::string::npos; }

  void listen() {
    tap(180, 180);
    EXPECT_SCREEN("voice-listening", app);
    TEST_ASSERT_TRUE(app.voice().mic() != 0);
  }
  // Listens for `ms` and hands the clip over, as the platform does.
  void record(uint32_t ms = 1000, bool silent = false) {
    listen();
    uint32_t rec = app.voice().mic();
    app.onMicLevel(rec, ms, 60, now);
    tap(180, 180);
    EXPECT_SCREEN("voice-working", app);
    TEST_ASSERT_EQUAL(0, (int)app.voice().mic());
    pcm.assign(ms * 16, 1000);
    app.onMicClip(rec, pcm.data(), pcm.size(), silent, now);
  }
  void toReview(const std::string& proposals, bool twoPrinters = false) {
    record();
    expectVoice("/games/42/voice/transcribe");
    voice(200, "{\"text\":\"two humans\"}");
    expectVoice("/games/42/voice/assist");
    voice(200, assistJson(proposals, twoPrinters));
    EXPECT_SCREEN("voice-review", app);
  }
  // The outcomes, one letter each.
  std::string outcomes() const {
    std::string s;
    for (const PrintLine& l : app.voice().lines()) s += "WQRUN"[(int)l.outcome];
    return s;
  }
};

std::vector<int16_t> tone(int ms, float amp, float dc, float hz = 300) {
  std::vector<int16_t> v;
  for (int i = 0; i < ms * 16; i++) v.push_back((int16_t)(dc + amp * std::sin(2 * M_PI * hz * i / kVoiceRate)));
  return v;
}

}  // namespace

// ---- audio -------------------------------------------------------------------------------

void test_recorder_cleans_up() {
  std::vector<int16_t> buf(kVoiceMaxSamples);
  VoiceRecorder r;
  r.begin(buf.data(), buf.size());
  std::vector<int16_t> in = tone(1150, 700, 1360);
  for (size_t i = 0; i < in.size(); i += 256) r.feed(&in[i], std::min<size_t>(256, in.size() - i));
  TEST_ASSERT_EQUAL(1000, (int)r.ms());  // the first 150 ms are dropped
  TEST_ASSERT_TRUE(r.settled() && !r.full() && !r.silent());
  TEST_ASSERT_INT_WITHIN(15, 495, r.loudness());  // 700 / sqrt 2, the offset gone
  TEST_ASSERT_TRUE(r.level() > 30 && r.level() < 70);
  r.finish();
  double sum = 0, sq = 0;
  for (size_t i = 0; i < r.count(); i++) sum += buf[i], sq += (double)buf[i] * buf[i];
  TEST_ASSERT_INT_WITHIN(60, 0, (int)(sum / r.count()));
  TEST_ASSERT_INT_WITHIN(400, VoiceRecorder::kTargetRms, (int)std::sqrt(sq / r.count()));
}

void test_recorder_silence_knocks_and_limits() {
  std::vector<int16_t> buf(kVoiceMaxSamples);
  VoiceRecorder r;
  r.begin(buf.data(), buf.size());
  TEST_ASSERT_TRUE(r.silent());  // nothing at all
  r.finish();
  std::vector<int16_t> quiet = tone(1000, 20, 1360), knock = tone(60, 20000, 1360);
  r.feed(quiet.data(), quiet.size());
  r.feed(knock.data(), knock.size());  // the tap that stops it
  r.feed(quiet.data(), quiet.size());
  TEST_ASSERT_TRUE(r.silent());

  // Loud speech overflows nothing: clipped, never wrapped around.
  r.begin(buf.data(), buf.size());
  std::vector<int16_t> speech = tone(2000, 900, 0);
  r.feed(speech.data(), speech.size());
  std::vector<int16_t> shout = tone(20, 30000, 0);
  size_t from = r.count();
  r.feed(shout.data(), shout.size());
  r.finish();
  int peak = 0;
  for (size_t i = from; i < r.count(); i++) {
    peak = std::max(peak, std::abs((int)buf[i]));
    if (std::abs((int)shout[i - from]) > 15000) TEST_ASSERT_TRUE((buf[i] > 0) == (shout[i - from] > 0));
  }
  TEST_ASSERT_TRUE(peak >= 32767);

  // Full after exactly ten seconds, 320 000 bytes.
  r.begin(buf.data(), buf.size());
  bool more = true;
  int fed = 0;
  for (; more && fed < 20000; fed += 1000) more = r.feed(quiet.data(), quiet.size());
  TEST_ASSERT_FALSE(more);
  TEST_ASSERT_TRUE(r.full());
  TEST_ASSERT_EQUAL(10000, (int)r.ms());
  TEST_ASSERT_EQUAL(320000, (int)(r.count() * 2));
  TEST_ASSERT_EQUAL(0, voiceLevel(0));
  TEST_ASSERT_EQUAL(100, voiceLevel(32767));
}

// ---- when it is offered -----------------------------------------------------------------

void test_only_where_it_works() {
  struct Case {
    const char* flag;
    bool mic, want;
  };
  for (const Case& c : {Case{",\"voice_print\":true", true, true}, Case{",\"voice_print\":false", true, false},
                        Case{"", true, false}, Case{",\"voice_print\":\"yes\"", true, false},
                        Case{",\"voice_print\":true", false, false}}) {
    Rig r(4, c.flag, c.mic);
    TEST_ASSERT_EQUAL(c.want, r.app.voiceAvailable());
    uint32_t rev = r.app.revision();
    r.tap(180, 180);
    EXPECT_SCREEN(c.want ? "voice-listening" : "game", r.app);
    if (!c.want) TEST_ASSERT_EQUAL(rev, r.app.revision());  // nothing happens at all
    TEST_ASSERT_TRUE(r.idle());
  }
  // No Wi-Fi: says why, where the disc is; with 2 seats the middle is a seat again.
  Rig r;
  r.app.setWifi(WifiState::Connecting, r.now);
  TEST_ASSERT_FALSE(r.app.voiceAvailable());
  r.tap(180, 180);
  EXPECT_SCREEN("game", r.app);
  TEST_ASSERT_TRUE(r.toast("No Wi-Fi"));
  Rig two(2);
  two.app.setWifi(WifiState::Connecting, two.now);
  two.tap(180, 170);
  EXPECT_SCREEN("game", two.app);
  TEST_ASSERT_EQUAL(1, two.app.selectedSeatIndex());
}

void test_mic_spot_per_layout() {
  for (int n = 1; n <= 12; n++) {
    Rig r(n);
    MicSpot m = micSpot(r.app.layout());
    r.tap(m.x, m.y);
    EXPECT_SCREEN("voice-listening", r.app);
    // Every seat is still selected by a tap on its total.
    for (int i = 0; i < n; i++) {
      Rig q(n);
      const SeatRegion& s = q.app.layout().regions[i];
      TEST_ASSERT_FALSE(micAt(q.app.layout(), s.labelX, s.labelY));
      q.tap((int)s.labelX, (int)s.labelY);
      EXPECT_SCREEN("game", q.app);
      TEST_ASSERT_EQUAL(i, q.app.selectedSeatIndex());
    }
  }
}

// ---- the way through -----------------------------------------------------------------------

void test_happy_path() {
  Rig r;
  r.record(1500);
  HttpRequest q = r.expectVoice("/games/42/voice/transcribe");
  TEST_ASSERT_EQUAL_STRING("audio/pcm", q.contentType);
  TEST_ASSERT_TRUE(q.data == (const uint8_t*)r.pcm.data());  // borrowed, not copied
  TEST_ASSERT_EQUAL(48000, (int)q.dataLen);
  TEST_ASSERT_TRUE(q.body.empty());
  r.voice(200, "{\"text\":\"two \\\"humans\\\"\"}");
  TEST_ASSERT_EQUAL_STRING("two \"humans\"", r.app.voice().heard().c_str());
  q = r.expectVoice("/games/42/voice/assist");
  TEST_ASSERT_EQUAL_STRING("application/json", q.contentType);
  TEST_ASSERT_TRUE(q.data == nullptr);
  TEST_ASSERT_EQUAL_STRING("{\"request\":\"two \\\"humans\\\"\"}", q.body.c_str());
  r.tick(44000);  // the assistant takes its time
  EXPECT_SCREEN("voice-working", r.app);
  r.voice(200, assistJson(proposal("a-1", "Human", 2) + "," + proposal("b_2", "Clue"), true));
  EXPECT_SCREEN("voice-review", r.app);

  // Copies 0-10 on the knob, a page each; nothing is sent.
  r.app.onKnob(20, r.now);
  TEST_ASSERT_EQUAL(10, r.app.voice().reply().proposals[0].copies);
  r.app.onKnob(-20, r.now);
  TEST_ASSERT_EQUAL(0, r.app.voice().reply().proposals[0].copies);
  r.app.onKnob(3, r.now);
  TEST_ASSERT_EQUAL_STRING("Kitchen", r.app.voice().printer().name.c_str());
  r.tap(180, kVoicePrinterRow.y);
  TEST_ASSERT_EQUAL_STRING("Attic", r.app.voice().printer().name.c_str());
  r.tap(180, kVoicePrinterRow.y);
  r.right();
  TEST_ASSERT_EQUAL(1, r.app.voice().page());
  r.gesture(GestureType::SwipeRight);
  TEST_ASSERT_EQUAL(0, r.app.voice().page());
  r.right();
  TEST_ASSERT_TRUE(r.idle());
  TEST_ASSERT_EQUAL(40, r.app.openSync()->displayLife(0));  // the knob was not for the life total

  r.right();
  EXPECT_SCREEN("voice-printing", r.app);
  q = r.expectVoice("/voice/proposals/a-1/print");
  TEST_ASSERT_EQUAL_STRING("{\"printer_id\":3,\"copies\":3}", q.body.c_str());
  r.voice(200, kPrinted);
  r.expectVoice("/voice/proposals/b_2/print");
  r.voice(200, kPrinted);
  EXPECT_SCREEN("voice-result", r.app);
  TEST_ASSERT_TRUE(r.app.voice().state() == VoiceState::Sent);
  r.tick(5000);
  EXPECT_SCREEN("game", r.app);
  TEST_ASSERT_TRUE(r.idle());
  TEST_ASSERT_FALSE(r.app.voiceBusy());
}

void test_skipped_are_not_sent() {
  Rig r;
  r.toReview(proposal("a", "Human") + "," + proposal("b", "Clue"));
  r.app.onKnob(-1, r.now);
  r.right();
  r.right();
  r.expectVoice("/voice/proposals/b/print");
  r.voice(200, kPrinted);
  TEST_ASSERT_EQUAL_STRING("Q", r.outcomes().c_str());

  Rig none;
  none.toReview(proposal("a", "Human"));
  none.app.onKnob(-1, none.now);
  none.right();
  EXPECT_SCREEN("voice-review", none.app);
  TEST_ASSERT_TRUE(none.toast("Nothing to print"));
  TEST_ASSERT_TRUE(none.idle());
}

void test_a_second_tap_does_not_print() {
  Rig r;
  r.record();
  r.expectVoice("/games/42/voice/transcribe");
  r.voice(200, "{\"text\":\"x\"}");
  r.expectVoice("/games/42/voice/assist");
  r.voice(200, assistJson(proposal("a", "Human") + "," + proposal("b", "Clue")));
  int x = 180 + kVoiceButtonDx;
  r.tap(x, kVoiceButtonY);  // the review came up under the finger
  TEST_ASSERT_EQUAL(0, r.app.voice().page());
  r.right();
  r.tick(100);
  r.tap(x, kVoiceButtonY);  // a double tap on Next isn't Print
  EXPECT_SCREEN("voice-review", r.app);
  TEST_ASSERT_TRUE(r.idle());
}

void test_listening_ends() {
  {  // by itself
    Rig r;
    r.listen();
    uint32_t rec = r.app.voice().mic();
    for (uint32_t ms = 1000; ms < 10000; ms += 1000) {
      r.tick(1000);
      r.app.onMicLevel(rec, ms, 50, r.now);
    }
    TEST_ASSERT_EQUAL(1000, (int)r.app.voice().msLeft());
    EXPECT_SCREEN("voice-listening", r.app);
    r.app.onMicLevel(rec, 10000, 50, r.now);
    EXPECT_SCREEN("voice-working", r.app);
  }
  {  // too short, silent: nothing is sent
    Rig r;
    r.record(80);
    EXPECT_SCREEN("voice-message", r.app);
    TEST_ASSERT_TRUE(r.said("too short") && r.idle());
    r.right();
    EXPECT_SCREEN("game", r.app);
    r.record(1000, true);
    TEST_ASSERT_TRUE(r.said("Nothing was heard") && r.idle());
    r.left();  // try again
    EXPECT_SCREEN("voice-listening", r.app);
  }
  for (GestureType t : {GestureType::LongPress, GestureType::SwipeRight}) {
    Rig r;
    r.listen();
    uint32_t rec = r.app.voice().mic();
    r.gesture(t);
    EXPECT_SCREEN("game", r.app);
    r.app.onMicClip(rec, r.pcm.data(), r.pcm.size(), false, r.now);  // arrives all the same
    TEST_ASSERT_TRUE(r.idle());
    EXPECT_SCREEN("game", r.app);
  }
  {  // a microphone that delivers nothing, and one that refuses
    Rig r;
    r.listen();
    r.tick(3000);
    EXPECT_SCREEN("voice-message", r.app);
    r.left();
    r.app.onMicFailed(r.app.voice().mic(), "not enough memory", r.now);
    TEST_ASSERT_TRUE(r.said("not enough memory") && r.idle());
  }
}

// ---- failures ---------------------------------------------------------------------------------

void test_paid_requests_are_never_repeated() {
  struct Case {
    int status;
    const char* body;
    uint32_t retryAfter;
    const char* say;
  };
  const Case cases[] = {
      {409, "{\"error\":\"Pair a printer first.\",\"code\":\"no_printer\"}", 0, "Pair a printer first."},
      {404, "{\"error\":\"Not here.\"}", 0, "Not here."},
      {422, "{\"error\":\"Couldn't hear anything.\"}", 0, "Couldn't hear"},
      {429, "{\"error\":\"That's enough for today.\"}", 300, "That's enough for today. Try again in 5 min."},
      {503, "{\"error\":\"Busy.\"}", 0, "Busy."},
      {502, "<html>", 0, "error 502"},
      {200, "{}", 0, "made no sense"},
      {-1, "", 0, "No answer"},
  };
  for (bool assist : {false, true})
    for (const Case& c : cases) {
      Rig r;
      r.record();
      r.expectVoice("/games/42/voice/transcribe");
      if (assist) {
        r.voice(200, "{\"text\":\"x\"}");
        r.expectVoice("/games/42/voice/assist");
      }
      r.voice(c.status, c.body, c.retryAfter);
      EXPECT_SCREEN("voice-message", r.app);
      TEST_ASSERT_TRUE_MESSAGE(r.said(c.say), r.app.voice().message().c_str());
      for (int i = 0; i < 100; i++) {
        r.tick(500);
        TEST_ASSERT_TRUE(r.idle());
      }
      r.tick(20000);  // nobody looks
      EXPECT_SCREEN("game", r.app);
    }
}

void test_no_proposals_is_a_message() {
  Rig r;
  r.record();
  r.expectVoice("/games/42/voice/transcribe");
  r.voice(200, "{\"text\":\"x\"}");
  r.expectVoice("/games/42/voice/assist");
  r.voice(200, "{\"message\":\"No such card.\",\"printers\":[{\"id\":3,\"name\":\"K\",\"online\":true}],\"proposals\":[]}");
  EXPECT_SCREEN("voice-message", r.app);
  TEST_ASSERT_EQUAL_STRING("No such card.", r.app.voice().message().c_str());
}

void test_cancelled_answers_are_dropped() {
  Rig r;
  r.record();
  r.expectVoice("/games/42/voice/transcribe");
  r.gesture(GestureType::LongPress);
  EXPECT_SCREEN("game", r.app);
  TEST_ASSERT_TRUE(r.app.voice().abortRequest() && r.app.voiceBusy());  // it still borrows the recording
  r.tap(180, 180);  // so no new one yet
  EXPECT_SCREEN("game", r.app);
  TEST_ASSERT_TRUE(r.toast("Still cancelling"));
  r.voice(200, "{\"text\":\"late\"}");
  EXPECT_SCREEN("game", r.app);
  TEST_ASSERT_TRUE(r.idle());
  TEST_ASSERT_FALSE(r.app.voiceBusy());
  TEST_ASSERT_EQUAL(1, r.logged("VOICE_LATE"));

  r.record();
  r.expectVoice("/games/42/voice/transcribe");
  r.voice(200, "{\"text\":\"x\"}");
  r.expectVoice("/games/42/voice/assist");
  r.gesture(GestureType::SwipeRight);
  r.voice(200, assistJson(proposal("a", "Human")));
  EXPECT_SCREEN("game", r.app);
  TEST_ASSERT_TRUE(r.idle());
}

void test_abandoned_review_never_prints() {
  Rig r;
  r.toReview(proposal("a", "Human"));
  TEST_ASSERT_TRUE(r.app.keepAwake());
  r.tick(89000);
  EXPECT_SCREEN("voice-review", r.app);
  r.app.onKnob(1, r.now);  // still there
  r.tick(89000);
  EXPECT_SCREEN("voice-review", r.app);
  r.tick(1000);
  EXPECT_SCREEN("game", r.app);
  TEST_ASSERT_FALSE(r.app.keepAwake());
  TEST_ASSERT_TRUE(r.idle());
}

// ---- printing -------------------------------------------------------------------------------------

void test_lost_print_is_repeated_with_the_same_id() {
  Rig r;
  r.toReview(proposal("a", "Human", 2));
  r.right();
  std::string body = r.expectVoice("/voice/proposals/a/print").body;
  r.voice(-11);
  TEST_ASSERT_TRUE(r.idle());  // after a pause
  r.tick(2000);
  TEST_ASSERT_EQUAL_STRING(body.c_str(), r.expectVoice("/voice/proposals/a/print").body.c_str());
  r.voice(503, "{\"error\":\"busy\"}");
  r.tick(4000);
  r.expectVoice("/voice/proposals/a/print");
  r.voice(200, "{\"duplicate\":true,\"job_id\":41}");
  TEST_ASSERT_TRUE(r.app.voice().state() == VoiceState::Sent);
}

// Sends until the flow gives up; every attempt gets the answer.
static int runOut(Rig& r, int status, const std::string& body) {
  int tries = 0;
  for (int i = 0; i < 200 && r.app.voice().state() == VoiceState::Printing; i++) {
    HttpRequest q;
    if (r.next(Channel::Voice, q)) {
      TEST_ASSERT_EQUAL_STRING("/voice/proposals/a/print", q.path.c_str());
      tries++;
      r.voice(status, body);
    }
    r.tick(500);
  }
  return tries;
}

void test_print_gives_up_in_time() {
  {  // Lost every time: unknown, and the next one isn't sent into the void.
    Rig r;
    r.toReview(proposal("a", "Human") + "," + proposal("b", "Clue"));
    r.right();
    r.right();
    uint64_t from = r.now;
    TEST_ASSERT_TRUE(runOut(r, -11, "") >= 4);
    TEST_ASSERT_TRUE(r.now - from <= 32000);
    TEST_ASSERT_TRUE(r.app.voice().state() == VoiceState::Report);
    TEST_ASSERT_EQUAL_STRING("UN", r.outcomes().c_str());
  }
  {  // A proxy's 502 says nothing about the server behind it.
    Rig r;
    r.toReview(proposal("a", "Human"));
    r.right();
    runOut(r, 502, "<html>");
    TEST_ASSERT_EQUAL_STRING("U", r.outcomes().c_str());
  }
  {  // The API's own 503 does: nothing was queued.
    Rig r;
    r.toReview(proposal("a", "Human"));
    r.right();
    runOut(r, 503, "{\"error\":\"The printer service is down.\"}");
    TEST_ASSERT_EQUAL_STRING("R", r.outcomes().c_str());
    TEST_ASSERT_EQUAL_STRING("The printer service is down.", r.app.voice().lines()[0].why.c_str());
  }
}

void test_partial_failure_is_exact() {
  Rig r;
  r.toReview(proposal("a", "Human") + "," + proposal("b", "Clue") + "," + proposal("c", "Food"));
  r.right();
  r.right();
  r.right();
  r.expectVoice("/voice/proposals/a/print");
  r.voice(200, kPrinted);
  r.expectVoice("/voice/proposals/b/print");
  r.voice(404, "{\"error\":\"That expired.\",\"code\":\"proposal_expired\"}");
  r.expectVoice("/voice/proposals/c/print");
  r.voice(200, kPrinted);
  TEST_ASSERT_TRUE(r.app.voice().state() == VoiceState::Report);
  TEST_ASSERT_EQUAL_STRING("QRQ", r.outcomes().c_str());
  TEST_ASSERT_EQUAL_STRING("That expired.", r.app.voice().lines()[1].why.c_str());
  r.tap(180, kVoiceButtonY);  // too soon to have been read
  EXPECT_SCREEN("voice-result", r.app);
  r.button(0);
  EXPECT_SCREEN("game", r.app);
}

void test_refusal_after_a_lost_answer_is_unknown() {
  Rig r;
  r.toReview(proposal("a", "Human"));
  r.right();
  r.expectVoice("/voice/proposals/a/print");
  r.voice(-11);
  r.tick(2000);
  r.expectVoice("/voice/proposals/a/print");
  r.voice(404, "{\"error\":\"That expired.\",\"code\":\"proposal_expired\"}");
  TEST_ASSERT_EQUAL_STRING("U", r.outcomes().c_str());
}

void test_stop_while_printing() {
  Rig r;
  r.toReview(proposal("a", "Human") + "," + proposal("b", "Clue"));
  r.right();
  r.right();
  r.expectVoice("/voice/proposals/a/print");
  r.gesture(GestureType::LongPress);
  EXPECT_SCREEN("voice-printing", r.app);          // what is out is waited for
  TEST_ASSERT_FALSE(r.app.voice().abortRequest());
  r.voice(200, kPrinted);
  TEST_ASSERT_EQUAL_STRING("QN", r.outcomes().c_str());
  TEST_ASSERT_TRUE(r.idle());
}

// ---- the game underneath ------------------------------------------------------------------------------

void test_life_changes_and_polls_go_on() {
  Rig r;
  r.app.onKnob(-3, r.now);
  r.listen();
  HttpRequest q;
  for (int i = 0; i < 40 && !r.next(Channel::Main, q); i++) r.tick(100);
  TEST_ASSERT_EQUAL_STRING("/games/42/players/101/life", q.path.c_str());
  r.answer(Channel::Main, 200, lifeOk(gameJson(42, "v2", {37, 40, 40, 40})));
  EXPECT_SCREEN("voice-listening", r.app);
  r.next(Channel::Poll, q);
  TEST_ASSERT_TRUE(q.path.find("/games/42?") == 0);
  r.answer(Channel::Poll, 200, "{\"changed\":true,\"game\":" + gameJson(42, "v3", {37, 30, 40, 40}) + "}");
  EXPECT_SCREEN("voice-listening", r.app);
  TEST_ASSERT_EQUAL(30, r.app.openSync()->displayLife(1));
}

void test_game_over_underneath() {
  std::string over = "{\"changed\":true,\"game\":" + gameJson(42, "v9", {40, 0, 0, 0}, "finished") + "}";
  {
    Rig r;
    r.toReview(proposal("a", "Human"));
    r.expect(Channel::Poll, "GET", "/games/42?since=v1&wait=25");
    r.answer(Channel::Poll, 200, over);
    EXPECT_SCREEN("finished", r.app);
    TEST_ASSERT_TRUE(r.toast("nothing was printed"));
    TEST_ASSERT_TRUE(r.idle());
  }
  {  // what is already being printed is seen through
    Rig r;
    r.toReview(proposal("a", "Human"));
    r.expect(Channel::Poll, "GET", "/games/42?since=v1&wait=25");
    r.right();
    r.expectVoice("/voice/proposals/a/print");
    r.answer(Channel::Poll, 200, over);
    EXPECT_SCREEN("voice-printing", r.app);
    r.voice(200, kPrinted);
    EXPECT_SCREEN("voice-result", r.app);
    r.tick(5000);
    EXPECT_SCREEN("finished", r.app);
  }
  {  // deleted
    Rig r;
    r.listen();
    r.expect(Channel::Poll, "GET", "/games/42?since=v1&wait=25");
    r.answer(Channel::Poll, 404, "{\"error\":\"not found\"}");
    EXPECT_SCREEN("picker", r.app);
    TEST_ASSERT_EQUAL(0, (int)r.app.voice().mic());
  }
}

void test_unpaired_and_server_change() {
  for (int step = 0; step < 3; step++) {  // a 401 to each kind of request
    Rig r;
    if (step == 2) {
      r.toReview(proposal("a", "Human"));
      r.right();
      r.expectVoice("/voice/proposals/a/print");
    } else {
      r.record();
      r.expectVoice("/games/42/voice/transcribe");
      if (step == 1) {
        r.voice(200, "{\"text\":\"x\"}");
        r.expectVoice("/games/42/voice/assist");
      }
    }
    r.voice(401, "{\"error\":\"unauthorized\"}");
    EXPECT_SCREEN("pairing", r.app);
    TEST_ASSERT_EQUAL(1, r.storage.clears);
    TEST_ASSERT_TRUE(r.idle());
  }
  Rig r;
  r.record();
  r.expectVoice("/games/42/voice/transcribe");
  r.app.setServer("https://other.example", r.now);
  TEST_ASSERT_TRUE(r.app.voice().abortRequest());
  r.voice(401);  // the old server's: says nothing about the new one
  EXPECT_SCREEN("pairing", r.app);
  TEST_ASSERT_TRUE(r.idle());
  TEST_ASSERT_FALSE(r.app.voiceAvailable());
}

void test_wifi_loss() {
  {
    Rig r;
    r.listen();
    r.app.setWifi(WifiState::Connecting, r.now);
    EXPECT_SCREEN("voice-message", r.app);
    TEST_ASSERT_TRUE(r.said("Wi-Fi was lost"));
    r.left();  // not without Wi-Fi
    EXPECT_SCREEN("voice-message", r.app);
    TEST_ASSERT_TRUE(r.toast("No Wi-Fi"));
    r.app.setWifi(WifiState::Portal, r.now);
    EXPECT_SCREEN("wifi-setup", r.app);
  }
  {  // a review waits; prints are retried once it is back
    Rig r;
    r.toReview(proposal("a", "Human"));
    r.app.setWifi(WifiState::Connecting, r.now);
    r.right();
    EXPECT_SCREEN("voice-review", r.app);
    r.app.setWifi(WifiState::Up, r.now);
    r.right();
    r.app.setWifi(WifiState::Connecting, r.now);
    r.tick(2000);
    TEST_ASSERT_TRUE(r.idle());
    r.app.setWifi(WifiState::Up, r.now);
    r.expectVoice("/voice/proposals/a/print");
    r.voice(200, kPrinted);
    TEST_ASSERT_TRUE(r.app.voice().state() == VoiceState::Sent);
  }
  {  // never back in time: it was never sent
    Rig r;
    r.toReview(proposal("a", "Human"));
    r.right();
    r.app.setWifi(WifiState::Connecting, r.now);
    r.tick(30000);
    TEST_ASSERT_EQUAL_STRING("N", r.outcomes().c_str());
  }
}

// ---- a caller whose clock lags ------------------------------------------------------------------------

namespace {
// What loop() does with a time it read just before the voice task's last call.
void lateTick(Rig& r, uint64_t by = 1) { r.app.tick(r.now - by); }
void lateTap(Rig& r, int x, int y, uint64_t by = 1) {
  Gesture g;
  g.type = GestureType::Tap;
  g.x = x;
  g.y = y;
  r.app.onGesture(g, r.now - by);
}
constexpr int kRightX = 180 + kVoiceButtonDx, kLeftX = 180 - kVoiceButtonDx;
}  // namespace

void test_older_time_while_listening_and_working() {
  for (uint64_t by : {1, 50, 900}) {
    Rig r;
    r.listen();
    lateTick(r, by);
    EXPECT_SCREEN("voice-listening", r.app);
    r.tick(1000);
    uint32_t rec = r.app.voice().mic();
    r.app.onMicLevel(rec, 900, 50, r.now);
    lateTick(r, by);
    EXPECT_SCREEN("voice-listening", r.app);
    TEST_ASSERT_EQUAL(0, r.logged("VOICE_MIC_FAILED"));
    lateTap(r, 180, 180, by);
    EXPECT_SCREEN("voice-working", r.app);
    r.now += 5;
    r.app.onMicClip(rec, r.pcm.data(), r.pcm.size(), false, r.now);
    lateTick(r, by);
    r.expectVoice("/games/42/voice/transcribe");
    lateTick(r, by);
    r.now += 1000;
    r.voice(200, "{\"text\":\"x\"}");
    lateTick(r, by);
    EXPECT_SCREEN("voice-working", r.app);
    TEST_ASSERT_TRUE(r.app.voice().frame(r.now - by) < 10);  // the animation, too
    r.expectVoice("/games/42/voice/assist");
    lateTick(r, by);
    EXPECT_SCREEN("voice-working", r.app);
    TEST_ASSERT_FALSE(r.app.voice().abortRequest());
  }
}

void test_older_time_never_prints_or_closes() {
  for (uint64_t by : {1, 50, 900}) {
    Rig r;
    r.record();
    r.expectVoice("/games/42/voice/transcribe");
    r.now += 1000;
    r.voice(200, "{\"text\":\"x\"}");
    r.expectVoice("/games/42/voice/assist");
    r.now += 1000;
    r.voice(200, assistJson(proposal("a", "Human")));
    lateTick(r, by);
    EXPECT_SCREEN("voice-review", r.app);
    lateTap(r, kRightX, kVoiceButtonY, by);  // nobody has read it yet
    lateTap(r, kLeftX, kVoiceButtonY, by);
    EXPECT_SCREEN("voice-review", r.app);
    TEST_ASSERT_TRUE(r.idle());
    r.app.onKnob(1, r.now - by);
    lateTick(r, by);
    EXPECT_SCREEN("voice-review", r.app);
  }
}

void test_older_time_while_printing() {
  Rig r;
  r.toReview(proposal("a", "Human") + "," + proposal("b", "Clue"));
  r.right();
  r.right();
  lateTick(r);
  r.expectVoice("/voice/proposals/a/print");
  r.now += 500;
  r.voice(200, kPrinted);
  lateTick(r);  // the second one has only just begun
  EXPECT_SCREEN("voice-printing", r.app);
  r.expectVoice("/voice/proposals/b/print");
  r.now += 500;
  r.app.onResponse(Channel::Voice, resp(-11), r.now - 1);
  lateTick(r);
  EXPECT_SCREEN("voice-printing", r.app);
  r.tick(2000);
  r.expectVoice("/voice/proposals/b/print");
  r.voice(200, kPrinted);
  lateTick(r);
  lateTap(r, 180, 180);
  EXPECT_SCREEN("voice-result", r.app);
  TEST_ASSERT_EQUAL_STRING("QQ", r.outcomes().c_str());

  // The report and a message neither close nor take a tap at once.
  Rig q;
  q.toReview(proposal("a", "Human"));
  q.right();
  q.expectVoice("/voice/proposals/a/print");
  q.now += 500;
  q.voice(404, "{\"error\":\"not found\"}");
  lateTick(q);
  lateTap(q, 180, kVoiceButtonY);
  EXPECT_SCREEN("voice-result", q.app);
  Rig m;
  m.record();
  m.expectVoice("/games/42/voice/transcribe");
  m.now += 500;
  m.voice(503, "{\"error\":\"busy\"}");
  lateTick(m);
  lateTap(m, kRightX, kVoiceButtonY);
  lateTap(m, kLeftX, kVoiceButtonY);
  EXPECT_SCREEN("voice-message", m.app);
}

// ---- print_unknown, the whole message, sentences ---------------------------------------------------------

void test_print_unknown_is_a_lost_answer() {
  const std::string unknown = "{\"error\":\"it may or may not print\",\"code\":\"print_unknown\"}";
  {  // the same id again, and a 200 settles it
    Rig r;
    r.toReview(proposal("a", "Human"));
    r.right();
    std::string body = r.expectVoice("/voice/proposals/a/print").body;
    r.voice(503, unknown);
    r.tick(2000);
    TEST_ASSERT_EQUAL_STRING(body.c_str(), r.expectVoice("/voice/proposals/a/print").body.c_str());
    r.voice(200, "{\"duplicate\":true,\"job_id\":41}");
    TEST_ASSERT_EQUAL_STRING("Q", r.outcomes().c_str());
  }
  {  // to the end
    Rig r;
    r.toReview(proposal("a", "Human") + "," + proposal("b", "Clue"));
    r.right();
    r.right();
    TEST_ASSERT_TRUE(runOut(r, 503, unknown) >= 4);
    TEST_ASSERT_EQUAL_STRING("UN", r.outcomes().c_str());
  }
  // Nothing but a 200 settles it afterwards.
  for (int status : {404, 422, 503}) {
    Rig r;
    r.toReview(proposal("a", "Human"));
    r.right();
    r.expectVoice("/voice/proposals/a/print");
    r.voice(503, unknown);
    r.tick(2000);
    runOut(r, status, "{\"error\":\"no\"}");
    TEST_ASSERT_EQUAL_STRING("U", r.outcomes().c_str());
  }
}

void test_whole_message_never_prints() {
  const int y = (kVoiceSaidTop + kVoiceSaidBottom) / 2;
  Rig r;
  r.toReview(proposal("a", "Human"));
  r.tick(1000);
  r.tap(180, y);
  TEST_ASSERT_TRUE(r.app.voice().reading());
  r.app.onKnob(3, r.now);
  TEST_ASSERT_EQUAL(1, r.app.voice().reply().proposals[0].copies);  // not changed unseen
  r.tick(1000);
  r.tap(kRightX, kVoiceButtonY);  // where Print was
  TEST_ASSERT_FALSE(r.app.voice().reading());
  EXPECT_SCREEN("voice-review", r.app);
  r.tick(300);
  r.tap(kRightX, kVoiceButtonY);
  r.tap(kLeftX, kVoiceButtonY);
  EXPECT_SCREEN("voice-review", r.app);
  TEST_ASSERT_TRUE(r.idle());
  for (GestureType t : {GestureType::LongPress, GestureType::SwipeRight}) {
    r.tap(180, y);
    TEST_ASSERT_TRUE(r.app.voice().reading());
    r.gesture(t);
    TEST_ASSERT_FALSE(r.app.voice().reading());
    EXPECT_SCREEN("voice-review", r.app);
  }
  r.tap(180, y);
  r.tick(90000);  // left alone
  EXPECT_SCREEN("game", r.app);
  TEST_ASSERT_FALSE(r.app.voice().reading());
  TEST_ASSERT_TRUE(r.idle());
}

void test_sentences_begin_with_a_capital() {
  Rig r;
  r.record();
  r.expectVoice("/games/42/voice/transcribe");
  r.voice(404, "{\"error\":\"not found\"}");
  TEST_ASSERT_EQUAL_STRING("Not found", r.app.voice().message().c_str());
  Rig q;
  q.toReview(proposal("a", "Human"));
  q.right();
  q.expectVoice("/voice/proposals/a/print");
  q.voice(404, "{\"error\":\"\xc3\xa9tat inconnu\"}");
  TEST_ASSERT_EQUAL_STRING("\xc3\xa9tat inconnu", q.app.voice().lines()[0].why.c_str());  // only ASCII
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_recorder_cleans_up);
  RUN_TEST(test_recorder_silence_knocks_and_limits);
  RUN_TEST(test_only_where_it_works);
  RUN_TEST(test_mic_spot_per_layout);
  RUN_TEST(test_happy_path);
  RUN_TEST(test_skipped_are_not_sent);
  RUN_TEST(test_a_second_tap_does_not_print);
  RUN_TEST(test_listening_ends);
  RUN_TEST(test_paid_requests_are_never_repeated);
  RUN_TEST(test_no_proposals_is_a_message);
  RUN_TEST(test_cancelled_answers_are_dropped);
  RUN_TEST(test_abandoned_review_never_prints);
  RUN_TEST(test_lost_print_is_repeated_with_the_same_id);
  RUN_TEST(test_print_gives_up_in_time);
  RUN_TEST(test_partial_failure_is_exact);
  RUN_TEST(test_refusal_after_a_lost_answer_is_unknown);
  RUN_TEST(test_stop_while_printing);
  RUN_TEST(test_life_changes_and_polls_go_on);
  RUN_TEST(test_game_over_underneath);
  RUN_TEST(test_unpaired_and_server_change);
  RUN_TEST(test_wifi_loss);
  RUN_TEST(test_older_time_while_listening_and_working);
  RUN_TEST(test_older_time_never_prints_or_closes);
  RUN_TEST(test_older_time_while_printing);
  RUN_TEST(test_print_unknown_is_a_lost_answer);
  RUN_TEST(test_whole_message_never_prints);
  RUN_TEST(test_sentences_begin_with_a_capital);
  return UNITY_END();
}
