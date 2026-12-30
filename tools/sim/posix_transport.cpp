#include "posix_transport.h"

#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstring>

#include "backoff.h"
#include "url.h"

namespace {

int64_t msNow() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

std::string lower(std::string s) {
  for (auto& c : s) c = (char)tolower((unsigned char)c);
  return s;
}

// Decode a chunked body; false if malformed or incomplete.
bool dechunk(const std::string& in, std::string& out) {
  size_t p = 0;
  out.clear();
  for (;;) {
    size_t eol = in.find("\r\n", p);
    if (eol == std::string::npos) return false;
    size_t n = strtoul(in.substr(p, eol - p).c_str(), nullptr, 16);
    p = eol + 2;
    if (n == 0) return true;
    if (p + n + 2 > in.size()) return false;
    out.append(in, p, n);
    p += n + 2;
  }
}

}  // namespace

bool PosixTransport::configure(const std::string& base, std::string& err) {
  tcgd::BaseUrl b = tcgd::normalizeBaseUrl(base);
  if (!b.ok) {
    err = b.error;
    return false;
  }
  if (b.https) {
    err = "the simulator speaks plain http:// only (point it at a local server)";
    return false;
  }
  std::string rest = b.url.substr(7);
  size_t slash = rest.find('/');
  std::string hostport = slash == std::string::npos ? rest : rest.substr(0, slash);
  prefix_ = slash == std::string::npos ? "" : rest.substr(slash);
  size_t colon = hostport.rfind(':');
  host_ = colon == std::string::npos ? hostport : hostport.substr(0, colon);
  port_ = colon == std::string::npos ? "80" : hostport.substr(colon + 1);
  return true;
}

tcgd::HttpResponse PosixTransport::send(const tcgd::HttpRequest& req, uint32_t timeoutMs) {
  tcgd::HttpResponse r;
  int64_t deadline = msNow() + timeoutMs;
  addrinfo hints{}, *res = nullptr;
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  if (getaddrinfo(host_.c_str(), port_.c_str(), &hints, &res) != 0 || res == nullptr) {
    r.status = -1;
    r.error = "DNS failure";
    return r;
  }
  int fd = -1;
  for (addrinfo* a = res; a; a = a->ai_next) {
    fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
    if (fd < 0) continue;
    if (connect(fd, a->ai_addr, a->ai_addrlen) == 0) break;
    close(fd);
    fd = -1;
  }
  freeaddrinfo(res);
  if (fd < 0) {
    r.status = -1;
    r.error = std::string("connection refused: ") + strerror(errno);
    return r;
  }
  std::string path = prefix_ + tcgd::kDeviceApiPath + req.path;
  std::string msg = std::string(req.method) + " " + path + " HTTP/1.1\r\nHost: " + host_ + ":" + port_ +
                    "\r\nUser-Agent: tcglense-life-counter-sim/" TCGD_FIRMWARE_VERSION
                    "\r\nAccept: application/json\r\nConnection: close\r\n";
  if (!req.bearer.empty()) msg += "Authorization: Bearer " + req.bearer + "\r\n";
  if (std::string(req.method) == "POST") {
    size_t n = req.data ? req.dataLen : req.body.size();
    msg += std::string("Content-Type: ") + req.contentType + "\r\nContent-Length: " + std::to_string(n) + "\r\n";
  }
  msg += "\r\n" + req.body;
  if (req.data) msg.append((const char*)req.data, req.dataLen);
  size_t off = 0;
  while (off < msg.size()) {
    ssize_t n = ::send(fd, msg.data() + off, msg.size() - off, MSG_NOSIGNAL);
    if (n <= 0) {
      close(fd);
      r.status = -1;
      r.error = "send failed";
      return r;
    }
    off += (size_t)n;
  }
  std::string in;
  char buf[8192];
  for (;;) {
    int64_t left = deadline - msNow();
    if (left <= 0) {
      close(fd);
      r.status = -2;
      r.error = "read timeout";
      return r;
    }
    if (abort) {
      close(fd);
      r.status = -3;
      r.error = "cancelled";
      return r;
    }
    pollfd p{fd, POLLIN, 0};
    int pr = poll(&p, 1, (int)(left < 50 ? left : 50));
    if (pr <= 0) continue;
    ssize_t n = recv(fd, buf, sizeof(buf), 0);
    if (n < 0) {
      close(fd);
      r.status = -1;
      r.error = "connection reset";
      return r;
    }
    if (n == 0) break;
    in.append(buf, (size_t)n);
    if (in.size() > 1024 * 1024) break;
  }
  close(fd);
  size_t hdrEnd = in.find("\r\n\r\n");
  if (hdrEnd == std::string::npos || in.compare(0, 5, "HTTP/") != 0) {
    r.status = -1;
    r.error = "malformed response";
    return r;
  }
  std::string head = in.substr(0, hdrEnd);
  std::string body = in.substr(hdrEnd + 4);
  size_t sp = head.find(' ');
  r.status = atoi(head.c_str() + sp + 1);
  bool chunked = false;
  size_t pos = head.find("\r\n");
  while (pos != std::string::npos && pos < head.size()) {
    size_t next = head.find("\r\n", pos + 2);
    std::string line = head.substr(pos + 2, next == std::string::npos ? std::string::npos : next - pos - 2);
    size_t colon = line.find(':');
    if (colon != std::string::npos) {
      std::string k = lower(line.substr(0, colon));
      std::string v = line.substr(colon + 1);
      while (!v.empty() && v[0] == ' ') v.erase(0, 1);
      if (k == "transfer-encoding" && lower(v).find("chunked") != std::string::npos) chunked = true;
      if (k == "retry-after" && r.status == 429) r.retryAfterSec = tcgd::parseRetryAfter(v.c_str(), 5, 600);
    }
    pos = next;
  }
  if (chunked) {
    std::string d;
    if (!dechunk(body, d)) {
      r.status = -1;
      r.error = "bad chunked body";
      return r;
    }
    body.swap(d);
  }
  r.body = body;
  auto endsWith = [&](const std::string& end) {
    return req.path.size() > end.size() && req.path.compare(req.path.size() - end.size(), end.size(), end) == 0;
  };
  std::atomic<int>& lose = endsWith("/print") ? losePrintResponses : loseLifeResponses;
  if ((endsWith("/life") || endsWith("/print")) && lose > 0) {
    lose--;
    tcgd::HttpResponse lost;
    lost.status = -1;
    lost.error = "simulated lost response (the server answered " + std::to_string(r.status) + ")";
    return lost;
  }
  return r;
}
