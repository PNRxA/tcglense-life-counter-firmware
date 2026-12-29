#include "game_sync.h"

#include <cstdio>
#include <utility>

#include "backoff.h"

namespace tcgd {

namespace {
int clampInt(long long v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : (int)v); }
}  // namespace

// ---- ChangeIdGen --------------------------------------------------------------

ChangeIdGen::ChangeIdGen(Rng& rng) {
  char buf[17];
  snprintf(buf, sizeof(buf), "%08x%08x", (unsigned)rng.next32(), (unsigned)rng.next32());
  prefix_ = buf;
}

std::string ChangeIdGen::next() {
  counter_++;
  return prefix_ + "-" + std::to_string(counter_);
}

// ---- GameSync -----------------------------------------------------------------

GameSync::Seat* GameSync::seat(long long playerId) {
  for (auto& s : seats_)
    if (s.playerId == playerId) return &s;
  return nullptr;
}

const GameSync::Seat* GameSync::seat(long long playerId) const {
  for (const auto& s : seats_)
    if (s.playerId == playerId) return &s;
  return nullptr;
}

void GameSync::notice(SyncNotice::Kind k, long long playerId, int delta, const std::string& code) {
  if (delta == 0) return;
  SyncNotice n;
  n.kind = k;
  n.playerId = playerId;
  n.delta = delta;
  n.code = code;
  notices_.push_back(n);
}

std::vector<SyncNotice> GameSync::takeNotices() {
  std::vector<SyncNotice> out;
  out.swap(notices_);
  return out;
}

void GameSync::prune() {
  for (size_t i = 0; i < seats_.size();) {
    const Seat& s = seats_[i];
    if (s.accum == 0 && !s.frozen && !s.sending) {
      seats_.erase(seats_.begin() + (long)i);
    } else {
      i++;
    }
  }
  if (rr_ >= seats_.size()) rr_ = 0;
}

void GameSync::adopt(const DeviceGame& g) {
  DeviceGame old;
  std::swap(old, game_);
  game_ = g;
  epoch_++;
  if (hasGame_ && !g.finished()) {
    for (const auto& s : seats_) {
      if (!s.frozen || s.firstSentMs == 0) continue;
      int was = old.seatIndexOf(s.playerId), is = game_.seatIndexOf(s.playerId);
      if (was >= 0 && is >= 0) game_.players[is].life = old.players[was].life;
    }
  }
  hasGame_ = true;
  if (g.finished()) {
    dropAll(SyncNotice::Kind::DroppedFinished);
    return;
  }
  for (auto& s : seats_) {
    if (g.seatIndexOf(s.playerId) >= 0) continue;
    notice(SyncNotice::Kind::DroppedSeatGone, s.playerId, s.accum + (s.frozen ? s.frozenDelta : 0));
    s.accum = 0;
    s.frozen = false;
    s.frozenDelta = 0;
  }
  prune();
}

// A change landed, but there is no total to take: move ours, which excludes it,
// by as much until the game has been read again. A poll already under way may
// not know of the change, so it mustn't be taken either.
void GameSync::settle(long long playerId, int delta) {
  int i = hasGame_ ? game_.seatIndexOf(playerId) : -1;
  if (i >= 0) game_.players[i].life = clampInt((long long)game_.players[i].life + delta, kLifeMin, kLifeMax);
  epoch_++;
}

void GameSync::freeze(Seat& s, uint64_t) {
  s.frozen = true;
  s.frozenDelta = s.accum;
  s.changeId = ids ? ids->next() : std::string("00000000-") + std::to_string(s.playerId);
  s.body = lifeBody(s.frozenDelta, s.changeId);
  s.firstSentMs = 0;
  s.sending = false;
  s.accum = 0;
  s.accumFirstMs = 0;
}

bool GameSync::turn(long long playerId, int steps, uint64_t nowMs) {
  if (!hasGame_ || game_.finished() || steps == 0) return false;
  if (game_.seatIndexOf(playerId) < 0) return false;
  Seat* s = seat(playerId);
  if (s == nullptr) {
    Seat n;
    n.playerId = playerId;
    seats_.push_back(n);
    s = &seats_.back();
  }
  long long next = (long long)s->accum + steps;
  if (next > kMaxDelta || next < -kMaxDelta) {
    if (!s->frozen && s->accum != 0) {
      // The accumulator would leave the contract's bound: freeze what we have
      // and start a new run with this turn.
      freeze(*s, nowMs);
      next = steps;
    }
    next = clampInt(next, -kMaxDelta, kMaxDelta);
  }
  if (next == s->accum) {
    prune();
    return false;  // at the bound with a change still in flight: full
  }
  if (s->accum == 0) s->accumFirstMs = nowMs;
  s->accum = (int)next;
  s->lastTurnMs = nowMs;
  if (s->accum == 0) prune();  // turned back to where it started: nothing to send
  return true;
}

