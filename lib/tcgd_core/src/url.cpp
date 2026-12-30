#include "url.h"

#include <cctype>

namespace tcgd {

namespace {

std::string lower(std::string s) {
  for (auto& c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}

bool isBadChar(unsigned char c) { return c <= 0x20 || c == 0x7F || c == '?' || c == '#' || c == '@' || c == '\\'; }

}  // namespace

BaseUrl normalizeBaseUrl(const std::string& input) {
  BaseUrl r;
  size_t b = 0, e = input.size();
  while (b < e && std::isspace((unsigned char)input[b])) b++;
  while (e > b && std::isspace((unsigned char)input[e - 1])) e--;
  std::string s = input.substr(b, e - b);
  while (!s.empty() && s.back() == '/') s.pop_back();

  if (s.empty()) {
    r.error = "empty URL";
    return r;
  }
  if (s.size() > kMaxBaseUrlLen) {
    r.error = "URL too long";
    return r;
  }
  std::string ls = lower(s);
  size_t schemeLen;
  if (ls.compare(0, 8, "https://") == 0) {
    r.https = true;
    schemeLen = 8;
  } else if (ls.compare(0, 7, "http://") == 0) {
    schemeLen = 7;
  } else {
    r.error = "URL must start with https:// or http://";
    return r;
  }
  for (size_t i = schemeLen; i < s.size(); i++) {
    if (isBadChar((unsigned char)s[i]) || (unsigned char)s[i] >= 0x80) {
      r.error = "URL has an unsupported character";
      return r;
    }
  }
  size_t slash = s.find('/', schemeLen);
  std::string host = lower(s.substr(schemeLen, slash == std::string::npos ? std::string::npos : slash - schemeLen));
  std::string path = slash == std::string::npos ? "" : s.substr(slash);
  if (host.empty() || host[0] == ':' || host[0] == '.') {
    r.error = "URL has no host";
    return r;
  }
  size_t colon = host.find(':');
  if (colon != std::string::npos) {
    std::string port = host.substr(colon + 1);
    if (port.empty() || port.size() > 5) {
      r.error = "bad port";
      return r;
    }
    unsigned long p = 0;
    for (char c : port) {
      if (!std::isdigit((unsigned char)c)) {
        r.error = "bad port";
        return r;
      }
      p = p * 10 + (unsigned long)(c - '0');
    }
    if (p == 0 || p > 65535) {
      r.error = "bad port";
      return r;
    }
  }
  // Collapse duplicate slashes in the path prefix ("//x" -> "/x").
  std::string cleanPath;
  for (char c : path) {
    if (c == '/' && !cleanPath.empty() && cleanPath.back() == '/') continue;
    cleanPath.push_back(c);
  }
  while (!cleanPath.empty() && cleanPath.back() == '/') cleanPath.pop_back();

  r.ok = true;
  r.host = host;
  r.url = (r.https ? "https://" : "http://") + host + cleanPath;
  return r;
}

std::string deviceUrl(const std::string& base, const std::string& path) {
  return base + kDeviceApiPath + path;
}

std::string percentEncode(const std::string& s) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : s) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out.push_back((char)c);
    } else {
      out.push_back('%');
      out.push_back(hex[c >> 4]);
      out.push_back(hex[c & 15]);
    }
  }
  return out;
}

std::string pairPath() { return "/pair"; }
std::string tokenPath() { return "/token"; }

std::string gamesPath(int limit) {
  if (limit < 1) limit = 1;
  if (limit > 20) limit = 20;
  return "/games?limit=" + std::to_string(limit);
}

std::string startGamePath() { return "/games"; }

std::string gamePath(long long gameId, const std::string& since, int waitSeconds) {
  if (waitSeconds < 0) waitSeconds = 0;
  if (waitSeconds > 25) waitSeconds = 25;
  std::string p = "/games/" + std::to_string(gameId);
  if (since.empty()) return p + "?wait=0";
  return p + "?since=" + percentEncode(since) + "&wait=" + std::to_string(waitSeconds);
}

std::string lifePath(long long gameId, long long playerId) {
  return "/games/" + std::to_string(gameId) + "/players/" + std::to_string(playerId) + "/life";
}

std::string voiceTranscribePath(long long gameId) { return "/games/" + std::to_string(gameId) + "/voice/transcribe"; }
std::string voiceAssistPath(long long gameId) { return "/games/" + std::to_string(gameId) + "/voice/assist"; }
std::string voicePrintPath(const std::string& proposalId) {
  return "/voice/proposals/" + percentEncode(proposalId) + "/print";
}

}  // namespace tcgd
