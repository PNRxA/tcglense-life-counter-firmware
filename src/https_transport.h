// tcgd::Transport over HTTPClient: one kept-alive HTTP(S) connection,
// certificates verified against the embedded Mozilla CA bundle for https://
// servers. The firmware makes two of these, one per App channel, and a third
// while a voice print is open.
#pragma once
#include <HTTPClient.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>

#include <atomic>
#include <string>

#include "platform.h"

namespace tcgd {

// A connection that looks closed as soon as `*abort` is set, which is how
// HTTPClient, waiting for an answer, can be made to give up.
template <class Client>
class AbortableClient : public Client {
 public:
  const std::atomic<bool>* abort = nullptr;
  uint8_t connected() override { return abort != nullptr && *abort ? 0 : Client::connected(); }
};

class HttpsTransport : public Transport {
 public:
  // `abort` (may be null): while it is true, send() stops waiting and fails.
  // It can't interrupt connecting (10 s, plus the TLS handshake).
  explicit HttpsTransport(const char* name, const std::atomic<bool>* abort = nullptr) : name_(name), abort_(abort) {
    secure_.abort = abort;
    plain_.abort = abort;
  }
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
  const std::atomic<bool>* abort_;
  AbortableClient<WiFiClientSecure> secure_;
  AbortableClient<WiFiClient> plain_;
  HTTPClient http_;
};

}  // namespace tcgd
