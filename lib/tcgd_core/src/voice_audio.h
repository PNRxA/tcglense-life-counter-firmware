// What happens to the microphone's samples on their way to the server: 16 kHz
// mono 16-bit in, the same format out, cleaned up. Pure, host-tested; the
// device feeds it from the I2S driver (src/mic.*), the simulator from a file.
//
//   * the first kSettle samples are dropped: the microphone wakes up when its
//     clock starts, and the vibration motor has just ticked
//   * a one-pole high-pass (about 50 Hz) removes the DC offset and rumble
//   * finish() brings quiet speech up with one gain for the whole clip, and
//     clips what would overflow
//   * the loudness of every 50 ms tells near-silence from speech and drives
//     the level meter
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <vector>

namespace tcgd {

constexpr uint32_t kVoiceRate = 16000;                     // samples per second
constexpr uint32_t kVoiceMaxMs = 10000;                    // recording stops by itself
constexpr uint32_t kVoiceMinMs = 100;                      // the server refuses less
constexpr size_t kVoiceMaxSamples = kVoiceRate / 1000 * kVoiceMaxMs;  // 320 000 bytes

class VoiceRecorder {
 public:
  static constexpr size_t kSettle = kVoiceRate / 1000 * 150;
  static constexpr size_t kBlock = kVoiceRate / 1000 * 50;
  // RMS (of 32767) below which a clip counts as silent. Speech at 1-2 m was
  // measured at 400-800 on this microphone by another firmware (docs/hardware.md).
  static constexpr int kSilentRms = 40;
  static constexpr int kTargetRms = 6000;  // what finish() raises quiet speech to
  static constexpr int kMaxGain = 16;

  // `buf` holds `capacity` samples and outlives the recording.
  void begin(int16_t* buf, size_t capacity);
  // Raw samples from the microphone. False once the buffer is full.
  bool feed(const int16_t* raw, size_t n);
  // After the last feed(): applies the gain in place. Call it once.
  void finish();

  size_t count() const { return count_; }
  uint32_t ms() const { return (uint32_t)(count_ / (kVoiceRate / 1000)); }
  bool settled() const { return skipped_ >= kSettle; }
  bool full() const { return count_ >= capacity_; }
  int level() const { return level_; }  // of the last 50 ms, 0-100 on a dB scale
  // Loudness of the clip's speech: its 4th loudest 50 ms, so that a knock on
  // the case (stopping is a tap on it) doesn't count.
  int loudness() const;
  bool silent() const { return loudness() < kSilentRms; }

 private:
  void endBlock();
  int16_t* buf_ = nullptr;
  size_t capacity_ = 0, count_ = 0, skipped_ = 0;
  bool primed_ = false;
  float lastIn_ = 0, lastOut_ = 0;
  float blockSum_ = 0;
  size_t blockCount_ = 0;
  std::vector<uint16_t> blocks_;  // RMS of each
  int level_ = 0;
};

// RMS -> 0-100: 30 dB re 1 LSB (the noise floor) is 0, 80 dB (loud, close) is 100.
int voiceLevel(float rms);

}  // namespace tcgd
