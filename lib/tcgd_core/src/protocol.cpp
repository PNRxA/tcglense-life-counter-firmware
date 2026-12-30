#include "protocol.h"

#include <ArduinoJson.h>

#include <algorithm>
#include <cctype>

namespace tcgd {

namespace {

const char* kCodeAlphabet = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";

bool parseJson(const char* body, size_t len, JsonDocument& doc, std::string& err) {
  if (body == nullptr || len == 0) {
    err = "empty body";
    return false;
  }
  DeserializationError e = deserializeJson(doc, body, len);
  if (e) {
    err = std::string("bad JSON: ") + e.c_str();
    return false;
  }
  if (!doc.is<JsonObject>()) {
    err = "JSON is not an object";
    return false;
  }
  return true;
}

// Reads a non-negative integer field that fits in uint32; false if absent,
// negative, fractional or too large.
bool readU32(JsonVariantConst v, uint32_t& out) {
  if (v.is<long long>()) {
    long long x = v.as<long long>();
    if (x < 0 || x > 0xFFFFFFFFLL) return false;
    out = (uint32_t)x;
    return true;
  }
  if (v.is<unsigned long long>()) {
    unsigned long long x = v.as<unsigned long long>();
    if (x > 0xFFFFFFFFULL) return false;
    out = (uint32_t)x;
    return true;
  }
  return false;
}

bool readI64(JsonVariantConst v, long long& out) {
  if (!v.is<long long>()) return false;
  out = v.as<long long>();
  return true;
}

// An integer in [lo, hi]; values outside are clamped (the server already
// clamps; this only keeps our arithmetic sane if it ever doesn't).
bool readIntClamped(JsonVariantConst v, int lo, int hi, int& out) {
  long long x;
  if (!readI64(v, x)) return false;
  if (x < lo) x = lo;
  if (x > hi) x = hi;
  out = (int)x;
  return true;
}

std::string optString(JsonVariantConst v, size_t maxBytes) {
  if (!v.is<const char*>()) return "";
  return sanitizeText(v.as<const char*>(), maxBytes);
}

SeatResult parseResult(JsonVariantConst v) {
  if (!v.is<const char*>()) return SeatResult::None;
  std::string s = v.as<const char*>();
  if (s == "none") return SeatResult::None;
  if (s == "win") return SeatResult::Win;
  if (s == "loss") return SeatResult::Loss;
  if (s == "draw") return SeatResult::Draw;
  return SeatResult::Unknown;
}

bool parseGameObject(JsonVariantConst g, DeviceGame& out, std::string& err) {
  if (!g.is<JsonObjectConst>()) {
    err = "game is not an object";
    return false;
  }
  DeviceGame d;
  if (!readI64(g["id"], d.id) || d.id <= 0) {
    err = "game has no id";
    return false;
  }
  JsonVariantConst ver = g["version"];
  if (!ver.is<const char*>()) {
    err = "game has no version";
    return false;
  }
  d.version = ver.as<const char*>();
  if (d.version.empty() || d.version.size() > kMaxVersionLen) {
    err = "bad version";
    return false;
  }
  for (unsigned char c : d.version) {
    if (c <= 0x20 || c >= 0x7F) {
      err = "bad version";
      return false;
    }
  }
  d.name = optString(g["name"], 200);
  d.format = optString(g["format"], kMaxFormatLen);
  JsonVariantConst st = g["status"];
  std::string s = st.is<const char*>() ? st.as<const char*>() : "";
  d.status = s == "active" ? GameStatus::Active : s == "finished" ? GameStatus::Finished : GameStatus::Unknown;
  if (d.status == GameStatus::Unknown) {
    err = "unknown game status";
    return false;
  }
  if (!readIntClamped(g["starting_life"], kLifeMin, kLifeMax, d.startingLife)) d.startingLife = 0;
  d.startedAt = optString(g["started_at"], 40);
  d.finishedAt = optString(g["finished_at"], 40);
  JsonArrayConst players = g["players"].as<JsonArrayConst>();
  if (players.isNull()) {
    err = "game has no players";
    return false;
  }
  for (JsonVariantConst p : players) {
    if (!p.is<JsonObjectConst>()) {
      err = "player is not an object";
      return false;
    }
    DevicePlayer dp;
    if (!readI64(p["id"], dp.id) || dp.id <= 0) {
      err = "player has no id";
      return false;
    }
    if (!readIntClamped(p["life"], kLifeMin, kLifeMax, dp.life)) {
      err = "player has no life";
      return false;
    }
    if (!readIntClamped(p["position"], 0, 1000000, dp.position)) dp.position = (int)d.players.size();
    if (!readIntClamped(p["starting_life"], kLifeMin, kLifeMax, dp.startingLife)) dp.startingLife = d.startingLife;
    if (!readIntClamped(p["rotation"], 0, 359, dp.rotation)) dp.rotation = 0;
    dp.name = optString(p["name"], 60);
    dp.result = parseResult(p["result"]);
    d.players.push_back(dp);
  }
  std::stable_sort(d.players.begin(), d.players.end(),
                   [](const DevicePlayer& a, const DevicePlayer& b) { return a.position < b.position; });
  for (size_t i = 0; i < d.players.size(); i++)
    if (d.players[i].name.empty()) d.players[i].name = "Player " + std::to_string(i + 1);
  if (d.players.size() > (size_t)kMaxSeats) {
    d.players.resize(kMaxSeats);
    d.truncated = true;
  }
  out = d;
  return true;
}

std::string stripControl(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (unsigned char c : s) {
    if (c < 0x20 || c == 0x7F) continue;
    out.push_back((char)c);
  }
  return out;
}

}  // namespace

int DeviceGame::seatIndexOf(long long playerId) const {
  for (size_t i = 0; i < players.size(); i++)
    if (players[i].id == playerId) return (int)i;
  return -1;
}

std::string sanitizeText(const std::string& s0, size_t maxBytes) {
  std::string s = stripControl(s0);
  if (s.size() <= maxBytes) return s;
  size_t cut = maxBytes;
  // Back off to a UTF-8 lead byte so we never emit half a code point.
  while (cut > 0 && ((unsigned char)s[cut] & 0xC0) == 0x80) cut--;
  return s.substr(0, cut);
}

std::string pairRequestBody(const std::string& model, const std::string& firmware) {
  JsonDocument doc;
  doc["model"] = sanitizeText(model, 40);
  doc["firmware"] = sanitizeText(firmware, 40);
  std::string out;
  serializeJson(doc, out);
  return out;
}

std::string formatUserCode(const std::string& raw) {
  std::string c;
  for (char ch : raw) {
    if (ch == '-' || ch == ' ') continue;
    ch = (char)std::toupper((unsigned char)ch);
    bool ok = false;
    for (const char* a = kCodeAlphabet; *a; a++)
      if (*a == ch) ok = true;
    if (!ok) return "";
    c.push_back(ch);
  }
  if (c.size() != 8) return "";
  return c.substr(0, 4) + "-" + c.substr(4);
}

bool parsePairResponse(const char* body, size_t len, PairInfo& out, std::string& err) {
  JsonDocument doc;
  if (!parseJson(body, len, doc, err)) return false;
  JsonVariantConst secret = doc["device_secret"];
  JsonVariantConst code = doc["user_code"];
  JsonVariantConst url = doc["verification_url"];
  if (!secret.is<const char*>() || !code.is<const char*>() || !url.is<const char*>()) {
    err = "pair response missing fields";
    return false;
  }
  PairInfo p;
  p.deviceSecret = secret.as<const char*>();
  if (p.deviceSecret.empty() || p.deviceSecret.size() > 512) {
    err = "bad device_secret";
    return false;
  }
  for (unsigned char c : p.deviceSecret) {
    if (c <= 0x20 || c >= 0x7F || c == '"' || c == '\\') {
      err = "bad device_secret";
      return false;
    }
  }
  p.userCode = formatUserCode(code.as<const char*>());
  if (p.userCode.empty()) {
    err = "bad user_code";
    return false;
  }
  p.verificationUrl = stripControl(url.as<const char*>());
  if (p.verificationUrl.empty() || p.verificationUrl.size() > 400) {
    err = "bad verification_url";
    return false;
  }
  uint32_t v;
  if (readU32(doc["expires_in"], v) && v > 0) p.expiresInSec = v > 3600 ? 3600 : v;
  if (readU32(doc["interval"], v)) p.intervalSec = v < 1 ? 1 : (v > 60 ? 60 : v);
  out = p;
  return true;
}

std::string tokenRequestBody(const std::string& deviceSecret) {
  JsonDocument doc;
  doc["device_secret"] = deviceSecret;
  std::string out;
  serializeJson(doc, out);
  return out;
}

bool isValidDeviceToken(const std::string& token) {
  if (token.size() <= 5 || token.size() > kMaxTokenLen) return false;
  if (token.compare(0, 5, "tcgd_") != 0) return false;
  for (unsigned char c : token)
    if (c <= 0x20 || c >= 0x7F) return false;
  return true;
}

bool parseTokenResponse(const char* body, size_t len, TokenInfo& out, std::string& err) {
  JsonDocument doc;
  if (!parseJson(body, len, doc, err)) return false;
  JsonVariantConst status = doc["status"];
  if (!status.is<const char*>()) {
    err = "token response has no status";
    return false;
  }
  std::string s = status.as<const char*>();
  TokenInfo t;
  if (s == "pending") {
    t.status = TokenStatus::Pending;
  } else if (s == "approved") {
    t.status = TokenStatus::Approved;
    JsonVariantConst tok = doc["token"];
    if (!tok.is<const char*>() || !isValidDeviceToken(tok.as<const char*>())) {
      err = "approved without a valid tcgd_ token";
      return false;
    }
    t.token = tok.as<const char*>();
    if (doc["device_id"].is<long long>()) t.deviceId = doc["device_id"].as<long long>();
    if (doc["name"].is<const char*>()) t.name = sanitizeText(doc["name"].as<const char*>(), 40);
  } else {
    err = "unknown token status";
    return false;
  }
  out = t;
  return true;
}

bool parseGamesResponse(const char* body, size_t len, std::vector<DeviceGame>& out, std::string& err,
                        bool* voicePrint) {
  JsonDocument doc;
  if (!parseJson(body, len, doc, err)) return false;
  JsonArrayConst games = doc["games"].as<JsonArrayConst>();
  if (games.isNull()) {
    err = "no games array";
    return false;
  }
  std::vector<DeviceGame> list;
  for (JsonVariantConst g : games) {
    DeviceGame d;
    if (!parseGameObject(g, d, err)) return false;
    list.push_back(d);
  }
  if (voicePrint) *voicePrint = doc["voice_print"].is<bool>() && doc["voice_print"].as<bool>();
  out.swap(list);
  return true;
}

bool parseGameEnvelope(const char* body, size_t len, DeviceGame& out, std::string& err) {
  JsonDocument doc;
  if (!parseJson(body, len, doc, err)) return false;
  return parseGameObject(doc["game"], out, err);
}

bool parsePollResponse(const char* body, size_t len, PollResult& out, std::string& err) {
  JsonDocument doc;
  if (!parseJson(body, len, doc, err)) return false;
  JsonVariantConst changed = doc["changed"];
  if (!changed.is<bool>()) {
    err = "poll response has no changed";
    return false;
  }
  PollResult r;
  r.changed = changed.as<bool>();
  if (r.changed) {
    if (!parseGameObject(doc["game"], r.game, err)) return false;
  }
  out = r;
  return true;
}

bool parseLifeResponse(const char* body, size_t len, LifeResult& out, std::string& err) {
  JsonDocument doc;
  if (!parseJson(body, len, doc, err)) return false;
  LifeResult r;
  JsonVariantConst dup = doc["duplicate"];
  if (!dup.is<bool>()) {
    err = "life response has no duplicate";
    return false;
  }
  r.duplicate = dup.as<bool>();
  readI64(doc["event_id"], r.eventId);
  if (!parseGameObject(doc["game"], r.game, err)) return false;
  out = r;
  return true;
}

std::string startGameBody(int playerCount, int startingLife, const std::string& format) {
  if (playerCount < 1) playerCount = 1;
  if (playerCount > kMaxSeats) playerCount = kMaxSeats;
  if (startingLife < kStartLifeMin) startingLife = kStartLifeMin;
  if (startingLife > kStartLifeMax) startingLife = kStartLifeMax;
  JsonDocument doc;
  doc["player_count"] = playerCount;
  doc["starting_life"] = startingLife;
  std::string f = sanitizeText(format, kMaxFormatLen);
  if (!f.empty()) doc["format"] = f;
  std::string out;
  serializeJson(doc, out);
  return out;
}

std::string rematchBody(long long fromGameId) {
  JsonDocument doc;
  doc["from_game_id"] = fromGameId;
  std::string out;
  serializeJson(doc, out);
  return out;
}

std::string lifeBody(int delta, const std::string& changeId) {
  JsonDocument doc;
  doc["delta"] = delta;
  doc["change_id"] = changeId;
  std::string out;
  serializeJson(doc, out);
  return out;
}

bool isValidChangeId(const std::string& id) {
  if (id.size() < 8 || id.size() > 64) return false;
  for (unsigned char c : id)
    if (!(std::isalnum(c) || c == '_' || c == '-') || c >= 0x80) return false;
  return true;
}

namespace {

// Text cut to `maxChars` characters (code points), as the contract counts them.
std::string voiceText(JsonVariantConst v, size_t maxChars) {
  std::string s = optString(v, maxChars * 4);
  size_t chars = 0;
  for (size_t i = 0; i < s.size(); i++)
    if (((unsigned char)s[i] & 0xC0) != 0x80 && ++chars > maxChars) return s.substr(0, i);
  return s;
}

bool blank(const std::string& s) { return s.find_first_not_of(' ') == std::string::npos; }

// It goes into a URL path: 1-64 unreserved characters, and not "." or "..".
bool isValidProposalId(const std::string& id) {
  if (id.empty() || id.size() > 64 || id == "." || id == "..") return false;
  for (unsigned char c : id)
    if (c >= 0x80 || !(std::isalnum(c) || c == '_' || c == '-' || c == '.' || c == '~')) return false;
  return true;
}

}  // namespace

bool parseTranscribeResponse(const char* body, size_t len, std::string& text, std::string& err) {
  JsonDocument doc;
  if (!parseJson(body, len, doc, err)) return false;
  std::string t = voiceText(doc["text"], kMaxVoiceChars);
  if (blank(t)) {
    err = "no text";
    return false;
  }
  text = t;
  return true;
}

std::string assistRequestBody(const std::string& request) {
  JsonDocument doc;
  doc["request"] = request;
  std::string out;
  serializeJson(doc, out);
  return out;
}

bool parseAssistResponse(const char* body, size_t len, AssistReply& out, std::string& err) {
  JsonDocument doc;
  if (!parseJson(body, len, doc, err)) return false;
  AssistReply r;
  r.message = voiceText(doc["message"], 300);
  for (JsonVariantConst p : doc["printers"].as<JsonArrayConst>()) {
    if (r.printers.size() == kMaxVoicePrinters) break;
    VoicePrinter v;
    if (!readI64(p["id"], v.id) || v.id <= 0) {
      err = "printer has no id";
      return false;
    }
    v.name = voiceText(p["name"], 60);
    if (blank(v.name)) v.name = "Printer " + std::to_string(v.id);
    v.online = p["online"].is<bool>() && p["online"].as<bool>();
    r.printers.push_back(v);
  }
  for (JsonVariantConst p : doc["proposals"].as<JsonArrayConst>()) {
    if (r.proposals.size() == kMaxVoiceProposals) break;
    VoiceProposal v;
    if (p["id"].is<const char*>()) v.id = p["id"].as<const char*>();
    if (!isValidProposalId(v.id)) {
      err = "bad proposal id";
      return false;
    }
    v.title = voiceText(p["title"], 80);
    if (blank(v.title)) {
      err = "proposal has no title";
      return false;
    }
    v.detail = voiceText(p["detail"], 80);
    if (!readIntClamped(p["copies"], 1, kMaxVoiceCopies, v.copies)) v.copies = 1;
    r.proposals.push_back(v);
  }
  if (!r.proposals.empty() && r.printers.empty()) {
    err = "no printers";
    return false;
  }
  if (r.proposals.empty() && blank(r.message)) {
    err = "nothing to show";
    return false;
  }
  out = r;
  return true;
}

std::string voicePrintBody(long long printerId, int copies) {
  JsonDocument doc;
  doc["printer_id"] = printerId;
  doc["copies"] = std::max(1, std::min(kMaxVoiceCopies, copies));
  std::string out;
  serializeJson(doc, out);
  return out;
}

bool parseVoicePrintResponse(const char* body, size_t len, VoicePrintResult& out, std::string& err) {
  JsonDocument doc;
  if (!parseJson(body, len, doc, err)) return false;
  VoicePrintResult r;
  if (!readI64(doc["job_id"], r.jobId)) {
    err = "no job_id";
    return false;
  }
  r.duplicate = doc["duplicate"].is<bool>() && doc["duplicate"].as<bool>();
  out = r;
  return true;
}

ApiError parseError(const char* body, size_t len) {
  ApiError e;
  if (body == nullptr || len == 0) return e;
  JsonDocument doc;
  if (deserializeJson(doc, body, len)) return e;
  if (doc["code"].is<const char*>()) e.code = sanitizeText(doc["code"].as<const char*>(), 64);
  if (doc["error"].is<const char*>()) e.message = sanitizeText(doc["error"].as<const char*>(), 200);
  return e;
}

}  // namespace tcgd
