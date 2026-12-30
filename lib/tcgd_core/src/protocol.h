// The TCGLense life-counter device protocol: request bodies, response parsing
// and validation. Pure C++ (ArduinoJson only), unit-tested on the host.
//
// Authoritative spec: docs/api-contracts.md in the TCGLense repository,
// section "Life-counter devices API contract".
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace tcgd {

constexpr int kMaxSeats = 12;            // a game has 1-12 seats
constexpr int kLifeMin = -9999;          // totals are clamped to this range
constexpr int kLifeMax = 9999;
constexpr int kMaxDelta = 1000;          // |delta| per change
constexpr int kStartLifeMin = 1;         // POST /games starting_life
constexpr int kStartLifeMax = 9999;
constexpr size_t kMaxTokenLen = 256;
constexpr size_t kMaxVersionLen = 64;
constexpr size_t kMaxFormatLen = 50;
constexpr int kPollWaitSeconds = 25;

// ---- POST /pair -----------------------------------------------------------
struct PairInfo {
  std::string deviceSecret;
  std::string userCode;         // display form "XXXX-XXXX"
  std::string verificationUrl;  // goes into the on-screen QR
  uint32_t expiresInSec = 600;
  uint32_t intervalSec = 5;
};
std::string pairRequestBody(const std::string& model, const std::string& firmware);
bool parsePairResponse(const char* body, size_t len, PairInfo& out, std::string& err);

// Canonical display form of a user code: drop '-'/spaces, upper-case, and
// insert a dash after 4 chars. Returns "" if it isn't 8 chars of the
// alphabet ABCDEFGHJKLMNPQRSTUVWXYZ23456789.
std::string formatUserCode(const std::string& raw);

// ---- POST /token ----------------------------------------------------------
std::string tokenRequestBody(const std::string& deviceSecret);

enum class TokenStatus { Pending, Approved };
struct TokenInfo {
  TokenStatus status = TokenStatus::Pending;
  std::string token;  // "tcgd_..." when approved
  long long deviceId = 0;
  std::string name;   // what the user called the device
};
// Parses a 200 body. (A 401 is handled by the caller: restart pairing.)
bool parseTokenResponse(const char* body, size_t len, TokenInfo& out, std::string& err);

// A credential we are willing to store and send: "tcgd_" + printable ASCII,
// no spaces, bounded length (today it is "tcgd_" + 64 hex = 69 characters).
bool isValidDeviceToken(const std::string& token);

// ---- DeviceGame -------------------------------------------------------------
enum class GameStatus { Active, Finished, Unknown };
enum class SeatResult { None, Win, Loss, Draw, Unknown };

struct DevicePlayer {
  long long id = 0;
  int position = 0;
  std::string name;
  int life = 0;
  int startingLife = 0;
  int rotation = 0;
  SeatResult result = SeatResult::None;
};

struct DeviceGame {
  long long id = 0;
  std::string version;  // opaque: compared for equality only, never ordered
  std::string name;     // "" when null
  std::string format;   // "" when null
  GameStatus status = GameStatus::Unknown;
  int startingLife = 0;
  std::string startedAt;
  std::string finishedAt;
  std::vector<DevicePlayer> players;  // sorted by position, at most kMaxSeats
  bool truncated = false;             // the server sent more than kMaxSeats seats

  bool finished() const { return status == GameStatus::Finished; }
  int seatIndexOf(long long playerId) const;  // -1 if not a seat
};

// GET /games -> {"games": DeviceGame[], "voice_print": bool}. `voicePrint` (may
// be null): the server can take voice prints; false when it says nothing.
bool parseGamesResponse(const char* body, size_t len, std::vector<DeviceGame>& out, std::string& err,
                        bool* voicePrint = nullptr);
// POST /games 201 -> {"game": DeviceGame}
bool parseGameEnvelope(const char* body, size_t len, DeviceGame& out, std::string& err);

// GET /games/{id}?since=&wait= -> {"changed": bool, "game": DeviceGame|null}
struct PollResult {
  bool changed = false;
  DeviceGame game;  // valid only when changed
};
bool parsePollResponse(const char* body, size_t len, PollResult& out, std::string& err);

// POST /games/{id}/players/{pid}/life 200 -> {"duplicate", "event_id", "game"}
struct LifeResult {
  bool duplicate = false;
  long long eventId = 0;
  DeviceGame game;
};
bool parseLifeResponse(const char* body, size_t len, LifeResult& out, std::string& err);

// ---- request bodies -----------------------------------------------------------
// {"player_count": n, "starting_life": l[, "format": f]} - n and l are clamped
// to the contract's bounds; an empty format is left out.
std::string startGameBody(int playerCount, int startingLife, const std::string& format);
// {"from_game_id": id} - a rematch.
std::string rematchBody(long long fromGameId);
// {"delta": d, "change_id": "..."} - byte-identical for the same inputs, so a
// retry resends exactly the same body.
std::string lifeBody(int delta, const std::string& changeId);
// 8-64 characters of A-Z a-z 0-9 _ -
bool isValidChangeId(const std::string& id);

// ---- voice print ----------------------------------------------------------------
constexpr size_t kMaxVoiceChars = 500;      // the heard text, in characters
constexpr size_t kMaxVoicePrinters = 5;
constexpr size_t kMaxVoiceProposals = 5;
constexpr int kMaxVoiceCopies = 10;

// POST /games/{id}/voice/transcribe 200 -> {"text": "..."}
bool parseTranscribeResponse(const char* body, size_t len, std::string& text, std::string& err);
// {"request": "..."}
std::string assistRequestBody(const std::string& request);

struct VoicePrinter {
  long long id = 0;
  std::string name;
  bool online = false;
};
struct VoiceProposal {
  std::string id;  // opaque; also what makes a repeated print harmless
  std::string title, detail;
  int copies = 1;  // 1-10
};
struct AssistReply {
  std::string message;
  std::vector<VoicePrinter> printers;    // preferred first; at least one if there are proposals
  std::vector<VoiceProposal> proposals;  // none: there is only the message
};
// POST /games/{id}/voice/assist 200. Refuses proposals it couldn't print.
bool parseAssistResponse(const char* body, size_t len, AssistReply& out, std::string& err);

// {"printer_id": n, "copies": c}
std::string voicePrintBody(long long printerId, int copies);
struct VoicePrintResult {
  bool duplicate = false;
  long long jobId = 0;
};
// POST /voice/proposals/{id}/print 200 -> {"duplicate", "job_id"}
bool parseVoicePrintResponse(const char* body, size_t len, VoicePrintResult& out, std::string& err);

// ---- errors -------------------------------------------------------------------
// {"error": "...", "code": "..."} - both optional; never branch on `message`.
struct ApiError {
  std::string code;
  std::string message;
};
ApiError parseError(const char* body, size_t len);

// Strip control characters and cut to `maxBytes` on a UTF-8 boundary.
std::string sanitizeText(const std::string& s, size_t maxBytes);

}  // namespace tcgd
