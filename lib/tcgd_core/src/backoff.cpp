#include "backoff.h"

namespace tcgd {

uint32_t Backoff::ceilingMs() const {
  uint64_t d = base_;
  for (uint32_t i = 0; i < failures_ && d < cap_; i++) d *= 2;
  return d > cap_ ? cap_ : (uint32_t)d;
}

uint32_t Backoff::nextDelayMs(uint32_t rand32) {
  uint32_t d = ceilingMs();
  if (failures_ < 32) failures_++;
  uint32_t half = d / 2;
  return half + (half == 0 ? 0 : rand32 % (d - half + 1));
}

uint32_t parseRetryAfter(const char* header, uint32_t fallbackSec, uint32_t maxSec) {
  uint32_t v = fallbackSec;
  if (header != nullptr) {
    const char* p = header;
    while (*p == ' ' || *p == '\t') p++;
    if (*p >= '0' && *p <= '9') {
      uint64_t x = 0;
      while (*p >= '0' && *p <= '9') {
        x = x * 10 + (uint64_t)(*p - '0');
        if (x > 0xFFFFFFFFULL) x = 0xFFFFFFFFULL;
        p++;
      }
      while (*p == ' ' || *p == '\t') p++;
      if (*p == '\0') v = (uint32_t)x;
    }
  }
  if (v < 1) v = 1;
  if (v > maxSec) v = maxSec;
  return v;
}

HttpOutcome classifyStatus(int status) {
  if (status >= 200 && status < 300) return HttpOutcome::Ok;
  if (status == 401) return HttpOutcome::Unauthorized;
  if (status == 429) return HttpOutcome::RateLimited;
  if (status == 404) return HttpOutcome::NotFound;
  if (status == 409) return HttpOutcome::Conflict;
  if (status == 422) return HttpOutcome::Unprocessable;
  if (status >= 400 && status < 500) return HttpOutcome::ClientError;
  return HttpOutcome::Transient;
}

}  // namespace tcgd
