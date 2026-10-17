/**
 * @file EspUartStream.h
 * @brief Native ESP-IDF UART adapter implementing GGG IInputStream and IOutputStream.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_ESP_UART_STREAM_H
#define MUON_ESP_UART_STREAM_H

#include <ggg/hal/IStream.h>

#if defined(ESP_PLATFORM) || defined(CONFIG_TOOLCHAIN_ESP_IDF)

#include <driver/uart.h>
#include <stdint.h>
#include <stddef.h>

namespace muon {
namespace uartcobs {

/**
 * @brief ESP-IDF Native UART Stream Adapter.
 * Encapsulates driver/uart.h to supply buffered I/O streams for UARTCL-COBS.
 */
class EspUartStream : public ggg::hal::IInputStream, public ggg::hal::IOutputStream {
private:
    uart_port_t _uartPort;
    bool _initialized;

public:
    explicit EspUartStream(uart_port_t port = UART_NUM_0);
    virtual ~EspUartStream() override;

    bool begin(int baudrate = 115200, int txPin = 43, int rxPin = 44, size_t rxBufferSize = 2048);

    // --- ggg::hal::IOutputStream Implementation ---
    size_t write(uint8_t b) override;
    size_t write(const uint8_t* buffer, size_t size) override;
    void flush() override;

    // --- ggg::hal::IInputStream Implementation ---
    size_t available() override;
    int read() override;
    void flushRX() override;
};

} // namespace uartcobs
} // namespace muon

#endif // ESP_PLATFORM || CONFIG_TOOLCHAIN_ESP_IDF

#endif // MUON_ESP_UART_STREAM_H
