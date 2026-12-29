// Settings kept in NVS (flash) under the "tcgd" namespace. Wi-Fi credentials
// are stored separately by the ESP32 Wi-Fi driver (WiFiManager saves them).
#pragma once
#include <string>

#include "platform.h"

namespace tcgd {

class NvsStorage : public Storage {
 public:
  void load(StoredSettings& s, std::string& apPassword);
  void saveServer(const std::string& server);
  void saveApPassword(const std::string& pw);
  void saveCredential(const std::string& token, const std::string& server, long long deviceId,
                      const std::string& name) override;
  void clearCredential() override;
  bool saveOfflineGame(const std::string& encoded) override;
  void saveLedBrightness(int percent) override;
  void saveScreenBrightness(int percent) override;
  void saveDimAfter(int seconds) override;
  void saveScreenOff(int seconds) override;
  void wipe();  // factory reset of everything in our namespace
};

}  // namespace tcgd
