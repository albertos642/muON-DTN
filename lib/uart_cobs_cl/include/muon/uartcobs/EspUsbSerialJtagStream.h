/**
 * @file EspUsbSerialJtagStream.h
 * @brief ESP-IDF Native USB-Serial-JTAG stream adapter for GGG/muON.
 *
 * Provides a zero-malloc IInputStream / IOutputStream implementation over the
 * internal ESP32-S3 USB-Serial-JTAG peripheral (USB-C connector / /dev/ttyACM0).
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_ESP_USB_SERIAL_JTAG_STREAM_H
#define MUON_ESP_USB_SERIAL_JTAG_STREAM_H

#include <ggg/hal/IStream.h>

#if defined(ESP_PLATFORM)

#include <driver/usb_serial_jtag.h>
#include <stdint.h>
#include <stddef.h>

namespace muon {
namespace uartcobs {

/**
 * @brief Native ESP-IDF stream adapter for USB-Serial-JTAG.
 * Enables single-cable DTN testbed connection directly over the onboard USB-C port.
 */
class EspUsbSerialJtagStream : public ggg::hal::IInputStream, public ggg::hal::IOutputStream {
private:
    bool _initialized;
    int  _peekByte;

public:
    EspUsbSerialJtagStream();
    virtual ~EspUsbSerialJtagStream() override;

    bool begin(size_t rxBufferSize = 2048, size_t txBufferSize = 2048);

    // --- ggg::hal::IOutputStream Implementation ---
    size_t write(uint8_t b) override;
    size_t write(const uint8_t* buffer, size_t size) override;
    void flush() override;

    // --- ggg::hal::IInputStream Implementation ---
    size_t available() override;
    int read() override;
    void flushRX() override;

    bool isConnected() const;
};

} // namespace uartcobs
} // namespace muon

#endif // ESP_PLATFORM

#endif // MUON_ESP_USB_SERIAL_JTAG_STREAM_H
