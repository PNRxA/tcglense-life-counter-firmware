// Host tests: per-seat coalescing, change ids, retries and drops (GameSync).
#include <unity.h>

#include <string>

#include "fixtures.h"
#include "game_sync.h"

using namespace tcgd;

void setUp() {}
void tearDown() {}

namespace {
FakeRng rng;

struct Rig {
  ChangeIdGen ids{rng};
  GameSync s{42};
  Rig(std::vector<int> lives = {40, 40, 40, 40}) {
    s.ids = &ids;
    s.adopt(makeGame(42, "v1", lives));
  }
};
}  // namespace

void test_change_ids() {
  ChangeIdGen g(rng);
  TEST_ASSERT_EQUAL(16, (int)g.prefix().size());
  std::string a = g.next(), b = g.next();
  TEST_ASSERT_TRUE(isValidChangeId(a));
  TEST_ASSERT_TRUE(a != b);
  TEST_ASSERT_EQUAL_STRING((g.prefix() + "-1").c_str(), a.c_str());
  ChangeIdGen g2(rng);
  TEST_ASSERT_TRUE(g.prefix() != g2.prefix());  // a new boot gets a new prefix
}

void test_coalesce_after_quiet() {
  Rig r;
  TEST_ASSERT_TRUE(r.s.turn(101, -1, 1000));
  TEST_ASSERT_TRUE(r.s.turn(101, -1, 1200));
  TEST_ASSERT_TRUE(r.s.turn(101, -1, 1400));
  TEST_ASSERT_EQUAL(37, r.s.displayLife(0));  // optimistic
  WriteRequest w;
  r.s.tick(1400 + kQuietMs - 1);
  TEST_ASSERT_FALSE(r.s.nextWrite(2099, w));  // still turning (quiet not reached)
  r.s.tick(1400 + kQuietMs);
  TEST_ASSERT_TRUE(r.s.nextWrite(2100, w));
  TEST_ASSERT_EQUAL(-3, w.delta);
  TEST_ASSERT_EQUAL(101, (int)w.playerId);
  TEST_ASSERT_EQUAL_STRING(lifeBody(-3, w.changeId).c_str(), w.body.c_str());
  TEST_ASSERT_FALSE(r.s.nextWrite(2100, w));  // one request per seat at a time
  TEST_ASSERT_EQUAL(37, r.s.displayLife(0));
}

void test_turning_back_to_zero_sends_nothing() {
  Rig r;
  r.s.turn(102, 2, 0);
  r.s.turn(102, -2, 100);
  r.s.tick(5000);
  WriteRequest w;
  TEST_ASSERT_FALSE(r.s.nextWrite(5000, w));
  TEST_ASSERT_FALSE(r.s.anyPending());
}

void test_max_coalesce_freezes_continuous_turning() {
  Rig r;
  uint64_t t = 0;
  for (; t < kMaxCoalesceMs; t += 100) r.s.turn(101, 1, t);
  r.s.tick(t);
  WriteRequest w;
  TEST_ASSERT_TRUE(r.s.nextWrite(t, w));
  TEST_ASSERT_EQUAL(25, w.delta);
}

