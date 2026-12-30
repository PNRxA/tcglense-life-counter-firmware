// Host tests: URLs, request bodies, response parsing, backoff.
#include <unity.h>

#include <cstring>
#include <string>

#include "backoff.h"
#include "fixtures.h"
#include "protocol.h"
#include "url.h"

using namespace tcgd;

void setUp() {}
void tearDown() {}

void test_url_normalises() {
  BaseUrl u = normalizeBaseUrl("  HTTPS://TCGLense.com/  ");
  TEST_ASSERT_TRUE(u.ok);
  TEST_ASSERT_TRUE(u.https);
  TEST_ASSERT_EQUAL_STRING("https://tcglense.com", u.url.c_str());
  u = normalizeBaseUrl("http://192.168.1.20:8080");
  TEST_ASSERT_TRUE(u.ok);
  TEST_ASSERT_FALSE(u.https);
  u = normalizeBaseUrl("https://example.org//tcg///");
  TEST_ASSERT_EQUAL_STRING("https://example.org/tcg", u.url.c_str());
  const char* bad[] = {"", "tcglense.com", "ftp://x.com", "https://", "https://a b.com", "https://x.com?q=1",
                       "https://x.com#f", "https://user@x.com", "https://x.com:0", "https://x.com:99999"};
  for (const char* b : bad) TEST_ASSERT_FALSE_MESSAGE(normalizeBaseUrl(b).ok, b);
}

void test_paths() {
  TEST_ASSERT_EQUAL_STRING("https://t.example/api/life-devices/device/pair",
                           deviceUrl("https://t.example", pairPath()).c_str());
  TEST_ASSERT_EQUAL_STRING("/token", tokenPath().c_str());
  TEST_ASSERT_EQUAL_STRING("/games?limit=12", gamesPath(12).c_str());
  TEST_ASSERT_EQUAL_STRING("/games?limit=20", gamesPath(99).c_str());
  TEST_ASSERT_EQUAL_STRING("/games?limit=1", gamesPath(0).c_str());
  TEST_ASSERT_EQUAL_STRING("/games/42?wait=0", gamePath(42, "", 25).c_str());
  TEST_ASSERT_EQUAL_STRING("/games/42?since=3f9a1c0b7d2e4a61&wait=25", gamePath(42, "3f9a1c0b7d2e4a61", 30).c_str());
  // Versions are opaque: anything odd is percent-encoded.
  TEST_ASSERT_EQUAL_STRING("/games/7?since=a%2Bb%20c%26d&wait=0", gamePath(7, "a+b c&d", -3).c_str());
  TEST_ASSERT_EQUAL_STRING("/games/42/players/101/life", lifePath(42, 101).c_str());
}

