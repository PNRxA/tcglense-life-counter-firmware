// Server base-URL handling and device-endpoint URL building.
#pragma once
#include <stdint.h>

#include <string>

namespace tcgd {

// Path of the life-counter device protocol under the server base URL.
constexpr const char* kDeviceApiPath = "/api/life-devices/device";

// Longest base URL we accept (it lives in NVS and on the settings screen).
constexpr size_t kMaxBaseUrlLen = 200;

struct BaseUrl {
  bool ok = false;
  bool https = false;
  std::string url;    // normalised: lower-case scheme + host, no trailing '/'
  std::string host;   // host[:port] as typed (lower-cased)
  std::string error;  // short reason when !ok
};

// Normalise a user-supplied server base URL:
//  * trims surrounding whitespace and trailing '/'
//  * requires an explicit http:// or https:// scheme (case-insensitive)
//  * requires a non-empty host, rejects whitespace/control chars, '?', '#', '@'
//  * keeps an optional path prefix (for a reverse proxy serving TCGLense under /x)
// Plain http:// is accepted (LAN self-hosting / dev) - `https` says which it is.
BaseUrl normalizeBaseUrl(const std::string& input);

// {base}/api/life-devices/device{path}. `path` starts with '/'.
std::string deviceUrl(const std::string& base, const std::string& path);

// RFC 3986 unreserved characters kept, everything else %XX.
std::string percentEncode(const std::string& s);

// Endpoint paths (relative to the device API).
std::string pairPath();                 // "/pair"
std::string tokenPath();                // "/token"
std::string gamesPath(int limit);       // "/games?limit=N" (N clamped 1..20)
std::string startGamePath();            // "/games"
// "/games/{id}?wait=0" with no `since`, else "/games/{id}?since=V&wait=N"
// (V percent-encoded - versions are opaque; N clamped 0..25).
std::string gamePath(long long gameId, const std::string& since, int waitSeconds);
std::string lifePath(long long gameId, long long playerId);
std::string voiceTranscribePath(long long gameId);  // "/games/{id}/voice/transcribe"
std::string voiceAssistPath(long long gameId);      // "/games/{id}/voice/assist"
std::string voicePrintPath(const std::string& proposalId);  // "/voice/proposals/{id}/print"

}  // namespace tcgd