void test_frozen_change_never_merges_and_retries_identically() {
  Rig r;
  r.s.turn(101, -5, 0);
  r.s.tick(1000);
  WriteRequest w1;
  TEST_ASSERT_TRUE(r.s.nextWrite(1000, w1));
  // Turns while it is in flight accumulate separately.
  r.s.turn(101, -2, 1100);
  TEST_ASSERT_EQUAL(-7, r.s.pending(101));
  TEST_ASSERT_EQUAL(33, r.s.displayLife(0));
  // Network error: kept, resent byte for byte.
  TEST_ASSERT_TRUE(r.s.onWriteResponse(w1, resp(-1), 1200) == WriteVerdict::Retry);
  r.s.tick(5000);  // the -2 is quiet now but the slot is taken: not frozen
  WriteRequest w2;
  TEST_ASSERT_TRUE(r.s.nextWrite(5000, w2));
  TEST_ASSERT_EQUAL_STRING(w1.body.c_str(), w2.body.c_str());
  TEST_ASSERT_EQUAL_STRING(w1.changeId.c_str(), w2.changeId.c_str());
  TEST_ASSERT_EQUAL(-5, w2.delta);
  TEST_ASSERT_TRUE(r.s.onWriteResponse(w2, resp(503), 5100) == WriteVerdict::Retry);
  TEST_ASSERT_TRUE(r.s.onWriteResponse(w2, resp(429, "", 3), 5100) == WriteVerdict::Retry);
  WriteRequest w3;
  TEST_ASSERT_TRUE(r.s.nextWrite(9000, w3));
  TEST_ASSERT_EQUAL_STRING(w1.body.c_str(), w3.body.c_str());
  // Applied (the server says duplicate: our first send had landed).
  WriteVerdict v = r.s.onWriteResponse(w3, resp(200, lifeOk(gameJson(42, "v2", {35, 40, 40, 40}), true)), 9100);
  TEST_ASSERT_TRUE(v == WriteVerdict::Applied);
  TEST_ASSERT_EQUAL_STRING("v2", r.s.game().version.c_str());
  TEST_ASSERT_EQUAL(-2, r.s.pending(101));  // the separate run is still buffered
  TEST_ASSERT_EQUAL(33, r.s.displayLife(0));
  r.s.tick(9100);
  WriteRequest w4;
  TEST_ASSERT_TRUE(r.s.nextWrite(9100, w4));
  TEST_ASSERT_EQUAL(-2, w4.delta);
  TEST_ASSERT_TRUE(w4.changeId != w1.changeId);
}

void test_bound_freezes_or_clamps() {
  Rig r;
  TEST_ASSERT_TRUE(r.s.turn(101, 999, 0));
  // Would leave +1000 with an empty slot: freeze the 999, start a new run.
  TEST_ASSERT_TRUE(r.s.turn(101, 5, 10));
  WriteRequest w;
  TEST_ASSERT_TRUE(r.s.nextWrite(10, w));
  TEST_ASSERT_EQUAL(999, w.delta);
  TEST_ASSERT_EQUAL(1004, r.s.pending(101));
  // Slot taken: the accumulator is clamped at 1000, then refuses.
  TEST_ASSERT_TRUE(r.s.turn(101, 2000, 20));
  TEST_ASSERT_EQUAL(1999, r.s.pending(101));
  TEST_ASSERT_FALSE(r.s.turn(101, 1, 30));
  TEST_ASSERT_TRUE(r.s.turn(101, -1, 40));
  TEST_ASSERT_EQUAL(1998, r.s.pending(101));
  TEST_ASSERT_EQUAL(2038, r.s.displayLife(0));
}

void test_seats_are_independent() {
  Rig r;
  r.s.turn(101, -1, 0);
  r.s.turn(103, 2, 0);
  r.s.tick(1000);
  WriteRequest a, b, c;
  TEST_ASSERT_TRUE(r.s.nextWrite(1000, a));
  TEST_ASSERT_TRUE(r.s.nextWrite(1000, b));
  TEST_ASSERT_FALSE(r.s.nextWrite(1000, c));
  TEST_ASSERT_TRUE(a.playerId != b.playerId);
  TEST_ASSERT_TRUE(a.changeId != b.changeId);
  TEST_ASSERT_EQUAL(2, (int)r.s.frozenCount());
}

void test_404_and_409_drop_everything() {
  for (int status : {404, 409}) {
    Rig r;
    r.s.turn(101, -1, 0);
    r.s.turn(102, -1, 0);
    r.s.tick(1000);
    WriteRequest w;
    TEST_ASSERT_TRUE(r.s.nextWrite(1000, w));
    r.s.turn(103, 4, 1100);
    std::string body = status == 409 ? "{\"error\":\"finished\",\"code\":\"game_finished\"}" : "{\"error\":\"no\"}";
    TEST_ASSERT_TRUE(r.s.onWriteResponse(w, resp(status, body), 1200) == WriteVerdict::DroppedGame);
    TEST_ASSERT_FALSE(r.s.anyPending());
    auto n = r.s.takeNotices();
    TEST_ASSERT_EQUAL(3, (int)n.size());
    if (status == 409) TEST_ASSERT_EQUAL_STRING("game_finished", n[0].code.c_str());
    TEST_ASSERT_EQUAL(40, r.s.displayLife(0));
  }
}

