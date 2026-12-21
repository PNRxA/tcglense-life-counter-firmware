#include "knob.h"

#include <Arduino.h>
#include <esp_timer.h>

#include <atomic>

#include "board_pins.h"
#include "config.h"
#include "input.h"

namespace tcgd {

namespace {

std::atomic<int> g_steps{0};
KnobDecoder* g_decoder = nullptr;
esp_timer_handle_t g_timer = nullptr;

void sampleKnob(void*) {
  // Runs in the esp_timer task (not an ISR). Active LOW on both lines.
  bool cw = digitalRead(PIN_KNOB_CW) == LOW;
  bool ccw = digitalRead(PIN_KNOB_CCW) == LOW;
  int s = g_decoder->sample(cw, ccw, (uint64_t)esp_timer_get_time());
  if (s) g_steps.fetch_add(s, std::memory_order_relaxed);
}

}  // namespace

bool Knob::begin() {
  pinMode(PIN_KNOB_CW, INPUT_PULLUP);  // the Guition board also has external 10k pull-ups
  pinMode(PIN_KNOB_CCW, INPUT_PULLUP);
  KnobDecoder::Config c;
  c.invert = KNOB_INVERT != 0;
  g_decoder = new KnobDecoder(c);
  esp_timer_create_args_t args = {};
  args.callback = &sampleKnob;
  args.name = "knob";
  if (esp_timer_create(&args, &g_timer) != ESP_OK) return false;
  return esp_timer_start_periodic(g_timer, KNOB_SAMPLE_US) == ESP_OK;
}

int Knob::take() { return g_steps.exchange(0, std::memory_order_relaxed); }

}  // namespace tcgd
