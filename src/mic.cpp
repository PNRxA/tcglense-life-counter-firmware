#include "mic.h"

#include <Arduino.h>
#include <driver/i2s_pdm.h>

#include "board_pins.h"
#include "config.h"
#include "voice_audio.h"

namespace tcgd {

namespace {
// 8 x 32 ms: the voice task can be held up that long (rendering holds the App's
// lock) before samples are lost. 8 KB of internal RAM, only while listening.
constexpr uint32_t kDmaBuffers = 8, kDmaFrames = 512;
}  // namespace

bool Mic::present() { return TCGD_VOICE && PIN_MIC_CLK >= 0 && PIN_MIC_DATA >= 0 && psramFound(); }

bool Mic::begin(std::string& why) {
  end();
  // PDM input exists on I2S0 only.
  i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  chan.dma_desc_num = kDmaBuffers;
  chan.dma_frame_num = kDmaFrames;
  i2s_chan_handle_t rx = nullptr;
  esp_err_t e = i2s_new_channel(&chan, nullptr, &rx);
  if (e == ESP_OK) {
    channel_ = rx;
    i2s_pdm_rx_config_t cfg = {
        .clk_cfg = I2S_PDM_RX_CLK_DEFAULT_CONFIG(kVoiceRate),
        .slot_cfg = I2S_PDM_RX_SLOT_PCM_FMT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {.clk = (gpio_num_t)PIN_MIC_CLK, .din = (gpio_num_t)PIN_MIC_DATA, .invert_flags = {.clk_inv = 0}},
    };
    cfg.slot_cfg.slot_mask = MIC_SLOT_LEFT ? I2S_PDM_SLOT_LEFT : I2S_PDM_SLOT_RIGHT;
    e = i2s_channel_init_pdm_rx_mode(rx, &cfg);
  }
  if (e == ESP_OK) e = i2s_channel_enable(rx);
  if (e == ESP_OK) return true;
  why = std::string("microphone error ") + esp_err_to_name(e);
  end();
  return false;
}

size_t Mic::read(int16_t* out, size_t n, uint32_t timeoutMs) {
  if (channel_ == nullptr) return 0;
  size_t got = 0;
  i2s_channel_read((i2s_chan_handle_t)channel_, out, n * sizeof(int16_t), &got, timeoutMs);
  return got / sizeof(int16_t);  // a timeout may still have brought some
}

void Mic::end() {
  if (channel_ == nullptr) return;
  i2s_channel_disable((i2s_chan_handle_t)channel_);  // refuses if it never started: fine
  i2s_del_channel((i2s_chan_handle_t)channel_);
  channel_ = nullptr;
  pinMode(PIN_MIC_CLK, OUTPUT);  // no stray clock edges
  digitalWrite(PIN_MIC_CLK, LOW);
}

}  // namespace tcgd