void test_422_drops_only_that_change() {
  Rig r;
  r.s.turn(101, -1, 0);
  r.s.tick(1000);
  WriteRequest w;
  TEST_ASSERT_TRUE(r.s.nextWrite(1000, w));
  r.s.turn(101, -1, 1100);
  WriteVerdict v = r.s.onWriteResponse(w, resp(422, "{\"error\":\"x\",\"code\":\"change_id_reused\"}"), 1200);
  TEST_ASSERT_TRUE(v == WriteVerdict::Dropped);
  TEST_ASSERT_EQUAL(-1, r.s.pending(101));
  auto n = r.s.takeNotices();
  TEST_ASSERT_EQUAL(1, (int)n.size());
  TEST_ASSERT_EQUAL_STRING("change_id_reused", n[0].code.c_str());
  TEST_ASSERT_TRUE(n[0].kind == SyncNotice::Kind::DroppedRejected);
}

void test_401_reports_unauthorized() {
  Rig r;
  r.s.turn(101, -1, 0);
  r.s.tick(1000);
  WriteRequest w;
  r.s.nextWrite(1000, w);
  TEST_ASSERT_TRUE(r.s.onWriteResponse(w, resp(401), 1100) == WriteVerdict::Unauthorized);
}

void test_200_without_parsable_game() {
  Rig r;
  r.s.turn(101, -1, 0);
  r.s.tick(1000);
  WriteRequest w;
  r.s.nextWrite(1000, w);
  TEST_ASSERT_TRUE(r.s.onWriteResponse(w, resp(200, "{}"), 1100) == WriteVerdict::AppliedNoGame);
  TEST_ASSERT_FALSE(r.s.anyPending());  // a 200 means it applied
  TEST_ASSERT_EQUAL(39, r.s.displayLife(0));  // and the total doesn't jump back meanwhile
}

void test_drop_after_12h_from_first_send() {
  Rig r;
  r.s.turn(101, -1, 0);
  r.s.tick(1000);
  WriteRequest w;
  TEST_ASSERT_TRUE(r.s.nextWrite(1000, w));
  r.s.onWriteResponse(w, resp(-1), 2000);
  // Offline for a long time, retried now and then.
  r.s.tick(1000 + kDropUnsentAfterMs - 1);
  TEST_ASSERT_EQUAL(1, (int)r.s.frozenCount());
  r.s.tick(1000 + kDropUnsentAfterMs);
  TEST_ASSERT_EQUAL(0, (int)r.s.frozenCount());
  auto n = r.s.takeNotices();
  TEST_ASSERT_EQUAL(1, (int)n.size());
  TEST_ASSERT_TRUE(n[0].kind == SyncNotice::Kind::DroppedStale);
  // A change frozen but never sent has no clock running.
  r.s.turn(102, 1, kDropUnsentAfterMs * 2);
  r.s.tick(kDropUnsentAfterMs * 2 + 1000);
  r.s.tick(kDropUnsentAfterMs * 5);
  TEST_ASSERT_EQUAL(1, (int)r.s.frozenCount());
}

// The UI loop's clock can be a little older than a send the network task just made.
void test_tick_older_than_the_send_keeps_the_change() {
  Rig r;
  r.s.turn(101, -1, 0);
  r.s.tick(1000);
  WriteRequest w;
  TEST_ASSERT_TRUE(r.s.nextWrite(60020, w));
  r.s.onWriteResponse(w, resp(503), 60080);
  r.s.tick(60000);
  TEST_ASSERT_EQUAL(1, (int)r.s.frozenCount());
  TEST_ASSERT_EQUAL(39, r.s.displayLife(0));
}

void test_adopt_finished_or_seat_removed() {
  Rig r;
  r.s.turn(104, -3, 0);
  r.s.turn(101, -1, 0);
  // Seat 104 removed in the app.
  r.s.adopt(makeGame(42, "v2", {40, 40, 40}));
  TEST_ASSERT_EQUAL(0, r.s.pending(104));
  TEST_ASSERT_EQUAL(-1, r.s.pending(101));
  auto n = r.s.takeNotices();
  TEST_ASSERT_EQUAL(1, (int)n.size());
  TEST_ASSERT_TRUE(n[0].kind == SyncNotice::Kind::DroppedSeatGone);
  // Unknown seat: refused.
  TEST_ASSERT_FALSE(r.s.turn(104, 1, 10));
  // Finished: everything dropped, no more turns.
  r.s.adopt(makeGame(42, "v3", {40, 40, 40}, "finished"));
  TEST_ASSERT_FALSE(r.s.anyPending());
  TEST_ASSERT_FALSE(r.s.turn(101, 1, 20));
  TEST_ASSERT_TRUE(r.s.epoch() >= 3);
}