void test_pair_and_token() {
  TEST_ASSERT_EQUAL_STRING("{\"model\":\"jc3636k718c\",\"firmware\":\"0.1.0\"}",
                           pairRequestBody("jc3636k718c", "0.1.0").c_str());
  std::string body = pairJson("abcd-efgh");
  PairInfo p;
  std::string err;
  TEST_ASSERT_TRUE(parsePairResponse(body.data(), body.size(), p, err));
  TEST_ASSERT_EQUAL_STRING("ABCD-EFGH", p.userCode.c_str());
  TEST_ASSERT_EQUAL(600, p.expiresInSec);
  TEST_ASSERT_EQUAL(5, p.intervalSec);
  std::string bad = "{\"device_secret\":\"x\",\"user_code\":\"ABCD-EFG1\",\"verification_url\":\"u\"}";
  TEST_ASSERT_FALSE(parsePairResponse(bad.data(), bad.size(), p, err));  // '1' isn't in the alphabet
  TEST_ASSERT_EQUAL_STRING("ABCD-EFGH", formatUserCode(" abcd efgh").c_str());
  TEST_ASSERT_EQUAL_STRING("", formatUserCode("ABCDEFG").c_str());

  TokenInfo t;
  std::string pend = "{\"status\":\"pending\"}";
  TEST_ASSERT_TRUE(parseTokenResponse(pend.data(), pend.size(), t, err));
  TEST_ASSERT_TRUE(t.status == TokenStatus::Pending);
  std::string ok = approvedJson();
  TEST_ASSERT_TRUE(parseTokenResponse(ok.data(), ok.size(), t, err));
  TEST_ASSERT_TRUE(t.status == TokenStatus::Approved);
  TEST_ASSERT_EQUAL(69, (int)t.token.size());
  TEST_ASSERT_EQUAL(12, (int)t.deviceId);
  TEST_ASSERT_EQUAL_STRING("Kitchen table", t.name.c_str());
  // A printer's token is not ours.
  std::string printer = "{\"status\":\"approved\",\"token\":\"tcgp_abc\",\"device_id\":1}";
  TEST_ASSERT_FALSE(parseTokenResponse(printer.data(), printer.size(), t, err));
  TEST_ASSERT_FALSE(isValidDeviceToken("tcgd_"));
  TEST_ASSERT_FALSE(isValidDeviceToken("tcgd_a b"));
  TEST_ASSERT_TRUE(isValidDeviceToken("tcgd_" + std::string(64, 'f')));
}

void test_game_parse() {
  std::string body = "{\"games\":[" + gameJson(42, "3f9a1c0b7d2e4a61", {40, 37, 40}) + "," +
                     gameJson(41, "aaaa", {20, 20}) + "]}";
  std::vector<DeviceGame> games;
  std::string err;
  TEST_ASSERT_TRUE_MESSAGE(parseGamesResponse(body.data(), body.size(), games, err), err.c_str());
  TEST_ASSERT_EQUAL(2, (int)games.size());
  const DeviceGame& g = games[0];
  TEST_ASSERT_EQUAL(42, (int)g.id);
  TEST_ASSERT_EQUAL_STRING("3f9a1c0b7d2e4a61", g.version.c_str());
  TEST_ASSERT_TRUE(g.status == GameStatus::Active);
  TEST_ASSERT_EQUAL(3, (int)g.players.size());
  TEST_ASSERT_EQUAL(37, g.players[1].life);
  TEST_ASSERT_EQUAL(102, (int)g.players[1].id);
  TEST_ASSERT_EQUAL(1, g.seatIndexOf(102));
  TEST_ASSERT_EQUAL(-1, g.seatIndexOf(999));
  TEST_ASSERT_EQUAL_STRING("", g.name.c_str());

  std::string empty = "{\"games\":[]}";
  TEST_ASSERT_TRUE(parseGamesResponse(empty.data(), empty.size(), games, err));
  TEST_ASSERT_EQUAL(0, (int)games.size());

  // Players arrive in position order even if the array isn't.
  std::string shuffled =
      "{\"game\":{\"id\":5,\"version\":\"v\",\"status\":\"active\",\"starting_life\":20,\"players\":["
      "{\"id\":9,\"position\":1,\"name\":\"B\",\"life\":3},{\"id\":8,\"position\":0,\"name\":\"\",\"life\":99999}]}}";
  DeviceGame d;
  TEST_ASSERT_TRUE_MESSAGE(parseGameEnvelope(shuffled.data(), shuffled.size(), d, err), err.c_str());
  TEST_ASSERT_EQUAL(8, (int)d.players[0].id);
  TEST_ASSERT_EQUAL(9999, d.players[0].life);  // clamped
  TEST_ASSERT_EQUAL_STRING("Player 1", d.players[0].name.c_str());

  const char* bads[] = {
      "{\"game\":{\"version\":\"v\",\"status\":\"active\",\"players\":[]}}",               // no id
      "{\"game\":{\"id\":1,\"status\":\"active\",\"players\":[]}}",                        // no version
      "{\"game\":{\"id\":1,\"version\":\"\",\"status\":\"active\",\"players\":[]}}",       // empty version
      "{\"game\":{\"id\":1,\"version\":\"v\",\"status\":\"paused\",\"players\":[]}}",      // unknown status
      "{\"game\":{\"id\":1,\"version\":\"v\",\"status\":\"active\"}}",                     // no players
      "{\"game\":{\"id\":1,\"version\":\"v\",\"status\":\"active\",\"players\":[{\"id\":1}]}}",  // no life
      "[]", "", "{"};
  for (const char* b : bads) TEST_ASSERT_FALSE_MESSAGE(parseGameEnvelope(b, strlen(b), d, err), b);

  std::string longVersion = "{\"game\":{\"id\":1,\"version\":\"" + std::string(65, 'a') +
                            "\",\"status\":\"active\",\"players\":[]}}";
  TEST_ASSERT_FALSE(parseGameEnvelope(longVersion.data(), longVersion.size(), d, err));

  // 13 seats: shown as 12, flagged.
  std::vector<int> lives(13, 40);
  std::string many = "{\"game\":" + gameJson(3, "v", lives) + "}";
  TEST_ASSERT_TRUE(parseGameEnvelope(many.data(), many.size(), d, err));
  TEST_ASSERT_EQUAL(12, (int)d.players.size());
  TEST_ASSERT_TRUE(d.truncated);
}

