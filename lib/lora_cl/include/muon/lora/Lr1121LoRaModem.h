/**
 * @file Lr1121LoRaModem.h
 * @brief ESP-IDF Native Driver for Semtech LR1121 Transceiver on ESP32-S3.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_LR1121_LORA_MODEM_H
#define MUON_LR1121_LORA_MODEM_H

#include "muon/lora/ILoRaModem.h"

#if defined(ESP_PLATFORM)

#include <driver/spi_master.h>
#include <driver/gpio.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace muon {
namespace lora {

/**
 * @brief Pin mapping for Semtech LR1121 on Waveshare ESP32-S3-LR1121-HF.
 */
struct Lr1121PinConfig {
    int csPin;     // NSS (Default GPIO 42)
    int sckPin;    // SCK (Default GPIO 40)
    int mosiPin;   // MOSI (Default GPIO 45)
    int misoPin;   // MISO (Default GPIO 46)
    int resetPin;  // NRESET (Default GPIO 39)
    int busyPin;   // BUSY (Default GPIO 41)
    int irqPin;    // DIO9 / IRQ (Default GPIO 38)
};

/**
 * @brief Native ESP-IDF driver for Semtech LR1121 LoRa transceiver.
 * Implements ILoRaModem without any Arduino or external framework dependencies.
 */
class Lr1121LoRaModem : public ILoRaModem {
private:
    enum class Action {
        IDLE,
        TX_IN_PROGRESS,
        RX_IN_PROGRESS
    };

    spi_host_device_t _spiHost;
    spi_device_handle_t _spiHandle;
    Lr1121PinConfig _pins;

    IModemCallback* _callback;
    volatile Action _currentAction;
    LoRaConfig _config;

    float _cachedRssi;
    float _cachedSnr;
    size_t _lastRxLength;
    uint8_t _lastRxOffset;
    bool _initialized;

    void waitOnBusy();
    bool sendCommand(const uint8_t* cmd, size_t cmdLen);
    bool readCommand(const uint8_t* cmd, size_t cmdLen, uint8_t* data, size_t dataLen);
    bool writeBuffer(uint8_t offset, const uint8_t* data, size_t length);
    bool readBuffer(uint8_t offset, uint8_t* data, size_t length);

    void resetHardware();
    void wakeup();
    void configureTcxo();
    void configureRfSwitch();
    void setStandby(uint8_t mode = 0x01); // 0x01 = XOSC 32MHz

public:
    Lr1121LoRaModem(spi_host_device_t spiHost, const Lr1121PinConfig& pins);
    virtual ~Lr1121LoRaModem() override;

    bool begin(const LoRaConfig& config, IModemCallback* callback) override;
    bool transmitAsync(const uint8_t* buffer, size_t length) override;
    size_t receive(uint8_t* buffer, size_t maxLength) override;
    void startReceive() override;
    void forceStandby() override;
    size_t getMTU() const override { return 255; }
    void handleInterrupt() override;
    uint32_t getTimeOnAirMs(size_t packetLength) const override;
    float getRSSI() const override { return _cachedRssi; }
    float getSNR() const override { return _cachedSnr; }
    bool reconfigure(float freqMHz, uint8_t sf, float bwKHz, uint8_t cr) override;
    bool isChannelClear() override;
    bool isRxInProgress() const { return _currentAction == Action::RX_IN_PROGRESS; }
    void logDiagnostics();
};

} // namespace lora
} // namespace muon

#endif // ESP_PLATFORM || CONFIG_TOOLCHAIN_ESP_IDF

#endif // MUON_LR1121_LORA_MODEM_H
