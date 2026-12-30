#include "voice_audio.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace tcgd {

namespace {
int16_t clip16(float v) { return (int16_t)std::lround(std::max(-32768.0f, std::min(32767.0f, v))); }
}  // namespace

int voiceLevel(float rms) {
  if (rms < 1.0f) return 0;
  return std::max(0, std::min(100, (int)std::lround((20.0f * std::log10(rms) - 30.0f) * 2.0f)));
}

void VoiceRecorder::begin(int16_t* buf, size_t capacity) {
  *this = VoiceRecorder();
  buf_ = buf;
  capacity_ = capacity;
  blocks_.reserve(capacity / kBlock + 1);
}

void VoiceRecorder::endBlock() {
  float rms = std::sqrt(blockSum_ / (float)blockCount_);
  blocks_.push_back((uint16_t)std::min(65535.0f, rms));
  level_ = voiceLevel(rms);
  blockSum_ = 0;
  blockCount_ = 0;
}

bool VoiceRecorder::feed(const int16_t* raw, size_t n) {
  constexpr float kPole = 0.98f;  // high-pass at rate * (1 - pole) / 2 pi = 51 Hz
  for (size_t i = 0; i < n; i++) {
    if (full()) return false;
    float x = raw[i];
    if (!primed_) {
      primed_ = true;
      lastIn_ = x;  // or the offset itself would be a step
    }
    lastOut_ = kPole * (lastOut_ + x - lastIn_);
    lastIn_ = x;
    if (skipped_ < kSettle) {
      skipped_++;
      continue;
    }
    buf_[count_++] = clip16(lastOut_);
    blockSum_ += lastOut_ * lastOut_;
    if (++blockCount_ == kBlock) endBlock();
  }
  return !full();
}

int VoiceRecorder::loudness() const {
  if (blocks_.empty()) return 0;
  std::vector<uint16_t> b = blocks_;
  size_t i = std::min<size_t>(3, b.size() - 1);
  std::nth_element(b.begin(), b.begin() + i, b.end(), std::greater<uint16_t>());
  return b[i];
}

void VoiceRecorder::finish() {
  float gain = std::min((float)kMaxGain, (float)kTargetRms / (float)std::max(1, loudness()));
  if (gain <= 1.0f) return;
  for (size_t i = 0; i < count_; i++) buf_[i] = clip16(buf_[i] * gain);
}

}  // namespace tcgd
