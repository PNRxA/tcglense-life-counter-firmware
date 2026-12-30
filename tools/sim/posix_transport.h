// tcgd::Transport over plain POSIX sockets, for the host simulator. http://
// only (a local or LAN server); one connection per request (Connection: close).
#pragma once
#include <atomic>
#include <string>

#include "platform.h"

class PosixTransport : public tcgd::Transport {
 public:
  // `base` like "http://127.0.0.1:18080" (an optional path prefix is kept).
  bool configure(const std::string& base, std::string& err);
  tcgd::HttpResponse send(const tcgd::HttpRequest& req, uint32_t timeoutMs) override;
  // Test hook: the next N life writes reach the server, but their answers are
  // thrown away and reported as a transport error (a lost response).
  std::atomic<int> loseLifeResponses{0};
  std::atomic<int> losePrintResponses{0};  // likewise for voice prints
  // Set while the request that is out was cancelled: send() then gives up on it.
  std::atomic<bool> abort{false};

 private:
  std::string host_, port_, prefix_;
};
