/**
 * @file Lr1121LoRaModem.cpp
 * @brief ESP-IDF Native Driver Implementation for Semtech LR1121 Transceiver on ESP32-S3.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include "muon/lora/Lr1121LoRaModem.h"

#if defined(ESP_PLATFORM) || defined(CONFIG_TOOLCHAIN_ESP_IDF)

#include <esp_rom_sys.h>
#include <esp_log.h>
#include <cmath>
#include <cstring>

static const char* TAG = "LR1121";

namespace muon {
namespace lora {

// Global pointer for ISR routing
static Lr1121LoRaModem* s_activeModemInstance = nullptr;

static void IRAM_ATTR lr1121_gpio_isr_handler(void* arg) {
    Lr1121LoRaModem* modem = static_cast<Lr1121LoRaModem*>(arg);
    if (modem) {
        modem->handleInterrupt();
    }
}

Lr1121LoRaModem::Lr1121LoRaModem(spi_host_device_t spiHost, const Lr1121PinConfig& pins)
    : _spiHost(spiHost),
      _spiHandle(nullptr),
      _pins(pins),
      _callback(nullptr),
      _currentAction(Action::IDLE),
      _cachedRssi(0.0f),
      _cachedSnr(0.0f),
      _lastRxLength(0),
      _lastRxOffset(0),
      _initialized(false) {
    s_activeModemInstance = this;
}

Lr1121LoRaModem::~Lr1121LoRaModem() {
    if (_initialized) {
        forceStandby();
        gpio_isr_handler_remove(static_cast<gpio_num_t>(_pins.irqPin));
        if (_spiHandle) {
            spi_bus_remove_device(_spiHandle);
        }
    }
    if (s_activeModemInstance == this) {
        s_activeModemInstance = nullptr;
    }
}

void Lr1121LoRaModem::waitOnBusy() {
    int timeoutUs = 50000; // 50 ms max wait for busy deassertion
    while (gpio_get_level(static_cast<gpio_num_t>(_pins.busyPin)) == 1 && timeoutUs > 0) {
        esp_rom_delay_us(10);
        timeoutUs -= 10;
    }
}

bool Lr1121LoRaModem::sendCommand(const uint8_t* cmd, size_t cmdLen) {
    waitOnBusy();
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 0);
    spi_transaction_t t = {};
    t.length = cmdLen * 8;
    t.tx_buffer = cmd;
    esp_err_t err = spi_device_transmit(_spiHandle, &t);
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 1);
    waitOnBusy();
    return (err == ESP_OK);
}

bool Lr1121LoRaModem::readCommand(const uint8_t* cmd, size_t cmdLen, uint8_t* data, size_t dataLen) {
    waitOnBusy();
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 0);
    spi_transaction_t t1 = {};
    t1.length = cmdLen * 8;
    t1.tx_buffer = cmd;
    spi_device_transmit(_spiHandle, &t1);
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 1);

    waitOnBusy();

    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 0);
    // Send 1 dummy NOP byte then read response
    uint8_t nop = 0x00;
    spi_transaction_t tNop = {};
    tNop.length = 8;
    tNop.tx_buffer = &nop;
    spi_device_transmit(_spiHandle, &tNop);

    spi_transaction_t tData = {};
    tData.length = dataLen * 8;
    tData.rx_buffer = data;
    esp_err_t err = spi_device_transmit(_spiHandle, &tData);
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 1);
    waitOnBusy();
    return (err == ESP_OK);
}

bool Lr1121LoRaModem::writeBuffer(uint8_t offset, const uint8_t* data, size_t length) {
    waitOnBusy();
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 0);
    uint8_t header[3] = {0x01, 0x8C, offset};
    spi_transaction_t tHdr = {};
    tHdr.length = 24;
    tHdr.tx_buffer = header;
    spi_device_transmit(_spiHandle, &tHdr);

    if (length > 0 && data != nullptr) {
        spi_transaction_t tPayload = {};
        tPayload.length = length * 8;
        tPayload.tx_buffer = data;
        spi_device_transmit(_spiHandle, &tPayload);
    }
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 1);
    waitOnBusy();
    return true;
}

bool Lr1121LoRaModem::readBuffer(uint8_t offset, uint8_t* data, size_t length) {
    waitOnBusy();
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 0);
    uint8_t header[3] = {0x01, 0x8D, offset};
    spi_transaction_t tHdr = {};
    tHdr.length = 24;
    tHdr.tx_buffer = header;
    spi_device_transmit(_spiHandle, &tHdr);
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 1);

    waitOnBusy();

    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 0);
    uint8_t nop = 0x00;
    spi_transaction_t tNop = {};
    tNop.length = 8;
    tNop.tx_buffer = &nop;
    spi_device_transmit(_spiHandle, &tNop);

    spi_transaction_t tPayload = {};
    tPayload.length = length * 8;
    tPayload.rx_buffer = data;
    esp_err_t err = spi_device_transmit(_spiHandle, &tPayload);
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 1);
    waitOnBusy();
    return (err == ESP_OK);
}

void Lr1121LoRaModem::resetHardware() {
    gpio_set_level(static_cast<gpio_num_t>(_pins.resetPin), 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(static_cast<gpio_num_t>(_pins.resetPin), 1);
    vTaskDelay(pdMS_TO_TICKS(20));
    waitOnBusy();
}

void Lr1121LoRaModem::configureTcxo() {
    // Opcode 0x0117: SetTcxoMode(3.0V = 0x06, timeout ~5ms = 164 ticks = 0x00, 0x00, 0xA4)
    uint8_t cmd[5] = {0x01, 0x17, 0x06, 0x00, 0x00, 0xA4};
    sendCommand(cmd, 6);
}

void Lr1121LoRaModem::configureRfSwitch() {
    // Opcode 0x020D: SetDioRfSwitchConfig
    // Configure DIO5 / DIO6 for RTC6603SP RF switch on Waveshare ESP32-S3-LR1121-HF:
    // Standby: DIO5=0, DIO6=0
    // RX Sub-GHz: DIO5=0, DIO6=1
    // TX Sub-GHz: DIO5=0, DIO6=1
    uint8_t cmd[8] = {
        0x02, 0x0D,
        0x01,       // Enable RF switch on DIO
        0x00,       // Standby config (all off)
        0x02,       // RX config (DIO6 HIGH = Sub-GHz)
        0x02,       // TX config (DIO6 HIGH = Sub-GHz)
        0x00, 0x00  // Reserved
    };
    sendCommand(cmd, 8);
}

void Lr1121LoRaModem::setStandby(uint8_t mode) {
    // Opcode 0x0101: SetStandby(mode: 0x00 = RC, 0x01 = XOSC 32MHz)
    uint8_t cmd[3] = {0x01, 0x01, mode};
    sendCommand(cmd, 3);
}

void Lr1121LoRaModem::forceStandby() {
    setStandby(0x01);
    _currentAction = Action::IDLE;
}

bool Lr1121LoRaModem::begin(const LoRaConfig& config, IModemCallback* callback) {
    _config = config;
    _callback = callback;

    // 1. Configure GPIOs
    gpio_config_t io_conf = {};
    io_conf.intr_type = GPIO_INTR_DISABLE;
    io_conf.mode = GPIO_MODE_OUTPUT;
    io_conf.pin_bit_mask = (1ULL << _pins.csPin) | (1ULL << _pins.resetPin);
    gpio_config(&io_conf);
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 1);
    gpio_set_level(static_cast<gpio_num_t>(_pins.resetPin), 1);

    io_conf.mode = GPIO_MODE_INPUT;
    io_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
    io_conf.pull_up_en = GPIO_PULLUP_DISABLE;
    io_conf.pin_bit_mask = (1ULL << _pins.busyPin);
    gpio_config(&io_conf);

    // 2. Configure SPI Bus
    spi_bus_config_t buscfg = {};
    buscfg.mosi_io_num = _pins.mosiPin;
    buscfg.miso_io_num = _pins.misoPin;
    buscfg.sclk_io_num = _pins.sckPin;
    buscfg.quadwp_io_num = -1;
    buscfg.quadhd_io_num = -1;
    buscfg.max_transfer_sz = 264;

    esp_err_t err = spi_bus_initialize(_spiHost, &buscfg, SPI_DMA_CH_AUTO);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "spi_bus_initialize failed: %d", err);
        return false;
    }

    spi_device_interface_config_t devcfg = {};
    devcfg.clock_speed_hz = 8 * 1000 * 1000; // 8 MHz SPI clock
    devcfg.mode = 0; // SPI Mode 0
    devcfg.spics_io_num = -1; // Manual CS control
    devcfg.queue_size = 4;
    err = spi_bus_add_device(_spiHost, &devcfg, &_spiHandle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "spi_bus_add_device failed: %d", err);
        return false;
    }

    // 3. Hardware Reset Sequence
    resetHardware();

    // 4. Power up 32MHz TCXO oscillator
    configureTcxo();
    setStandby(0x01); // Switch to XOSC 32MHz
    configureRfSwitch();

    // 5. Set Packet Type to LoRa (0x01)
    uint8_t setPktType[3] = {0x02, 0x01, 0x01};
    sendCommand(setPktType, 3);

    // 6. Set RF Frequency
    uint32_t freqHz = static_cast<uint32_t>(_config.frequencyMHz * 1000000.0f);
    uint8_t setFreq[6] = {
        0x02, 0x02,
        static_cast<uint8_t>((freqHz >> 24) & 0xFF),
        static_cast<uint8_t>((freqHz >> 16) & 0xFF),
        static_cast<uint8_t>((freqHz >> 8) & 0xFF),
        static_cast<uint8_t>(freqHz & 0xFF)
    };
    sendCommand(setFreq, 6);

    // 7. Configure PA and Output Power
    // Sub-GHz HF: PA Selection (0x01 = HP PA), Duty cycle 0x04, hpMax 0x07
    uint8_t setPa[6] = {0x02, 0x06, 0x01, 0x00, 0x04, 0x07};
    sendCommand(setPa, 6);

    uint8_t setTxParams[4] = {
        0x02, 0x07,
        static_cast<uint8_t>(_config.txPowerDbm),
        0x04 // Ramp time 48 µs
    };
    sendCommand(setTxParams, 4);

    // 8. Configure LoRa Modulation Parameters (SF, BW, CR, LDRO)
    uint8_t bwParam = 0x05; // Default 250 kHz
    if (_config.bandwidthKHz <= 125.0f) bwParam = 0x04;
    else if (_config.bandwidthKHz <= 250.0f) bwParam = 0x05;
    else bwParam = 0x06; // 500 kHz

    uint8_t crParam = (_config.codingRate >= 5) ? (_config.codingRate - 4) : 0x01; // 4/5=1, 4/6=2, 4/7=3, 4/8=4
    uint8_t ldroParam = (_config.spreadingFactor >= 11) ? 0x01 : 0x00;

    uint8_t setModParams[6] = {
        0x02, 0x04,
        _config.spreadingFactor,
        bwParam,
        crParam,
        ldroParam
    };
    sendCommand(setModParams, 6);

    // 9. Configure IRQ on DIO9 (GPIO 38)
    // IRQ Mask: Bit 0 = TxDone, Bit 1 = RxDone, Bit 2 = Timeout, Bit 3 = CrcErr
    uint8_t setIrq[10] = {
        0x02, 0x08,
        0x00, 0x00, 0x00, 0x0F, // Enable IRQ bits 0..3
        0x00, 0x00, 0x00, 0x0F  // Route to DIO9
    };
    sendCommand(setIrq, 10);

    // Configure GPIO 38 as input with rising edge interrupt
    gpio_config_t irq_conf = {};
    irq_conf.intr_type = GPIO_INTR_POSEDGE;
    irq_conf.mode = GPIO_MODE_INPUT;
    irq_conf.pin_bit_mask = (1ULL << _pins.irqPin);
    irq_conf.pull_down_en = GPIO_PULLDOWN_ENABLE;
    gpio_config(&irq_conf);

    gpio_install_isr_service(0);
    gpio_isr_handler_add(static_cast<gpio_num_t>(_pins.irqPin), lr1121_gpio_isr_handler, this);

    _initialized = true;
    ESP_LOGI(TAG, "Semtech LR1121 initialized at %.2f MHz (SF%d, BW%.0f kHz)",
             _config.frequencyMHz, _config.spreadingFactor, _config.bandwidthKHz);
    return true;
}

bool Lr1121LoRaModem::transmitAsync(const uint8_t* buffer, size_t length) {
    if (!_initialized || length == 0 || length > 255) {
        return false;
    }
    forceStandby();

    // 1. Write packet bytes into LR1121 TX buffer at offset 0
    writeBuffer(0x00, buffer, length);

    // 2. Set Packet Params: Preamble 8, Explicit Header (0x00), Length, CRC On (0x01), Standard IQ (0x00)
    uint8_t setPktParams[8] = {
        0x02, 0x05,
        0x00, 0x08, // Preamble length = 8
        0x00,       // Explicit header
        static_cast<uint8_t>(length),
        0x01,       // CRC enabled
        0x00        // Invert IQ disabled
    };
    sendCommand(setPktParams, 8);

    // 3. Clear IRQs
    uint8_t clrIrq[6] = {0x02, 0x0A, 0xFF, 0xFF, 0xFF, 0xFF};
    sendCommand(clrIrq, 6);

    // 4. Trigger TX with timeout 0 (infinite until TxDone)
    _currentAction = Action::TX_IN_PROGRESS;
    uint8_t setTx[5] = {0x02, 0x0B, 0x00, 0x00, 0x00};
    sendCommand(setTx, 5);
    return true;
}

void Lr1121LoRaModem::startReceive() {
    if (!_initialized) return;
    forceStandby();

    // 1. Set Packet Params: Max payload 255, Explicit Header
    uint8_t setPktParams[8] = {
        0x02, 0x05,
        0x00, 0x08, // Preamble 8
        0x00,       // Explicit header
        0xFF,       // Max length 255
        0x01,       // CRC enabled
        0x00        // Standard IQ
    };
    sendCommand(setPktParams, 8);

    // 2. Clear IRQs
    uint8_t clrIrq[6] = {0x02, 0x0A, 0xFF, 0xFF, 0xFF, 0xFF};
    sendCommand(clrIrq, 6);

    // 3. Trigger continuous RX (timeout = 0xFFFFFF)
    _currentAction = Action::RX_IN_PROGRESS;
    uint8_t setRx[5] = {0x02, 0x0C, 0xFF, 0xFF, 0xFF};
    sendCommand(setRx, 5);
}

size_t Lr1121LoRaModem::receive(uint8_t* buffer, size_t maxLength) {
    if (!_initialized || buffer == nullptr || _lastRxLength == 0) {
        return 0;
    }
    size_t copyLen = (_lastRxLength <= maxLength) ? _lastRxLength : maxLength;
    readBuffer(_lastRxOffset, buffer, copyLen);
    _lastRxLength = 0;
    return copyLen;
}

void Lr1121LoRaModem::handleInterrupt() {
    if (!_initialized) return;

    // Query IRQ Status: Opcode 0x0209 (returns 4 bytes status)
    uint8_t getIrq[2] = {0x02, 0x09};
    uint8_t irqStatus[4] = {0};
    readCommand(getIrq, 2, irqStatus, 4);

    uint32_t irq = (static_cast<uint32_t>(irqStatus[0]) << 24) |
                   (static_cast<uint32_t>(irqStatus[1]) << 16) |
                   (static_cast<uint32_t>(irqStatus[2]) << 8)  |
                   static_cast<uint32_t>(irqStatus[3]);

    // Clear triggered IRQs
    uint8_t clrIrq[6] = {0x02, 0x0A, irqStatus[0], irqStatus[1], irqStatus[2], irqStatus[3]};
    sendCommand(clrIrq, 6);

    // Check TX Done (Bit 0)
    if (irq & 0x00000001) {
        _currentAction = Action::IDLE;
        if (_callback) {
            _callback->onTxDone();
        }
    }

    // Check RX Done (Bit 1)
    if (irq & 0x00000002) {
        _currentAction = Action::IDLE;

        // Query RX Buffer Status: Opcode 0x0203 (returns len, offset)
        uint8_t getRxStatus[2] = {0x02, 0x03};
        uint8_t rxBufStatus[2] = {0};
        readCommand(getRxStatus, 2, rxBufStatus, 2);
        _lastRxLength = rxBufStatus[0];
        _lastRxOffset = rxBufStatus[1];

        // Query Packet Status (RSSI and SNR): Opcode 0x020F (returns rssi, snr, signalRssi)
        uint8_t getPktStatus[2] = {0x02, 0x0F};
        uint8_t pktStatus[3] = {0};
        readCommand(getPktStatus, 2, pktStatus, 3);
        _cachedRssi = -static_cast<float>(pktStatus[0]) / 2.0f;
        _cachedSnr  = static_cast<float>(static_cast<int8_t>(pktStatus[1])) / 4.0f;

        if (_callback) {
            _callback->onRxDone(_lastRxLength);
        }
    }
}

uint32_t Lr1121LoRaModem::getTimeOnAirMs(size_t packetLength) const {
    float sf = static_cast<float>(_config.spreadingFactor);
    float bw = _config.bandwidthKHz * 1000.0f;
    float cr = static_cast<float>(_config.codingRate);

    float tSymbol = (1.0f / bw) * std::pow(2.0f, sf);
    float tPreamble = (8.0f + 4.25f) * tSymbol;

    float de = (sf >= 11.0f) ? 1.0f : 0.0f; // Low Data Rate Optimization
    float num = 8.0f * static_cast<float>(packetLength) - 4.0f * sf + 28.0f + 16.0f;
    float den = 4.0f * (sf - 2.0f * de);
    float payloadSyms = 8.0f + std::max(std::ceil(num / den) * cr, 0.0f);

    float totalToaSec = tPreamble + (payloadSyms * tSymbol);
    return static_cast<uint32_t>(std::ceil(totalToaSec * 1000.0f));
}

} // namespace lora
} // namespace muon

#endif // ESP_PLATFORM || CONFIG_TOOLCHAIN_ESP_IDF
