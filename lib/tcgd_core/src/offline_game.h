// The offline game: life totals kept on the counter alone, with no server and
// no account. Never uploaded; the App (app.h) decides when it is shown and
// saved. Pure: no I/O, no clock reads.
#pragma once
#include <stdint.h>

#include <string>

#include "protocol.h"

namespace tcgd {

class OfflineGame {
 public:
  static constexpr uint32_t kDeltaShowMs = 2000;  // a seat's running change clears after this long without a turn

  bool exists() const { return !game_.players.empty(); }
  // Replaces whatever was there. Out-of-range values are clamped.
  void start(int players, int startingLife);

  // For renderGame(): seats "Player 1".."Player N", ids 1..N, no server ids.
  const DeviceGame& game() const { return game_; }
  int seats() const { return (int)game_.players.size(); }
  int life(int seat) const { return game_.players[seat].life; }
  int delta(int seat) const { return seats_[seat].delta; }  // the running change shown for it
  int startingLife() const { return game_.startingLife; }
  int selected() const { return selected_; }

  // False: nothing changed (no such seat, already selected).
  bool select(int seat);
  // Turn the knob on the selected seat. False at the limit.
  bool turn(int steps, uint64_t nowMs);
  // Clears old running changes; true when one went.
  bool tick(uint64_t nowMs);

  // What is kept in flash: "1;<starting life>;<selected>;<life>,<life>,...".
  std::string encode() const;
  // Strict: anything encode() can't have written is refused, leaving no game.
  bool decode(const std::string& s);
  std::string lives() const;  // "40,38,40,40"

 private:
  struct Seat {
    int delta = 0;
    uint64_t lastTurnMs = 0;
  };
  DeviceGame game_;
  Seat seats_[kMaxSeats];
  int selected_ = 0;
};

}  // namespace tcgd
