#include "storage.h"

#include <Preferences.h>

namespace tcgd {

namespace {
const char* kNs = "tcgd";

std::string getStr(Preferences& p, const char* key) {
  String v = p.getString(key, "");
  return std::string(v.c_str());
}
}  // namespace

void NvsStorage::load(StoredSettings& s, std::string& apPassword) {
  Preferences p;
  if (!p.begin(kNs, true)) return;  // namespace doesn't exist yet: defaults
  s.server = getStr(p, "server");
  s.token = getStr(p, "token");
  s.tokenServer = getStr(p, "tokserver");
  s.deviceId = p.getLong64("did", 0);
  s.deviceName = getStr(p, "dname");
  s.offlineGame = getStr(p, "offgame");
  apPassword = getStr(p, "appass");
  s.ledBrightness = p.getInt("ledpct", s.ledBrightness);
  s.screenBrightness = p.getInt("scrpct", s.screenBrightness);
  s.dimAfter = p.getInt("dimafter", s.dimAfter);
  s.screenOff = p.getInt("scroff", s.screenOff);
  p.end();
}

void NvsStorage::saveServer(const std::string& server) {
  Preferences p;
  if (!p.begin(kNs, false)) return;
  p.putString("server", server.c_str());
  p.end();
}

void NvsStorage::saveCredential(const std::string& token, const std::string& server, long long id,
                                const std::string& name) {
  Preferences p;
  if (!p.begin(kNs, false)) return;
  p.putString("token", token.c_str());
  p.putString("tokserver", server.c_str());
  p.putLong64("did", id);
  p.putString("dname", name.c_str());
  p.end();  // commits
}

void NvsStorage::clearCredential() {
  Preferences p;
  if (!p.begin(kNs, false)) return;
  p.remove("token");
  p.remove("tokserver");
  p.remove("did");
  p.remove("dname");
  p.end();
}

bool NvsStorage::saveOfflineGame(const std::string& encoded) {
  Preferences p;
  if (!p.begin(kNs, false)) return false;
  bool ok = p.putString("offgame", encoded.c_str()) == encoded.size();  // commits
  p.end();
  return ok;
}

void NvsStorage::saveLedBrightness(int percent) {
  Preferences p;
  if (!p.begin(kNs, false)) return;
  p.putInt("ledpct", percent);
  p.end();
}

void NvsStorage::saveScreenBrightness(int percent) {
  Preferences p;
  if (!p.begin(kNs, false)) return;
  p.putInt("scrpct", percent);
  p.end();
}

void NvsStorage::saveDimAfter(int seconds) {
  Preferences p;
  if (!p.begin(kNs, false)) return;
  p.putInt("dimafter", seconds);
  p.end();
}

void NvsStorage::saveScreenOff(int seconds) {
  Preferences p;
  if (!p.begin(kNs, false)) return;
  p.putInt("scroff", seconds);
  p.end();
}

void NvsStorage::saveApPassword(const std::string& pw) {
  Preferences p;
  if (!p.begin(kNs, false)) return;
  p.putString("appass", pw.c_str());
  p.end();
}

void NvsStorage::wipe() {
  Preferences p;
  if (!p.begin(kNs, false)) return;
  p.clear();
  p.end();
}

}  // namespace tcgd
