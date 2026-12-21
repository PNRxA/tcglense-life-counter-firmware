// Retry policy: exponential backoff with jitter and a cap, Retry-After parsing,
// and classification of HTTP outcomes into what the device should do next.
#pragma once
#include <stdint.h>

namespace tcgd {

class Backoff {
 public:
  Backoff(uint32_t baseMs, uint32_t capMs) : base_(baseMs), cap_(capMs) {}
  // Delay before the next attempt after another failure. `rand32` is any
  // random 32-bit value (esp_random() on the device); the result is in
  // [d/2, d] where d = min(cap, base * 2^failures) - "equal jitter".
  uint32_t nextDelayMs(uint32_t rand32);
  void reset() { failures_ = 0; }
  uint32_t failures() const { return failures_; }
  // The un-jittered ceiling for the current failure count (for logging/tests).
  uint32_t ceilingMs() const;

 private:
  uint32_t base_;
  uint32_t cap_;
  uint32_t failures_ = 0;
};

// Retry-After as delta-seconds ("120"). Anything else (an HTTP-date, junk,
// empty) yields `fallbackSec`. The result is clamped to [1, maxSec].
uint32_t parseRetryAfter(const char* header, uint32_t fallbackSec, uint32_t maxSec);

// What a device-route HTTP status means for the caller.
enum class HttpOutcome {
  Ok,             // 2xx
  Unauthorized,   // 401: wipe the credential (or the pairing) and pair again
  RateLimited,    // 429: wait Retry-After
  NotFound,       // 404: game (or seat) gone
  Conflict,       // 409: game_finished
  Unprocessable,  // 422: a bound, a full history, change_id_reused
  ClientError,    // other 4xx (400/415/403...): our bug or a contract change
  Transient,      // 5xx, or a transport error (status <= 0): back off and retry
};
HttpOutcome classifyStatus(int status);

}  // namespace tcgd
