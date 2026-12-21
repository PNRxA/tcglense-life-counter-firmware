// tcgd::Transport over HTTPClient: one kept-alive HTTP(S) connection,
// certificates verified against the embedded Mozilla CA bundle for https://
// servers. The firmware makes two of these - one per App channel.
#pragma once
#include <HTTPClient.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>

#include <string>

#include "platform.h"

namespace tcgd {

class HttpsTransport : public Transport {
 public:
  explicit HttpsTransport(const char* name) : name_(name) {}
  // `base` is a normalised base URL (see normalizeBaseUrl). Drops the connection.
  void configure(const std::string& base, bool https);
  HttpResponse send(const HttpRequest& req, uint32_t timeoutMs) override;
  void disconnect();

 private:
  WiFiClient& client();
  const char* name_;
  std::string base_;
  bool https_ = true;
  bool bundleSet_ = false;
  WiFiClientSecure secure_;
  WiFiClient plain_;
  HTTPClient http_;
};

}  // namespace tcgd