void test_poll_and_life_parse() {
  std::string unchanged = "{\"changed\":false,\"game\":null}";
  PollResult p;
  std::string err;
  TEST_ASSERT_TRUE(parsePollResponse(unchanged.data(), unchanged.size(), p, err));
  TEST_ASSERT_FALSE(p.changed);
  std::string changed = "{\"changed\":true,\"game\":" + gameJson(42, "v2", {39}, "finished", {"win"}) + "}";
  TEST_ASSERT_TRUE(parsePollResponse(changed.data(), changed.size(), p, err));
  TEST_ASSERT_TRUE(p.changed);
  TEST_ASSERT_TRUE(p.game.finished());
  TEST_ASSERT_TRUE(p.game.players[0].result == SeatResult::Win);
  std::string noflag = "{\"game\":null}";
  TEST_ASSERT_FALSE(parsePollResponse(noflag.data(), noflag.size(), p, err));

  LifeResult l;
  std::string ok = lifeOk(gameJson(42, "v3", {37}), true, 9);
  TEST_ASSERT_TRUE(parseLifeResponse(ok.data(), ok.size(), l, err));
  TEST_ASSERT_TRUE(l.duplicate);
  TEST_ASSERT_EQUAL(9, (int)l.eventId);
  TEST_ASSERT_EQUAL_STRING("v3", l.game.version.c_str());
}

void test_bodies() {
  TEST_ASSERT_EQUAL_STRING("{\"player_count\":4,\"starting_life\":40,\"format\":\"Commander\"}",
                           startGameBody(4, 40, "Commander").c_str());
  TEST_ASSERT_EQUAL_STRING("{\"player_count\":12,\"starting_life\":1}", startGameBody(40, -5, "").c_str());
  TEST_ASSERT_EQUAL_STRING("{\"player_count\":1,\"starting_life\":9999}", startGameBody(0, 100000, "").c_str());
  TEST_ASSERT_EQUAL_STRING("{\"from_game_id\":42}", rematchBody(42).c_str());
  TEST_ASSERT_EQUAL_STRING("{\"delta\":-3,\"change_id\":\"9f2c41d07a3be815-42\"}",
                           lifeBody(-3, "9f2c41d07a3be815-42").c_str());
  TEST_ASSERT_TRUE(isValidChangeId("9f2c41d07a3be815-42"));
  TEST_ASSERT_TRUE(isValidChangeId("abcdefgh"));
  TEST_ASSERT_FALSE(isValidChangeId("abcdefg"));
  TEST_ASSERT_FALSE(isValidChangeId(std::string(65, 'a')));
  TEST_ASSERT_FALSE(isValidChangeId("abc defgh"));
  TEST_ASSERT_FALSE(isValidChangeId("abcdefg."));
  ApiError e = parseError("{\"error\":\"nope\",\"code\":\"game_finished\"}", 39);
  TEST_ASSERT_EQUAL_STRING("game_finished", e.code.c_str());
  TEST_ASSERT_EQUAL_STRING("nope", e.message.c_str());
  e = parseError("<html>", 6);
  TEST_ASSERT_EQUAL_STRING("", e.code.c_str());
  TEST_ASSERT_EQUAL_STRING("ab", sanitizeText("a\x01" "b", 10).c_str());
  TEST_ASSERT_EQUAL_STRING("a", sanitizeText("a\xc3\xa9", 2).c_str());  // never half a code point
}

