#include <Arduino.h>
#include <driver/gpio.h>
#include <driver/rmt_tx.h>
#include "config.h"
#include "pwm_output.h"
#include "pwm_period.h"

namespace {
rmt_channel_handle_t channel = nullptr;
rmt_encoder_handle_t encoder = nullptr;
portMUX_TYPE pendingMux = portMUX_INITIALIZER_UNLOCKED;
servo::PwmPeriod pendingPeriod{};
// The infinite transaction's payload must remain alive until shutdown.
uint8_t streamToken = 0;

size_t IRAM_ATTR encodeNextPeriod(const void *, size_t, size_t,
                                 size_t symbolsFree, rmt_symbol_word_t *symbols,
                                 bool *done, void *) {
  *done = false;
  if (symbolsFree < servo::PwmPeriodSymbols) return 0;

  // Copy a single consistent snapshot directly to the inactive RMT half.
  // No allocation, waveform arithmetic, or calls into flash from this ISR.
  portENTER_CRITICAL_ISR(&pendingMux);
  for (size_t i = 0; i < servo::PwmPeriodSymbols; ++i) {
    symbols[i].val = pendingPeriod.symbols[i];
  }
  portEXIT_CRITICAL_ISR(&pendingMux);
  return servo::PwmPeriodSymbols;
}
} // namespace

void setPwmWaveform(servo::Waveform wave) {
  const auto next = servo::encodePwmPeriod(wave);
  portENTER_CRITICAL(&pendingMux);
  pendingPeriod = next;
  portEXIT_CRITICAL(&pendingMux);

  if (channel) return; // Updates only publish data; never reset the transmitter.

  rmt_tx_channel_config_t cfg{};
  cfg.gpio_num = static_cast<gpio_num_t>(PWM_PIN);
  cfg.clk_src = RMT_CLK_SRC_DEFAULT;
  cfg.resolution_hz = 1000000;
  cfg.mem_block_symbols = 2 * servo::PwmPeriodSymbols;
  cfg.trans_queue_depth = 1;
  cfg.intr_priority = 3;
  ESP_ERROR_CHECK(rmt_new_tx_channel(&cfg, &channel));

  rmt_simple_encoder_config_t enc{};
  enc.callback = encodeNextPeriod;
  enc.min_chunk_size = servo::PwmPeriodSymbols;
  ESP_ERROR_CHECK(rmt_new_simple_encoder(&enc, &encoder));
  ESP_ERROR_CHECK(rmt_enable(channel));

  // Never finish the transaction: ping-pong refill emits complete periods,
  // and RMT generates every edge without a task/ISR at the pulse boundary.
  rmt_transmit_config_t tx{};
  ESP_ERROR_CHECK(rmt_transmit(channel, encoder, &streamToken,
                             sizeof(streamToken), &tx));
}

void stopPwmOutput() {
  if (channel) ESP_ERROR_CHECK(rmt_disable(channel));
  gpio_reset_pin(static_cast<gpio_num_t>(PWM_PIN));
  gpio_set_direction(static_cast<gpio_num_t>(PWM_PIN), GPIO_MODE_OUTPUT);
  gpio_set_level(static_cast<gpio_num_t>(PWM_PIN), 0);
}
