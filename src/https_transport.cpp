#include "https_transport.h"

#include <esp_task_wdt.h>

#include <algorithm>

#include "backoff.h"
#include "board_pins.h"
#include "config.h"
#include "url.h"

// Mozilla CA bundle, embedded by board_build.embed_files (scripts/gen_crt_bundle.py).
extern const uint8_t x509_crt_bundle_start[] asm("_binary_data_cert_x509_crt_bundle_bin_start");
extern const uint8_t x509_crt_bundle_end[] asm("_binary_data_cert_x509_crt_bundle_bin_end");

namespace tcgd {

namespace {
// A list of 12 games x 12 seats is ~40 KB; anything bigger is not ours.
constexpr size_t kMaxBody = 64 * 1024;
const char* kCollect[] = {"Retry-After"};
// HTTPClient keeps it in 16 bits.
constexpr uint32_t kMaxTimeoutMs = 65000;

// A borrowed body, handed to HTTPClient a TCP segment at a time: the recording
// stays in PSRAM, never copied as a whole. It ends early (and the request
// with it) when cancelled or when sending takes too long altogether. Each piece
// feeds the watchdog.
class BodyStream : public Stream {
 public:
  BodyStream(const uint8_t* p, size_t n, const std::atomic<bool>* abort)
      : p_(p), n_(n), abort_(abort), start_(millis()) {}
  int available() override {
    if ((abort_ != nullptr && *abort_) || (started_ && millis() - start_ > VOICE_UPLOAD_MS)) return -1;
    return (int)n_;
  }
  size_t readBytes(char* out, size_t len) override {
    if (!started_) start_ = millis();  // from here on, not from connecting
    started_ = true;
    if (len > n_) len = n_;
    memcpy(out, p_, len);
    p_ += len;
    n_ -= len;
    if (esp_task_wdt_status(nullptr) == ESP_OK) esp_task_wdt_reset();
    return len;
  }
  int read() override {
    char c;
    return readBytes(&c, 1) == 1 ? (uint8_t)c : -1;
  }
  int peek() override { return n_ ? *p_ : -1; }
  size_t write(uint8_t) override { return 0; }

 private:
  const uint8_t* p_;
  size_t n_;
  const std::atomic<bool>* abort_;
  uint32_t start_;
  bool started_ = false;
};
}  // namespace

void HttpsTransport::configure(const std::string& base, bool https) {
  disconnect();
  base_ = base;
  https_ = https;
  if (https_ && !bundleSet_) {
    // Real verification: the server chain must lead to a CA in the bundle.
    // (There is deliberately no setInsecure() anywhere in this firmware.)
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    secure_.setCACertBundle(x509_crt_bundle_start, (size_t)(x509_crt_bundle_end - x509_crt_bundle_start));
#else
    secure_.setCACertBundle(x509_crt_bundle_start);
#endif
    secure_.setHandshakeTimeout(30);
    bundleSet_ = true;
  }
  http_.setReuse(true);
  http_.setConnectTimeout(HTTP_CONNECT_TIMEOUT_MS);
  http_.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  http_.setUserAgent("tcglense-life-counter/" TCGD_FIRMWARE_VERSION " (" BOARD_MODEL ")");
}

WiFiClient& HttpsTransport::client() { return https_ ? (WiFiClient&)secure_ : plain_; }

void HttpsTransport::disconnect() {
  http_.end();
  secure_.stop();
  plain_.stop();
}

HttpResponse HttpsTransport::send(const HttpRequest& req, uint32_t timeoutMs) {
  HttpResponse r;
  if (base_.empty()) {
    r.status = -1;
    r.error = "no server";
    return r;
  }
  std::string url = deviceUrl(base_, req.path);
  http_.setTimeout((uint16_t)std::min(timeoutMs, kMaxTimeoutMs));
  if (!http_.begin(client(), String(url.c_str()))) {
    r.status = -1;
    r.error = "bad URL";
    return r;
  }
  http_.collectHeaders(kCollect, 1);
  http_.addHeader("Accept", "application/json");
  if (!req.bearer.empty()) http_.addHeader("Authorization", String(("Bearer " + req.bearer).c_str()));
  int code;
  if (std::string(req.method) == "POST") {
    http_.addHeader("Content-Type", req.contentType);
    if (req.data != nullptr) {
      BodyStream body(req.data, req.dataLen, abort_);
      code = http_.sendRequest("POST", &body, req.dataLen);
    } else {
      code = http_.sendRequest("POST", (uint8_t*)req.body.data(), req.body.size());
    }
  } else {
    code = http_.GET();
  }
  r.status = code;
  if (code <= 0) {
    r.error = HTTPClient::errorToString(code).c_str();
    http_.end();
    client().stop();  // never reuse a connection in an unknown state
    log_w("[%s] %s %s: %s", name_, req.method, req.path.c_str(), r.error.c_str());
    return r;
  }
  if (code == 429) r.retryAfterSec = parseRetryAfter(http_.header("Retry-After").c_str(), 5, 600);
  int size = http_.getSize();
  if (size < 0 || size <= (int)kMaxBody) {
    String s = http_.getString();
    if (s.length() <= kMaxBody) r.body = s.c_str();
  } else {
    client().stop();  // unread oversized body: drop the connection
  }
  http_.end();
  log_d("[%s] %s %s -> %d (%u bytes)", name_, req.method, req.path.c_str(), code, (unsigned)r.body.size());
  return r;
}

}  // namespace tcgd
