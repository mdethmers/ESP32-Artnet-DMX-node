#include "DmxOutput.h"

#include <Arduino.h>
#include <driver/gpio.h>
#include <driver/uart.h>

namespace {
constexpr uart_port_t Port = UART_NUM_2;
constexpr uint32_t BreakUs = 120;
constexpr uint32_t MarkAfterBreakUs = 16;
constexpr TickType_t RefreshTicks = pdMS_TO_TICKS(25);
constexpr TickType_t TxTimeout = pdMS_TO_TICKS(40);

bool (*renderFrame)(uint8_t *, uint32_t) = nullptr;

void transmit(void *) {
  uint8_t frame[DmxSlotCount + 1] = {};
  TickType_t lastWake = xTaskGetTickCount();
  bool blackoutTransmitted = false;
  bool txError = false;
  for (;;) {
    bool blackout = false;
    bool sent = false;
    if (uart_wait_tx_done(Port, TxTimeout) == ESP_OK) {
      blackout = renderFrame(frame + 1, millis());
      // Invert the idle TX line for BREAK, then restore the idle mark before the start code.
      uart_set_line_inverse(Port, UART_SIGNAL_TXD_INV);
      delayMicroseconds(BreakUs);
      uart_set_line_inverse(Port, UART_SIGNAL_INV_DISABLE);
      delayMicroseconds(MarkAfterBreakUs);
      sent = uart_write_bytes(Port, frame, sizeof(frame)) == int(sizeof(frame)) &&
             uart_wait_tx_done(Port, TxTimeout) == ESP_OK;
    }

    if (!sent && !txError) Serial.println("DMX UART did not complete a frame");
    txError = !sent;
    if (sent && blackout != blackoutTransmitted) {
      Serial.println(blackout ? "DMX blackout transmitted: 512 zero slots"
                              : "DMX output resumed: network data received or hold selected");
      blackoutTransmitted = blackout;
    }
    // If transmission was interrupted for longer than one period, resume at the next period.
    const TickType_t now = xTaskGetTickCount();
    if (now - lastWake >= RefreshTicks) lastWake = now;
    vTaskDelayUntil(&lastWake, RefreshTicks);
  }
}
}

bool beginDmxOutput(bool (*render)(uint8_t *, uint32_t)) {
  if (!render || renderFrame) return false;

  gpio_set_level(gpio_num_t(DmxDirectionPin), 0);
  gpio_set_direction(gpio_num_t(DmxDirectionPin), GPIO_MODE_OUTPUT);

  uart_config_t config = {};
  config.baud_rate = 250000;
  config.data_bits = UART_DATA_8_BITS;
  config.parity = UART_PARITY_DISABLE;
  config.stop_bits = UART_STOP_BITS_2;
  config.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  config.source_clk = UART_SCLK_APB;
  if (uart_param_config(Port, &config) != ESP_OK ||
      // With no TX ring buffer, a successful write puts every byte into the UART.
      uart_driver_install(Port, 256, 0, 0, nullptr, 0) != ESP_OK) {
    return false;
  }
  if (uart_set_pin(Port, DmxDataPin, UART_PIN_NO_CHANGE,
                   UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) {
    uart_driver_delete(Port);
    return false;
  }

  renderFrame = render;
  gpio_set_level(gpio_num_t(DmxDirectionPin), 1);
  if (xTaskCreatePinnedToCore(transmit, "dmx-out", 3072, nullptr, 3, nullptr, 1) != pdPASS) {
    gpio_set_level(gpio_num_t(DmxDirectionPin), 0);
    uart_driver_delete(Port);
    renderFrame = nullptr;
    return false;
  }
  return true;
}
