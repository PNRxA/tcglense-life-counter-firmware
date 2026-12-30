// The board's PDM microphone over ESP-IDF's I2S driver: 16 kHz mono 16-bit, on
// only between begin() and end(). Used by the voice task alone.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <string>

namespace tcgd {

class Mic {
 public:
  // The board has one, the build may use it, and there is PSRAM for a recording.
  static bool present();
  // Starts the clock. False with a reason if the driver refuses.
  bool begin(std::string& why);
  // Up to `n` samples as the hardware delivers them (DC offset and all); waits
  // for them, at most `timeoutMs`. 0 if none came.
  size_t read(int16_t* out, size_t n, uint32_t timeoutMs);
  // Stops the clock: the microphone goes to sleep.
  void end();

 private:
  void* channel_ = nullptr;
};

}  // namespace tcgd
