#include "offline_game.h"

#include <algorithm>

namespace tcgd {

namespace {

constexpr int kVersion = 1;
constexpr size_t kMaxEncoded = 128;  // 12 seats take at most 81

int clampTo(int v, int lo, int hi) { return std::max(lo, std::min(hi, v)); }

// An integer up to `end` (or the end of the string, for 0); moves past it.
bool readInt(const std::string& s, size_t& pos, char end, int& out) {
  size_t stop = end ? s.find(end, pos) : s.size();
  if (stop == std::string::npos) return false;
  size_t i = pos;
  bool neg = i < stop && s[i] == '-';
  if (neg) i++;
  if (i == stop || stop - i > 4) return false;  // every value has 1-4 digits
  int v = 0;
  for (; i < stop; i++) {
    if (s[i] < '0' || s[i] > '9') return false;
    v = v * 10 + (s[i] - '0');
  }
  out = neg ? -v : v;
  pos = stop + (end ? 1 : 0);
  return true;
}

}  // namespace

void OfflineGame::start(int players, int startingLife) {
  *this = OfflineGame();
  game_.status = GameStatus::Active;
  game_.startingLife = clampTo(startingLife, kStartLifeMin, kStartLifeMax);
  int n = clampTo(players, 1, kMaxSeats);
  for (int i = 0; i < n; i++) {
    DevicePlayer p;
    p.id = i + 1;
    p.position = i;
    p.name = "Player " + std::to_string(i + 1);
    p.life = p.startingLife = game_.startingLife;
    game_.players.push_back(p);
  }
}

bool OfflineGame::select(int seat) {
  if (seat < 0 || seat >= seats() || seat == selected_) return false;
  selected_ = seat;
  return true;
}

bool OfflineGame::turn(int steps, uint64_t nowMs) {
  if (!exists()) return false;
  int& life = game_.players[selected_].life;
  int before = life;
  life = clampTo(life + clampTo(steps, kLifeMin - kLifeMax, kLifeMax - kLifeMin), kLifeMin, kLifeMax);
  if (life == before) return false;
  seats_[selected_].delta += life - before;
  seats_[selected_].lastTurnMs = nowMs;
  return true;
}

bool OfflineGame::tick(uint64_t nowMs) {
  bool cleared = false;
  for (Seat& s : seats_) {
    if (s.delta == 0 || nowMs - s.lastTurnMs < kDeltaShowMs) continue;
    s.delta = 0;
    cleared = true;
  }
  return cleared;
}

std::string OfflineGame::lives() const {
  std::string s;
  for (const DevicePlayer& p : game_.players) s += (s.empty() ? "" : ",") + std::to_string(p.life);
  return s;
}

std::string OfflineGame::encode() const {
  return std::to_string(kVersion) + ";" + std::to_string(startingLife()) + ";" + std::to_string(selected_) + ";" +
         lives();
}

bool OfflineGame::decode(const std::string& s) {
  *this = OfflineGame();
  if (s.size() > kMaxEncoded) return false;
  size_t pos = 0;
  int version, starting, selected;
  if (!readInt(s, pos, ';', version) || version != kVersion) return false;
  if (!readInt(s, pos, ';', starting) || starting < kStartLifeMin || starting > kStartLifeMax) return false;
  if (!readInt(s, pos, ';', selected)) return false;
  int n = 1 + (int)std::count(s.begin() + pos, s.end(), ',');
  if (n > kMaxSeats || selected < 0 || selected >= n) return false;
  OfflineGame g;
  g.start(n, starting);
  g.selected_ = selected;
  for (int i = 0; i < n; i++)
    if (!readInt(s, pos, i + 1 < n ? ',' : '\0', g.game_.players[i].life)) return false;
  if (g.encode() != s) return false;  // "007", "-0"
  *this = g;
  return true;
}

}  // namespace tcgd