void test_stale_response_does_not_clear_new_change() {
  Rig r;
  r.s.turn(101, -1, 0);
  r.s.tick(1000);
  WriteRequest w1;
  r.s.nextWrite(1000, w1);
  r.s.dropAll(SyncNotice::Kind::DroppedGame);  // e.g. a 404 elsewhere
  r.s.turn(101, -2, 1100);
  r.s.tick(3000);
  // The old request's 200 arrives: it must not clear the new frozen change.
  r.s.onWriteResponse(w1, resp(200, lifeOk(gameJson(42, "v2", {39, 40, 40, 40}))), 3100);
  TEST_ASSERT_EQUAL(-2, r.s.pending(101));
  TEST_ASSERT_EQUAL(37, r.s.displayLife(0));
}

// Totals reported while a change is sent but unanswered may or may not include it.
void test_unanswered_change_is_not_counted_twice() {
  Rig r;
  r.s.turn(101, 1, 0);
  // Not sent yet: the server can't have it, so its totals are taken.
  r.s.tick(1000);
  r.s.adopt(makeGame(42, "v2", {30, 40, 40, 40}));
  TEST_ASSERT_EQUAL(31, r.s.displayLife(0));
  WriteRequest a, b;
  TEST_ASSERT_TRUE(r.s.nextWrite(1000, a));
  r.s.adopt(makeGame(42, "v3", {31, 39, 40, 40}));
  TEST_ASSERT_EQUAL(31, r.s.displayLife(0));
  TEST_ASSERT_EQUAL(39, r.s.displayLife(1));  // the other seats are current
  TEST_ASSERT_EQUAL_STRING("v3", r.s.game().version.c_str());
  // Its answer is lost. Another seat's answer may include it too.
  r.s.onWriteResponse(a, resp(-1), 2000);
  r.s.turn(102, -2, 2000);
  r.s.tick(3000);
  TEST_ASSERT_TRUE(r.s.nextWrite(3000, b));
  if (b.playerId == 101) {
    r.s.onWriteResponse(b, resp(-1), 3000);
    TEST_ASSERT_TRUE(r.s.nextWrite(3000, b));
  }
  TEST_ASSERT_EQUAL(102, (int)b.playerId);
  r.s.onWriteResponse(b, resp(200, lifeOk(gameJson(42, "v4", {31, 37, 40, 40}))), 3100);
  TEST_ASSERT_EQUAL(31, r.s.displayLife(0));
  TEST_ASSERT_EQUAL(37, r.s.displayLife(1));
  // The retry settles it, with whatever happened in the app meanwhile.
  TEST_ASSERT_TRUE(r.s.nextWrite(4000, a));
  r.s.onWriteResponse(a, resp(200, lifeOk(gameJson(42, "v5", {26, 37, 40, 40}), true)), 4100);
  TEST_ASSERT_EQUAL(26, r.s.displayLife(0));
  TEST_ASSERT_FALSE(r.s.anyPending());
  // A finished game is final: its totals are taken as they are.
  r.s.turn(101, 1, 5000);
  r.s.tick(6000);
  TEST_ASSERT_TRUE(r.s.nextWrite(6000, a));
  r.s.adopt(makeGame(42, "v6", {27, 0, 0, 0}, "finished"));
  TEST_ASSERT_EQUAL(27, r.s.displayLife(0));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_change_ids);
  RUN_TEST(test_coalesce_after_quiet);
  RUN_TEST(test_turning_back_to_zero_sends_nothing);
  RUN_TEST(test_max_coalesce_freezes_continuous_turning);
  RUN_TEST(test_frozen_change_never_merges_and_retries_identically);
  RUN_TEST(test_bound_freezes_or_clamps);
  RUN_TEST(test_seats_are_independent);
  RUN_TEST(test_404_and_409_drop_everything);
  RUN_TEST(test_422_drops_only_that_change);
  RUN_TEST(test_401_reports_unauthorized);
  RUN_TEST(test_200_without_parsable_game);
  RUN_TEST(test_drop_after_12h_from_first_send);
  RUN_TEST(test_tick_older_than_the_send_keeps_the_change);
  RUN_TEST(test_adopt_finished_or_seat_removed);
  RUN_TEST(test_stale_response_does_not_clear_new_change);
  RUN_TEST(test_unanswered_change_is_not_counted_twice);
  return UNITY_END();
}
