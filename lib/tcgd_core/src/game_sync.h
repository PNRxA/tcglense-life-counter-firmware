// Per-game life-change buffering, coalescing and retry bookkeeping - the
// "what the firmware must do" rules of the life-counter device contract:
//
//  * each seat has an ACCUMULATING delta (knob turns not yet sent) and at
//    most one IN-FLIGHT change (delta + change_id, frozen);
//  * after kQuietMs without a turn on that seat (or kMaxCoalesceMs of
//    continuous turning, or when the accumulator would leave +-1000) the
//    accumulator is frozen into the in-flight slot with a fresh change_id -
//    only if the slot is empty; turns meanwhile keep accumulating separately
//    and are never merged into a frozen change;
//  * a frozen change is resent with the IDENTICAL body until the server
//    answers 200 (applied or duplicate) or refuses it (404/409/422);
//  * a frozen change whose first send is more than 12 h old is dropped unsent;
//  * what is shown is the server's total + every unsent/in-flight delta;
//  * while a change has been sent but not answered, nobody here knows whether
//    a total the server reports for that seat includes it. Such a total is not
//    taken: the seat stays at the last one known to be without the change (or
//    it would count twice) until the change's own answer settles it.
//
// Pure: no I/O, no clock reads. Seats are keyed by the server's player id, so
// a seat reordered in the app keeps its buffer.
#pragma once
#include <stdint.h>

#include <string>
#include <vector>

#include "platform.h"
#include "protocol.h"

namespace tcgd {

constexpr uint32_t kQuietMs = 700;               // freeze after this long without a turn
constexpr uint32_t kMaxCoalesceMs = 2500;        // ...or after this long of continuous turning
constexpr uint64_t kDropUnsentAfterMs = 12ULL * 60 * 60 * 1000;  // 12 h from the first send

// Makes change ids: 16 random hex digits (per boot) + "-" + a counter.
class ChangeIdGen {
 public:
  explicit ChangeIdGen(Rng& rng);
  std::string next();
  const std::string& prefix() const { return prefix_; }

 private:
  std::string prefix_;
  uint32_t counter_ = 0;
};

struct WriteRequest {
  long long gameId = 0;
  long long playerId = 0;
  int delta = 0;
  std::string changeId;
  std::string body;  // lifeBody(delta, changeId), byte-identical on every retry
  uint32_t epoch = 0;  // the game's epoch when this attempt was handed out
};

// What the caller should do after a write answer.
enum class WriteVerdict {
  Applied,       // 200: slot cleared, game adopted
  AppliedNoGame, // 200 whose body didn't parse: slot cleared, re-read the game
  AppliedLate,   // 200, but the game was read again since the send and the
                 // answer may be older: slot cleared, game kept, re-read it
  Retry,         // network / timeout / 5xx / 429 / unexpected status: kept, resend later
  Dropped,       // 422 (or 400/415): this change dropped; re-read the game
  DroppedGame,   // 404 / 409: everything buffered for the game dropped; re-read it
  Unauthorized,  // 401: the token is dead (the caller wipes it and every buffer)
};

struct SyncNotice {
  enum class Kind {
    DroppedStale,     // a frozen change older than 12 h since its first send
    DroppedRejected,  // the server refused one change (422 / 400 / 415)
    DroppedGame,      // 404 / 409: every buffered change of the game
    DroppedFinished,  // the game finished with changes still buffered
    DroppedSeatGone,  // the seat no longer exists in the game
  } kind;
  long long playerId = 0;
  int delta = 0;     // the total amount of life change that was dropped
  std::string code;  // the server's error code, when there was one
};

class GameSync {
 public:
  explicit GameSync(long long gameId) : gameId_(gameId) {}

  long long gameId() const { return gameId_; }
  bool hasGame() const { return hasGame_; }
  const DeviceGame& game() const { return game_; }
  // Bumped whenever game() moves on: a poll sent before a later adopt is stale.
  uint32_t epoch() const { return epoch_; }

  // Take a game read from any source (list, read, poll, write answer).
  // Buffers for seats that are no longer in the game are dropped; a finished
  // game drops everything buffered (the server would refuse it with 409).
  // Seats with a sent, unanswered change keep their total; everything else,
  // the version included, is taken, so a long poll can wait for what's next.
  void adopt(const DeviceGame& g);

  // A knob turn on one seat. False when it can't be taken: no game yet, the
  // game is finished, the seat is unknown, or the seat's buffer is full
  // (in-flight change waiting and the accumulator already at +-1000).
  bool turn(long long playerId, int steps, uint64_t nowMs);

  // Freeze quiet accumulators; drop frozen changes past the 12 h limit.
  void tick(uint64_t nowMs);
  // Freeze every non-empty accumulator whose slot is free now (leaving the game).
  void freezeAll(uint64_t nowMs);

  // A frozen change ready to send: not already being sent. Round-robin over
  // seats. Marks it as sending (one request per seat at a time).
  bool nextWrite(uint64_t nowMs, WriteRequest& out);
  // Feed the answer to a request from nextWrite().
  WriteVerdict onWriteResponse(const WriteRequest& req, const HttpResponse& resp, uint64_t nowMs);
  // Drop everything buffered (404/409 elsewhere, 401, a finished game).
  void dropAll(SyncNotice::Kind why, const std::string& code = "");

  // life + pending for a seat index of game(); 0 without a game.
  int displayLife(size_t seatIndex) const;
  // Sum of accumulating + in-flight deltas for a seat.
  int pending(long long playerId) const;
  bool anyPending() const;      // something buffered at all
  bool anySending() const;      // a write request is outstanding
  size_t frozenCount() const;   // changes waiting for (or in) a send
  size_t bufferedCount() const; // seats with anything buffered

  std::vector<SyncNotice> takeNotices();

 private:
  struct Seat {
    long long playerId = 0;
    int accum = 0;
    uint64_t accumFirstMs = 0;  // when accum left 0
    uint64_t lastTurnMs = 0;
    bool frozen = false;
    int frozenDelta = 0;
    std::string changeId;
    std::string body;
    uint64_t firstSentMs = 0;  // 0 = never sent
    bool sending = false;
  };
  Seat* seat(long long playerId);
  const Seat* seat(long long playerId) const;
  void freeze(Seat& s, uint64_t nowMs);
  void notice(SyncNotice::Kind k, long long playerId, int delta, const std::string& code = "");
  void prune();
  void settle(long long playerId, int delta);

  long long gameId_;
  DeviceGame game_;
  bool hasGame_ = false;
  uint32_t epoch_ = 0;
  std::vector<Seat> seats_;
  size_t rr_ = 0;
  std::vector<SyncNotice> notices_;

 public:
  // Set by the owner before use; generates change ids.
  ChangeIdGen* ids = nullptr;
};

}  // namespace tcgd
