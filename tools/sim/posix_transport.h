// tcgd::Transport over plain POSIX sockets, for the host simulator. http://
// only (a local or LAN server); one connection per request (Connection: close).
#pragma once
#include <string>

#include "platform.h"

class PosixTransport : public tcgd::Transport {
 public:
  // `base` like "http://127.0.0.1:18080" (an optional path prefix is kept).
  bool configure(const std::string& base, std::string& err);
  tcgd::HttpResponse send(const tcgd::HttpRequest& req, uint32_t timeoutMs) override;

 private:
  std::string host_, port_, prefix_;
};
