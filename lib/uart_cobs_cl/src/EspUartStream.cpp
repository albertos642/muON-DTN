/**
 * @file EspUartStream.cpp
 * @brief ESP-IDF Native UART Stream Adapter Implementation.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include "muon/uartcobs/EspUartStream.h"

#if defined(ESP_PLATFORM) || defined(CONFIG_TOOLCHAIN_ESP_IDF)

#include <esp_log.h>

static const char* TAG = "EspUartStream";

namespace muon {
namespace uartcobs {

EspUartStream::EspUartStream(uart_port_t port)
    : _uartPort(port), _initialized(false) {}

EspUartStream::~EspUartStream() {
    if (_initialized) {
        uart_driver_delete(_uartPort);
    }
}

bool EspUartStream::begin(int baudrate, int txPin, int rxPin, size_t rxBufferSize) {
    uart_config_t uart_config = {};
    uart_config.baud_rate = baudrate;
    uart_config.data_bits = UART_DATA_8_BITS;
    uart_config.parity    = UART_PARITY_DISABLE;
    uart_config.stop_bits = UART_STOP_BITS_1;
    uart_config.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    uart_config.source_clk = UART_SCLK_DEFAULT;

    esp_err_t err = uart_param_config(_uartPort, &uart_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uart_param_config failed: %d", err);
        return false;
    }

    err = uart_set_pin(_uartPort, txPin, rxPin, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uart_set_pin failed: %d", err);
        return false;
    }

    err = uart_driver_install(_uartPort, rxBufferSize, rxBufferSize, 0, NULL, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uart_driver_install failed: %d", err);
        return false;
    }

    _initialized = true;
    ESP_LOGI(TAG, "UART %d initialized at %d baud (TX:%d, RX:%d)", _uartPort, baudrate, txPin, rxPin);
    return true;
}

size_t EspUartStream::write(uint8_t b) {
    if (!_initialized) return 0;
    int written = uart_write_bytes(_uartPort, &b, 1);
    return (written == 1) ? 1 : 0;
}

size_t EspUartStream::write(const uint8_t* buffer, size_t size) {
    if (!_initialized || buffer == nullptr || size == 0) return 0;
    int written = uart_write_bytes(_uartPort, buffer, size);
    return (written > 0) ? static_cast<size_t>(written) : 0;
}

void EspUartStream::flush() {
    if (!_initialized) return;
    uart_wait_tx_done(_uartPort, pdMS_TO_TICKS(100));
}

size_t EspUartStream::available() {
    if (!_initialized) return 0;
    size_t length = 0;
    esp_err_t err = uart_get_buffered_data_len(_uartPort, &length);
    return (err == ESP_OK) ? length : 0;
}

int EspUartStream::read() {
    if (!_initialized) return -1;
    uint8_t b = 0;
    int readLen = uart_read_bytes(_uartPort, &b, 1, 0);
    return (readLen > 0) ? static_cast<int>(b) : -1;
}

void EspUartStream::flushRX() {
    if (!_initialized) return;
    uart_flush_input(_uartPort);
}

} // namespace uartcobs
} // namespace muon

#endif // ESP_PLATFORM || CONFIG_TOOLCHAIN_ESP_IDF
