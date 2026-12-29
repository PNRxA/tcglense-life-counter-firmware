// Test helpers shared by every test/ suite: fakes for the platform
// interfaces and JSON builders.
#pragma once
#include <string>
#include <vector>

#include "app.h"
#include "platform.h"

struct FakeStorage : tcgd::Storage {
  std::string token, server, name;
  long long id = 0;
  int saves = 0, clears = 0;
  int led = -1, ledSaves = 0;
  void saveLedBrightness(int percent) override {
    led = percent;
    ledSaves++;
  }
  int screen = -1, screenSaves = 0;
  void saveScreenBrightness(int percent) override {
    screen = percent;
    screenSaves++;
  }
  int dim = -1, dimSaves = 0;
  void saveDimAfter(int seconds) override {
    dim = seconds;
    dimSaves++;
  }
  int off = -1, offSaves = 0;
  void saveScreenOff(int seconds) override {
    off = seconds;
    offSaves++;
  }
  void saveCredential(const std::string& t, const std::string& s, long long i, const std::string& n) override {
    token = t;
    server = s;
    id = i;
    name = n;
    saves++;
  }
  void clearCredential() override {
    token.clear();
    server.clear();
    id = 0;
    name.clear();
    clears++;
  }
  std::string offline;
  int offlineSaves = 0, offlineTries = 0;
  bool offlineFails = false;
  bool saveOfflineGame(const std::string& encoded) override {
    offlineTries++;
    if (offlineFails) return false;
    offline = encoded;
    offlineSaves++;
    return true;
  }
};

struct FakeRng : tcgd::Rng {
  uint32_t s = 12345;
  uint32_t next32() override {
    s = s * 1664525u + 1013904223u;
    return s;
  }
};

// A DeviceGame JSON object. lives.size() seats, ids 101, 102, ...
inline std::string gameJson(long long id, const std::string& version, const std::vector<int>& lives,
                            const char* status = "active", const std::vector<std::string>& results = {}) {
  std::string s = "{\"id\":" + std::to_string(id) + ",\"version\":\"" + version +
                  "\",\"name\":null,\"format\":\"commander\",\"status\":\"" + status +
                  "\",\"starting_life\":40,\"started_at\":\"2026-12-21T19:04:11.512Z\",\"finished_at\":" +
                  (std::string(status) == "finished" ? "\"2026-12-21T20:00:00Z\"" : "null") + ",\"players\":[";
  for (size_t i = 0; i < lives.size(); i++) {
    if (i) s += ",";
    std::string res = i < results.size() ? results[i] : "none";
    s += "{\"id\":" + std::to_string(101 + i) + ",\"position\":" + std::to_string(i) + ",\"name\":\"Player " +
         std::to_string(i + 1) + "\",\"life\":" + std::to_string(lives[i]) +
         ",\"starting_life\":40,\"rotation\":0,\"result\":\"" + res + "\",\"future_field\":[1,2]}";
  }
  return s + "],\"unknown\":{\"x\":1}}";
}

inline tcgd::DeviceGame makeGame(long long id, const std::string& version, const std::vector<int>& lives,
                                 const char* status = "active") {
  tcgd::DeviceGame g;
  std::string body = "{\"game\":" + gameJson(id, version, lives, status) + "}";
  std::string err;
  tcgd::parseGameEnvelope(body.data(), body.size(), g, err);
  return g;
}

inline tcgd::HttpResponse resp(int status, const std::string& body = "", uint32_t retryAfter = 0) {
  tcgd::HttpResponse r;
  r.status = status;
  r.body = body;
  r.retryAfterSec = retryAfter;
  return r;
}

inline std::string pairJson(const std::string& code = "ABCD-EFGH") {
  return "{\"device_secret\":\"" + std::string(64, 'a') + "\",\"user_code\":\"" + code +
         "\",\"verification_url\":\"https://t.example/life-devices/pair?code=" + code +
         "\",\"expires_in\":600,\"interval\":5}";
}

inline std::string approvedJson() {
  return "{\"status\":\"approved\",\"token\":\"tcgd_" + std::string(64, 'b') +
         "\",\"device_id\":12,\"name\":\"Kitchen table\"}";
}

inline std::string lifeOk(const std::string& game, bool dup = false, long long eventId = 555) {
  return std::string("{\"duplicate\":") + (dup ? "true" : "false") + ",\"event_id\":" + std::to_string(eventId) +
         ",\"game\":" + game + "}";
}