void test_backoff() {
  Backoff b(2000, 300000);
  TEST_ASSERT_EQUAL(2000, b.ceilingMs());
  uint32_t d = b.nextDelayMs(0);
  TEST_ASSERT_EQUAL(1000, d);
  for (int i = 0; i < 20; i++) {
    uint32_t x = b.nextDelayMs(0xFFFFFFFF);
    TEST_ASSERT_TRUE(x <= 300000);
  }
  TEST_ASSERT_EQUAL(300000, b.ceilingMs());
  b.reset();
  TEST_ASSERT_EQUAL(2000, b.ceilingMs());
  TEST_ASSERT_EQUAL(120, parseRetryAfter("120", 5, 600));
  TEST_ASSERT_EQUAL(5, parseRetryAfter("Wed, 21 Oct 2026 07:28:00 GMT", 5, 600));
  TEST_ASSERT_EQUAL(1, parseRetryAfter("0", 5, 600));
  TEST_ASSERT_EQUAL(600, parseRetryAfter("99999", 5, 600));
  TEST_ASSERT_TRUE(classifyStatus(200) == HttpOutcome::Ok);
  TEST_ASSERT_TRUE(classifyStatus(201) == HttpOutcome::Ok);
  TEST_ASSERT_TRUE(classifyStatus(401) == HttpOutcome::Unauthorized);
  TEST_ASSERT_TRUE(classifyStatus(404) == HttpOutcome::NotFound);
  TEST_ASSERT_TRUE(classifyStatus(409) == HttpOutcome::Conflict);
  TEST_ASSERT_TRUE(classifyStatus(422) == HttpOutcome::Unprocessable);
  TEST_ASSERT_TRUE(classifyStatus(429) == HttpOutcome::RateLimited);
  TEST_ASSERT_TRUE(classifyStatus(415) == HttpOutcome::ClientError);
  TEST_ASSERT_TRUE(classifyStatus(503) == HttpOutcome::Transient);
  TEST_ASSERT_TRUE(classifyStatus(-1) == HttpOutcome::Transient);
}

template <class T, class F>
static bool parses(F f, const std::string& body, T& out) {
  std::string err;
  bool ok = f(body.data(), body.size(), out, err);
  TEST_ASSERT_EQUAL(ok, err.empty());
  return ok;
}

void test_voice_requests() {
  TEST_ASSERT_EQUAL_STRING("/games/42/voice/transcribe", voiceTranscribePath(42).c_str());
  TEST_ASSERT_EQUAL_STRING("/games/42/voice/assist", voiceAssistPath(42).c_str());
  TEST_ASSERT_EQUAL_STRING("/voice/proposals/aB-_9/print", voicePrintPath("aB-_9").c_str());
  TEST_ASSERT_EQUAL_STRING("/voice/proposals/a%2Fb/print", voicePrintPath("a/b").c_str());
  TEST_ASSERT_EQUAL_STRING("{\"request\":\"two \\\"humans\\\"\"}", assistRequestBody("two \"humans\"").c_str());
  TEST_ASSERT_EQUAL_STRING("{\"printer_id\":3,\"copies\":2}", voicePrintBody(3, 2).c_str());
}

