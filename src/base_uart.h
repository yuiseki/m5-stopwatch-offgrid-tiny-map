// The Base's one-wire UART on G0 (device only). See base_link.h for the protocol.
#pragma once

#include <driver/gpio.h>
#include <driver/uart.h>
#include <esp_rom_gpio.h>
#include <soc/gpio_sig_map.h>

#include "base_link.h"

struct BaseUart : base::Port {
  static const uart_port_t U = UART_NUM_1;
  static const gpio_num_t PIN = GPIO_NUM_0;      // G0 is also the BOOT pin: never drive it high
  int echoed = 0;                                // bytes heard since the last discard, for `base`
  bool begin() {
    uart_config_t c = {};
    c.baud_rate = 115200; c.data_bits = UART_DATA_8_BITS; c.parity = UART_PARITY_DISABLE;
    c.stop_bits = UART_STOP_BITS_1; c.flow_ctrl = UART_HW_FLOWCTRL_DISABLE; c.source_clk = UART_SCLK_DEFAULT;
    if (uart_driver_install(U, 256, 0, 0, nullptr, 0) != ESP_OK || uart_param_config(U, &c) != ESP_OK) return false;
    // Both directions on one open-drain pin. Set the pin up first: it would undo the routing
    gpio_set_pull_mode(PIN, GPIO_PULLUP_ONLY);
    gpio_set_direction(PIN, GPIO_MODE_INPUT_OUTPUT_OD);
    esp_rom_gpio_connect_out_signal(PIN, U1TXD_OUT_IDX, false, false);
    esp_rom_gpio_connect_in_signal(PIN, U1RXD_IN_IDX, false);
    return true;
  }
  void write(const uint8_t *p, size_t n) override { uart_write_bytes(U, p, n); uart_wait_tx_done(U, pdMS_TO_TICKS(20)); }
  int read(uint32_t ms) override {
    uint8_t b;
    if (uart_read_bytes(U, &b, 1, pdMS_TO_TICKS(ms) + 1) != 1) return -1;
    echoed++;
    return b;
  }
  void discardInput() override { uart_flush_input(U); }
};
