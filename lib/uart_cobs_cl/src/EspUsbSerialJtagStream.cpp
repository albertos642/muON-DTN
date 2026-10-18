/**
 * @file EspUsbSerialJtagStream.cpp
 * @brief ESP-IDF Native USB-Serial-JTAG stream adapter implementation.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include "muon/uartcobs/EspUsbSerialJtagStream.h"

#if defined(ESP_PLATFORM)

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

static const char* TAG = "UsbSerialJtagStream";

namespace muon {
namespace uartcobs {

EspUsbSerialJtagStream::EspUsbSerialJtagStream()
    : _initialized(false), _peekByte(-1) {}

EspUsbSerialJtagStream::~EspUsbSerialJtagStream() {
    if (_initialized) {
        usb_serial_jtag_driver_uninstall();
    }
}

bool EspUsbSerialJtagStream::begin(size_t rxBufferSize, size_t txBufferSize) {
    usb_serial_jtag_driver_config_t cfg = {
        .tx_buffer_size = static_cast<uint32_t>(txBufferSize),
        .rx_buffer_size = static_cast<uint32_t>(rxBufferSize)
    };

    esp_err_t err = usb_serial_jtag_driver_install(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "usb_serial_jtag_driver_install failed: %d", err);
        return false;
    }

    _initialized = true;
    _peekByte = -1;
    ESP_LOGI(TAG, "USB-Serial-JTAG stream initialized (RX:%u, TX:%u)", 
             static_cast<unsigned>(rxBufferSize), static_cast<unsigned>(txBufferSize));
    return true;
}

size_t EspUsbSerialJtagStream::write(uint8_t b) {
    if (!_initialized) return 0;
    int written = usb_serial_jtag_write_bytes(&b, 1, pdMS_TO_TICKS(10));
    return (written == 1) ? 1 : 0;
}

size_t EspUsbSerialJtagStream::write(const uint8_t* buffer, size_t size) {
    if (!_initialized || buffer == nullptr || size == 0) return 0;
    int written = usb_serial_jtag_write_bytes(buffer, size, pdMS_TO_TICKS(100));
    return (written > 0) ? static_cast<size_t>(written) : 0;
}

void EspUsbSerialJtagStream::flush() {
    // USB-Serial-JTAG flushes automatically upon host token reception
}

size_t EspUsbSerialJtagStream::available() {
    if (!_initialized) return 0;
    if (_peekByte != -1) return 1;

    uint8_t b = 0;
    int r = usb_serial_jtag_read_bytes(&b, 1, 0);
    if (r == 1) {
        _peekByte = b;
        return 1;
    }
    return 0;
}

int EspUsbSerialJtagStream::read() {
    if (!_initialized) return -1;
    if (_peekByte != -1) {
        int b = _peekByte;
        _peekByte = -1;
        return b;
    }

    uint8_t b = 0;
    int r = usb_serial_jtag_read_bytes(&b, 1, 0);
    return (r == 1) ? static_cast<int>(b) : -1;
}

void EspUsbSerialJtagStream::flushRX() {
    if (!_initialized) return;
    _peekByte = -1;
    uint8_t drain[64];
    while (usb_serial_jtag_read_bytes(drain, sizeof(drain), 0) > 0) {}
}

bool EspUsbSerialJtagStream::isConnected() const {
    return _initialized && usb_serial_jtag_is_connected();
}

} // namespace uartcobs
} // namespace muon

#endif // ESP_PLATFORM