void GameSync::tick(uint64_t nowMs) {
  for (auto& s : seats_) {
    // `nowMs` can be older than a send another task just made: compare by adding.
    if (s.frozen && !s.sending && s.firstSentMs != 0 && nowMs >= s.firstSentMs + kDropUnsentAfterMs) {
      // Past 24 h the server forgets the change_id, so a resend could apply
      // twice; give up at 12 h, before that can happen.
      notice(SyncNotice::Kind::DroppedStale, s.playerId, s.frozenDelta);
      s.frozen = false;
      s.frozenDelta = 0;
    }
    if (s.accum != 0 && !s.frozen &&
        (nowMs - s.lastTurnMs >= kQuietMs || nowMs - s.accumFirstMs >= kMaxCoalesceMs)) {
      freeze(s, nowMs);
    }
  }
  prune();
}

void GameSync::freezeAll(uint64_t nowMs) {
  for (auto& s : seats_)
    if (s.accum != 0 && !s.frozen) freeze(s, nowMs);
}

bool GameSync::nextWrite(uint64_t nowMs, WriteRequest& out) {
  if (seats_.empty()) return false;
  for (size_t k = 0; k < seats_.size(); k++) {
    size_t i = (rr_ + k) % seats_.size();
    Seat& s = seats_[i];
    if (!s.frozen || s.sending) continue;
    if (s.firstSentMs != 0 && nowMs - s.firstSentMs >= kDropUnsentAfterMs) continue;  // tick() drops it
    s.sending = true;
    if (s.firstSentMs == 0) s.firstSentMs = nowMs == 0 ? 1 : nowMs;
    rr_ = (i + 1) % seats_.size();
    out.gameId = gameId_;
    out.playerId = s.playerId;
    out.delta = s.frozenDelta;
    out.changeId = s.changeId;
    out.body = s.body;
    out.epoch = epoch_;
    return true;
  }
  return false;
}

WriteVerdict GameSync::onWriteResponse(const WriteRequest& req, const HttpResponse& resp, uint64_t) {
  Seat* s = seat(req.playerId);
  // Only the request we handed out may clear the slot (a dropAll() meanwhile
  // may have emptied it, and a new change may sit there now).
  bool mine = s != nullptr && s->frozen && s->changeId == req.changeId;
  if (s != nullptr && s->sending && s->changeId == req.changeId) s->sending = false;

  WriteVerdict v;
  HttpOutcome o = classifyStatus(resp.status);
  if (o == HttpOutcome::Ok && resp.status == 200) {
    int delta = mine ? s->frozenDelta : 0;
    if (mine) {
      s->frozen = false;
      s->frozenDelta = 0;
    }
    LifeResult r;
    std::string err;
    if (!parseLifeResponse(resp.body.data(), resp.body.size(), r, err) || r.game.id != gameId_) {
      settle(req.playerId, delta);
      v = WriteVerdict::AppliedNoGame;
    } else if (req.epoch != epoch_ && r.game.version != game_.version) {
      // Versions have no order, so this may be an older state than ours: one
      // where a finished game still runs or a new seat isn't there yet.
      settle(req.playerId, delta);
      v = WriteVerdict::AppliedLate;
    } else {
      adopt(r.game);
      v = WriteVerdict::Applied;
    }
  } else if (o == HttpOutcome::Unauthorized) {
    v = WriteVerdict::Unauthorized;
  } else if (o == HttpOutcome::NotFound || o == HttpOutcome::Conflict) {
    ApiError e = parseError(resp.body.data(), resp.body.size());
    dropAll(SyncNotice::Kind::DroppedGame, e.code);
    v = WriteVerdict::DroppedGame;
  } else if (o == HttpOutcome::Unprocessable || resp.status == 400 || resp.status == 415) {
    ApiError e = parseError(resp.body.data(), resp.body.size());
    if (mine) {
      notice(SyncNotice::Kind::DroppedRejected, s->playerId, s->frozenDelta, e.code);
      s->frozen = false;
      s->frozenDelta = 0;
    }
    v = WriteVerdict::Dropped;
  } else {
    // 5xx, 429, a transport error or timeout, or a status the contract
    // doesn't name: keep the change and resend the identical body later.
    v = WriteVerdict::Retry;
  }
  prune();
  return v;
}

void GameSync::dropAll(SyncNotice::Kind why, const std::string& code) {
  for (auto& s : seats_) {
    notice(why, s.playerId, s.accum + (s.frozen ? s.frozenDelta : 0), code);
    s.accum = 0;
    s.frozen = false;
    s.frozenDelta = 0;
  }
  prune();
}

int GameSync::pending(long long playerId) const {
  const Seat* s = seat(playerId);
  if (s == nullptr) return 0;
  return s->accum + (s->frozen ? s->frozenDelta : 0);
}

int GameSync::displayLife(size_t seatIndex) const {
  if (!hasGame_ || seatIndex >= game_.players.size()) return 0;
  const DevicePlayer& p = game_.players[seatIndex];
  return clampInt((long long)p.life + pending(p.id), kLifeMin, kLifeMax);
}

bool GameSync::anyPending() const {
  for (const auto& s : seats_)
    if (s.accum != 0 || s.frozen) return true;
  return false;
}

bool GameSync::anySending() const {
  for (const auto& s : seats_)
    if (s.sending) return true;
  return false;
}

size_t GameSync::frozenCount() const {
  size_t n = 0;
  for (const auto& s : seats_)
    if (s.frozen) n++;
  return n;
}

size_t GameSync::bufferedCount() const {
  size_t n = 0;
  for (const auto& s : seats_)
    if (s.accum != 0 || s.frozen) n++;
  return n;
}

}  // namespace tcgd