void test_voice_parse() {
  std::vector<DeviceGame> games;
  std::string err;
  for (auto& c : {std::pair<const char*, bool>{"{\"games\":[],\"voice_print\":true}", true},
                  {"{\"games\":[],\"voice_print\":false}", false},
                  {"{\"games\":[]}", false},
                  {"{\"games\":[],\"voice_print\":1}", false}}) {
    bool v = !c.second;
    TEST_ASSERT_TRUE(parseGamesResponse(c.first, strlen(c.first), games, err, &v));
    TEST_ASSERT_EQUAL(c.second, v);
  }
  std::string text;
  TEST_ASSERT_TRUE(parses(parseTranscribeResponse, "{\"text\":\"two h\xc3\xbcmans\"}", text));
  TEST_ASSERT_EQUAL_STRING("two h\xc3\xbcmans", text.c_str());
  for (const char* bad : {"", "{}", "{\"text\":\"\"}", "{\"text\":3}", "[]"}) TEST_ASSERT_FALSE(parses(parseTranscribeResponse, bad, text));

  const std::string printers = "\"printers\":[{\"id\":3,\"name\":\"Kitchen\",\"online\":true},{\"id\":4,\"name\":\"Attic\",\"online\":false}]";
  AssistReply a;
  TEST_ASSERT_TRUE(parses(parseAssistResponse, "{\"message\":\"ok\"," + printers +
      ",\"proposals\":[{\"id\":\"p-1\",\"title\":\"Human\",\"detail\":\"Token\",\"copies\":2,\"new\":1}]}", a));
  TEST_ASSERT_EQUAL_STRING("ok", a.message.c_str());
  TEST_ASSERT_EQUAL(2, (int)a.printers.size());
  TEST_ASSERT_TRUE(a.printers[0].id == 3 && a.printers[0].online && !a.printers[1].online);
  TEST_ASSERT_EQUAL(1, (int)a.proposals.size());
  TEST_ASSERT_EQUAL(2, a.proposals[0].copies);
  TEST_ASSERT_TRUE(parses(parseAssistResponse, "{\"message\":\"none\"," + printers + ",\"proposals\":[]}", a));
  TEST_ASSERT_EQUAL(0, (int)a.proposals.size());
  // Something to print needs a printer, and an id that can go into a path.
  const std::string p = "{\"id\":\"p\",\"title\":\"Human\",\"detail\":\"\",\"copies\":1}";
  TEST_ASSERT_FALSE(parses(parseAssistResponse, "{\"message\":\"ok\",\"printers\":[],\"proposals\":[" + p + "]}", a));
  for (const char* id : {"", "../x", "a b", "..", "."})
    TEST_ASSERT_FALSE(parses(parseAssistResponse, "{\"message\":\"ok\"," + printers + ",\"proposals\":[{\"id\":\"" + id +
        "\",\"title\":\"Human\",\"copies\":1}]}", a));

  VoicePrintResult r;
  TEST_ASSERT_TRUE(parses(parseVoicePrintResponse, "{\"duplicate\":true,\"job_id\":41}", r));
  TEST_ASSERT_TRUE(r.duplicate && r.jobId == 41);
  TEST_ASSERT_FALSE(parses(parseVoicePrintResponse, "{}", r));
  TEST_ASSERT_FALSE(parses(parseVoicePrintResponse, "<html>", r));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_voice_requests);
  RUN_TEST(test_voice_parse);
  RUN_TEST(test_url_normalises);
  RUN_TEST(test_paths);
  RUN_TEST(test_pair_and_token);
  RUN_TEST(test_game_parse);
  RUN_TEST(test_poll_and_life_parse);
  RUN_TEST(test_bodies);
  RUN_TEST(test_backoff);
  return UNITY_END();
}
