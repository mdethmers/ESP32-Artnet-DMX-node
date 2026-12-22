#include "DmxOutput.h"

#include <Arduino.h>
#include <driver/uart.h>
#include <esp_log.h>

namespace {
struct Output {
  uart_port_t uart;
  int tx;
  int de;
};
constexpr Output outputs[DmxPortCount] = {
  {UART_NUM_2, 17, 16}, {UART_NUM_1, 26, 33}, {UART_NUM_0, 13, 14}
};
DmxFrame frames[DmxPortCount] = {};
DmxRenderer renderFrame;
constexpr TickType_t RefreshTicks = pdMS_TO_TICKS(25);

void transmit(void *) {
  TickType_t lastWake = xTaskGetTickCount();
  for (;;) {
    renderFrame(frames);
    bool ready = true;
    for (auto &out : outputs) {
      if (uart_wait_tx_done(out.uart, pdMS_TO_TICKS(40)) != ESP_OK) ready = false;
    }
    if (ready) {
      for (auto &out : outputs) uart_set_line_inverse(out.uart, UART_SIGNAL_TXD_INV);
      delayMicroseconds(120); // BREAK
      for (auto &out : outputs) uart_set_line_inverse(out.uart, UART_SIGNAL_INV_DISABLE);
      delayMicroseconds(16); // Mark after break
      // Each driver queues the whole frame so all three UARTs transmit concurrently.
      for (size_t i = 0; i < DmxPortCount; ++i) {
        uart_write_bytes(outputs[i].uart, frames[i], sizeof(DmxFrame));
      }
    }
    const TickType_t now = xTaskGetTickCount();
    if (now - lastWake >= RefreshTicks) lastWake = now;
    vTaskDelayUntil(&lastWake, RefreshTicks);
  }
}
}

void disableDmxOutputs() {
  for (auto &out : outputs) {
    pinMode(out.de, OUTPUT);
    digitalWrite(out.de, LOW);
  }
}

bool beginDmxOutput(DmxRenderer render) {
  if (!render || renderFrame) return false;
  // UART0 is port C. Console messages would corrupt its DMX frames.
  esp_log_level_set("*", ESP_LOG_NONE);
  uart_config_t config = {};
  config.baud_rate = 250000;
  config.data_bits = UART_DATA_8_BITS;
  config.parity = UART_PARITY_DISABLE;
  config.stop_bits = UART_STOP_BITS_2;
  config.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  config.source_clk = UART_SCLK_APB;
  size_t installed = 0;
  for (auto &out : outputs) {
    if (uart_param_config(out.uart, &config) != ESP_OK ||
        uart_driver_install(out.uart, 256, 1024, 0, nullptr, 0) != ESP_OK) break;
    ++installed;
    if (uart_set_pin(out.uart, out.tx, UART_PIN_NO_CHANGE,
                     UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) goto failed;
  }
  if (installed == DmxPortCount) {
    renderFrame = render;
    for (auto &out : outputs) digitalWrite(out.de, HIGH);
    if (xTaskCreatePinnedToCore(transmit, "dmx-out", 4096, nullptr, 3, nullptr, 1) == pdPASS)
      return true;
  }
failed:
  disableDmxOutputs();
  while (installed) uart_driver_delete(outputs[--installed].uart);
  renderFrame = nullptr;
  return false;
}
