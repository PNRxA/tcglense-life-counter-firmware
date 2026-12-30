// The small interfaces the pure core talks to the outside world through.
// The device implements them over WiFiClientSecure / NVS / esp_random(); the
// host simulator over POSIX sockets / a JSON file / std::random_device; the
// unit tests with fakes. Time is never read here: every call takes `nowMs`
// (a monotonic millisecond clock that does not wrap - 64-bit).
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <string>

namespace tcgd {

struct HttpRequest {
  // The base URL this request (and its bearer) is for. A transport must be on
  // this server before it sends: the server can change at any moment.
  std::string server;
  const char* method = "GET";  // "GET" or "POST"
  std::string path;            // relative to {server}/api/life-devices/device
  std::string body;            // JSON (POST only)
  // A binary body instead of `body`, sent as `contentType`. Borrowed, not
  // copied (a voice clip is 320 KB, in PSRAM): it stays valid until the answer
  // has been handed to App::onResponse().
  const uint8_t* data = nullptr;
  size_t dataLen = 0;
  const char* contentType = "application/json";
  std::string bearer;          // "" = no Authorization header
};

struct HttpResponse {
  int status = 0;             // HTTP status, or <= 0 for a transport error/timeout
  std::string body;           // the response body (JSON; capped by the transport)
  uint32_t retryAfterSec = 0; // Retry-After on a 429 (0 = absent)
  std::string error;          // transport error text
};

// One kept-alive HTTP(S) connection. The firmware uses TWO instances - one for
// the long poll, one for everything else - so a knob turn never waits behind
// a 25 s poll. A third exists only while a voice print is open: the assistant
// can take 45 s.
class Transport {
 public:
  virtual ~Transport() = default;
  // Blocking; `timeoutMs` bounds the whole exchange.
  virtual HttpResponse send(const HttpRequest& req, uint32_t timeoutMs) = 0;
};

constexpr int kLedBrightnessDefault = 15;     // percent
constexpr int kScreenBrightnessDefault = 25;  // percent
constexpr int kDimAfterDefault = 15;          // seconds
constexpr int kScreenOffDefault = 600;        // seconds

// What lives in flash. Wi-Fi credentials are kept by the Wi-Fi stack itself.
struct StoredSettings {
  std::string server;       // normalised base URL
  std::string token;        // tcgd_... (empty = unpaired)
  std::string tokenServer;  // the server the token belongs to
  long long deviceId = 0;
  std::string deviceName;
  std::string offlineGame;  // OfflineGame::encode() (empty = none); not tied to any server
  int ledBrightness = kLedBrightnessDefault;  // LED ring, percent; not tied to the pairing
  int screenBrightness = kScreenBrightnessDefault;  // backlight while in use, percent; likewise
  int dimAfter = kDimAfterDefault;  // idle seconds until the backlight dims, 0 = never; likewise
  int screenOff = kScreenOffDefault;  // ...and until it goes off (the network keeps running)
};

class Storage {
 public:
  virtual ~Storage() = default;
  // Must be durable when it returns: the token is shown exactly once.
  virtual void saveCredential(const std::string& token, const std::string& server, long long deviceId,
                              const std::string& name) = 0;
  // Leaves the offline game, the brightness settings and the screen delays alone.
  virtual void clearCredential() = 0;
  // Replaces the one saved offline game. False if it could not be stored.
  virtual bool saveOfflineGame(const std::string& encoded) = 0;
  virtual void saveLedBrightness(int percent) = 0;
  virtual void saveScreenBrightness(int percent) = 0;
  virtual void saveDimAfter(int seconds) = 0;
  virtual void saveScreenOff(int seconds) = 0;
};

class Rng {
 public:
  virtual ~Rng() = default;
  virtual uint32_t next32() = 0;
};

}  // namespace tcgd
