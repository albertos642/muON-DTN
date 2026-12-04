/**
 * @file ArduinoSerialStream.h
 * @brief Generic Arduino Stream (e.g. HardwareSerial Serial1 on SAMD21 MKR Zero)
 *        adapter implementing GGG IInputStream and IOutputStream.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_ARDUINO_SERIAL_STREAM_H
#define MUON_ARDUINO_SERIAL_STREAM_H

#include <ggg/hal/IStream.h>
#include <stdint.h>
#include <stddef.h>

#if defined(ARDUINO) && !defined(TARGET_NATIVE) && !defined(GGG_TARGET_NATIVE)
#include <Arduino.h>

namespace muon {
namespace uartcobs {

/**
 * @brief Non-owning Stream adapter wrapping HardwareSerial/Uart/Serial_ for UARTCL-COBS.
 */
template <typename SerialT = Stream>
class ArduinoSerialStream : public ggg::hal::IInputStream, public ggg::hal::IOutputStream {
private:
    SerialT* _serial;

public:
    explicit ArduinoSerialStream(SerialT* serialPort = nullptr) : _serial(serialPort) {}

    void attach(SerialT* serialPort) { _serial = serialPort; }

    size_t write(uint8_t b) override {
        return (_serial != nullptr) ? _serial->write(b) : 0;
    }

    size_t write(const uint8_t* buffer, size_t size) override {
        return (_serial != nullptr && buffer != nullptr) ? _serial->write(buffer, size) : 0;
    }

    void flush() override {
        if (_serial != nullptr) {
            _serial->flush();
        }
    }

    size_t available() override {
        if (_serial == nullptr) {
            return 0;
        }
        int avail = _serial->available();
        return (avail > 0) ? static_cast<size_t>(avail) : 0;
    }

    int read() override {
        return (_serial != nullptr) ? _serial->read() : -1;
    }

    void flushRX() override {
        if (_serial != nullptr) {
            while (_serial->available() > 0) {
                (void)_serial->read();
            }
        }
    }
};

} // namespace uartcobs
} // namespace muon

#endif // ARDUINO && !NATIVE

#endif // MUON_ARDUINO_SERIAL_STREAM_H
