/**
 * @file Lr1121LoRaModem.cpp
 * @brief ESP-IDF Native Driver Implementation for Semtech LR1121 Transceiver on ESP32-S3.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include "muon/lora/Lr1121LoRaModem.h"

#if defined(ESP_PLATFORM)

#include <esp_rom_sys.h>
#include <esp_log.h>
#include <cmath>
#include <cstring>
#include <algorithm>

static const char* TAG = "LR1121";

namespace muon {
namespace lora {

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
}

Lr1121LoRaModem::~Lr1121LoRaModem() {
    if (_initialized) {
        forceStandby();
        if (_spiHandle) {
            spi_bus_remove_device(_spiHandle);
        }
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
    uint8_t rxBuf[16] = {0};
    spi_transaction_t t = {};
    t.length = cmdLen * 8;
    t.tx_buffer = cmd;
    t.rx_buffer = rxBuf;
    esp_err_t err = spi_device_transmit(_spiHandle, &t);
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 1);
    waitOnBusy();
    if (err == ESP_OK && cmdLen >= 2) {
        uint8_t cmdStat = (rxBuf[0] & 0x0E) >> 1; // 0=FAIL, 1=PERR, 2=OK, 3=DAT
        if (cmdStat == 0 || cmdStat == 1) {
            ESP_LOGE(TAG, "Command 0x%02X%02X failed! Stat1=0x%02X (Status: %s)",
                     cmd[0], cmd[1], rxBuf[0], cmdStat == 0 ? "CMD_FAIL" : "CMD_PERR");
        }
    }
    return (err == ESP_OK);
}

bool Lr1121LoRaModem::readCommand(const uint8_t* cmd, size_t cmdLen, uint8_t* data, size_t dataLen) {
    waitOnBusy();
    // 1. Send command
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 0);
    spi_transaction_t t1 = {};
    t1.length = cmdLen * 8;
    t1.tx_buffer = cmd;
    spi_device_transmit(_spiHandle, &t1);
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 1);

    waitOnBusy();

    // 2. Read response: 1 dummy byte followed by dataLen bytes with MOSI = 0x00 (NOP)
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 0);
    size_t totalRx = 1 + dataLen;
    uint8_t txZero[16] = {0};
    uint8_t rxRaw[16] = {0};
    spi_transaction_t t2 = {};
    t2.length = totalRx * 8;
    t2.tx_buffer = txZero;
    t2.rx_buffer = rxRaw;
    esp_err_t err = spi_device_transmit(_spiHandle, &t2);
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 1);
    waitOnBusy();

    if (err == ESP_OK && data != nullptr) {
        memcpy(data, rxRaw + 1, dataLen);
        return true;
    }
    return false;
}

bool Lr1121LoRaModem::writeBuffer(uint8_t offset, const uint8_t* data, size_t length) {
    (void)offset; // In LR11xx, WriteBuffer8 (0x0109) writes into the transmit buffer
    waitOnBusy();
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 0);
    uint8_t header[2] = {0x01, 0x09};
    spi_transaction_t tHdr = {};
    tHdr.length = 16;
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
    if (data == nullptr || length == 0) return false;
    waitOnBusy();
    // Opcode 0x010A: ReadBuffer8 (offset, length)
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 0);
    uint8_t header[4] = {0x01, 0x0A, offset, static_cast<uint8_t>(length)};
    spi_transaction_t tHdr = {};
    tHdr.length = 32;
    tHdr.tx_buffer = header;
    spi_device_transmit(_spiHandle, &tHdr);
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 1);

    waitOnBusy();

    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 0);
    uint8_t txZero[260] = {0};
    uint8_t rxRaw[260] = {0};
    size_t totalRx = 1 + length;
    if (totalRx > sizeof(rxRaw)) totalRx = sizeof(rxRaw);

    spi_transaction_t tData = {};
    tData.length = totalRx * 8;
    tData.tx_buffer = txZero;
    tData.rx_buffer = rxRaw;
    esp_err_t err = spi_device_transmit(_spiHandle, &tData);
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 1);
    waitOnBusy();

    if (err == ESP_OK) {
        memcpy(data, rxRaw + 1, length);
        ESP_LOGI(TAG, "readBuffer: offset=%u, len=%u, bytes=[0x%02X, 0x%02X, 0x%02X, 0x%02X]",
                 offset, static_cast<unsigned>(length), data[0], length > 1 ? data[1] : 0, length > 2 ? data[2] : 0, length > 3 ? data[3] : 0);
        return true;
    }
    return false;
}

void Lr1121LoRaModem::resetHardware() {
    gpio_set_level(static_cast<gpio_num_t>(_pins.resetPin), 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(static_cast<gpio_num_t>(_pins.resetPin), 1);
    vTaskDelay(pdMS_TO_TICKS(20));
    waitOnBusy();
}

void Lr1121LoRaModem::wakeup() {
    // Pulse NSS low to wake up LR1121 from sleep mode
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 1);
    vTaskDelay(pdMS_TO_TICKS(10));
    waitOnBusy();
}

void Lr1121LoRaModem::configureTcxo() {
    // Opcode 0x0117: SetTcxoMode(3.0V = 0x06, timeout ~9.15ms = 300 ticks = 0x00, 0x01, 0x2C)
    // Waveshare ESP32-S3-LR1121-HF schematic uses 3.0V reference for Y2 TCXO on VTCXO (pin 3)
    uint8_t cmd[6] = {0x01, 0x17, 0x06, 0x00, 0x01, 0x2C};
    sendCommand(cmd, 6);
}

void Lr1121LoRaModem::configureRfSwitch() {
    // Opcode 0x0112: SetDioAsRfSwitch
    // Official Semtech/Waveshare driver for LR1121-HF (lr1121_common.c):
    //   enable  = LR11XX_SYSTEM_RFSW0_HIGH | LR11XX_SYSTEM_RFSW1_HIGH (0x03)
    //   standby = 0x00
    //   rx      = LR11XX_SYSTEM_RFSW0_HIGH (0x01) -> DIO5 HIGH, DIO6 LOW (RX Path: LNA)
    //   tx      = LR11XX_SYSTEM_RFSW1_HIGH (0x02) -> DIO5 LOW, DIO6 HIGH (TX Path: HP PA)
    //   tx_hp   = LR11XX_SYSTEM_RFSW1_HIGH (0x02) -> DIO5 LOW, DIO6 HIGH (TX Path: HP PA)
    //   tx_hf   = LR11XX_SYSTEM_RFSW1_HIGH (0x02) -> DIO5 LOW, DIO6 HIGH (TX Path: HP PA)
    //   gnss    = 0x00
    //   wifi    = 0x00
    uint8_t cmd[10] = {
        0x01, 0x12,
        0x03,       // Enable RF switch control on DIO5 (bit 0) and DIO6 (bit 1)
        0x00,       // Standby: all off (0x00)
        0x01,       // RX: DIO5 HIGH, DIO6 LOW (RFC to RF1 RX path)
        0x02,       // TX: DIO5 LOW, DIO6 HIGH (RFC to RF2 TX path)
        0x02,       // TX HP: DIO5 LOW, DIO6 HIGH (RFC to RF2 TX path)
        0x02,       // TX HF: DIO5 LOW, DIO6 HIGH (RFC to RF2 TX path)
        0x00,       // GNSS: off
        0x00        // WiFi: off
    };
    sendCommand(cmd, 10);
}

void Lr1121LoRaModem::setStandby(uint8_t mode) {
    // Opcode 0x011C: SetStandby (0x00 = RC, 0x01 = XOSC 32MHz)
    uint8_t cmd[3] = {0x01, 0x1C, mode};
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

    // 3. Hardware Reset Sequence & Wakeup
    resetHardware();
    wakeup();

    // 4. Standby RC is active by default after wakeup

    // Read and verify chip version (Opcode 0x0101)
    uint8_t getVer[2] = {0x01, 0x01};
    uint8_t verData[4] = {0};
    readCommand(getVer, 2, verData, 4);
    ESP_LOGI(TAG, "Semtech LR1121 Silicon HW:0x%02X, Type:0x%02X, FW:0x%02X.%02X",
             verData[0], verData[1], verData[2], verData[3]);

    // 5. Configure internal regulator mode to DCDC (Opcode 0x0110, param 0x01 = DCDC)
    uint8_t setRegMode[3] = {0x01, 0x10, 0x01};
    sendCommand(setRegMode, 3);

    // 6. Power up 32MHz TCXO oscillator (3.0V supply on DIO3, 300 ticks timeout)
    configureTcxo();

    // 7. Configure LF clock to XTAL 32.768kHz (Opcode 0x0116: param 0x05 = XTAL | wait_for_32k)
    uint8_t cfgLfclk[3] = {0x01, 0x16, 0x05};
    sendCommand(cfgLfclk, 3);

    // 8. Switch to Standby XOSC 32MHz (Opcode 0x011C, param 0x01)
    setStandby(0x01);
    vTaskDelay(pdMS_TO_TICKS(15));
    waitOnBusy();

    // 9. Configure RF Switch for RTC6603SP
    configureRfSwitch();

    // 10. Clear any startup/transient errors before calibration
    uint8_t clrErr[2] = {0x01, 0x0E};
    sendCommand(clrErr, 2);

    // 11. Calibrate all blocks (Opcode 0x010F, param 0x3F)
    uint8_t calib[3] = {0x01, 0x0F, 0x3F};
    sendCommand(calib, 3);
    vTaskDelay(pdMS_TO_TICKS(15));
    waitOnBusy();

    // 11b. Calibrate Image for 868MHz band (863 - 870 MHz => 0xD7, 0xDB)
    uint8_t calibImg[4] = {0x01, 0x11, 0xD7, 0xDB};
    sendCommand(calibImg, 4);
    waitOnBusy();

    // Check system calibration errors (Opcode 0x010D)
    uint8_t getErr[2] = {0x01, 0x0D};
    uint8_t errData[2] = {0};
    readCommand(getErr, 2, errData, 2);
    if (errData[0] != 0 || errData[1] != 0) {
        ESP_LOGW(TAG, "LR1121 System Errors after calibration: 0x%02X%02X", errData[0], errData[1]);
        sendCommand(clrErr, 2);
    } else {
        ESP_LOGI(TAG, "LR1121 PLL, TCXO, and Image calibration verified successfully (No Errors).");
    }

    // 12. Set Fallback Mode to Standby RC (Opcode 0x0213, param 0x01 = LR11XX_RADIO_FALLBACK_STDBY_RC)
    uint8_t fallback[3] = {0x02, 0x13, 0x01};
    sendCommand(fallback, 3);

    // 13. Set Packet Type to LoRa (Opcode 0x020E, param 0x02 = LR11XX_RADIO_PKT_TYPE_LORA)
    uint8_t setPktType[3] = {0x02, 0x0E, 0x02};
    sendCommand(setPktType, 3);

    // 14. Set RF Frequency (Opcode 0x020B)
    uint32_t freqHz = static_cast<uint32_t>(_config.frequencyMHz * 1000000.0f);
    uint8_t setFreq[6] = {
        0x02, 0x0B,
        static_cast<uint8_t>((freqHz >> 24) & 0xFF),
        static_cast<uint8_t>((freqHz >> 16) & 0xFF),
        static_cast<uint8_t>((freqHz >> 8) & 0xFF),
        static_cast<uint8_t>(freqHz & 0xFF)
    };
    sendCommand(setFreq, 6);

    // 14b. Set RSSI Calibration for 868MHz band (600MHz - 2GHz) (Opcode 0x0229)
    // Matches smtc_shield_lr11xx_common_rssi_calibration_table_from_600mhz_to_2ghz in official driver
    uint8_t setRssiCal[13] = {
        0x02, 0x29,
        0x22, // g5=2, g4=2
        0x32, // g7=3, g6=2
        0x43, // g9=4, g8=3
        0x45, // g11=4, g10=5
        0x64, // g13=6, g12=4
        0x55, // g13hp2=5, g13hp1=5
        0x66, // g13hp4=6, g13hp3=6
        0x76, // g13hp6=7, g13hp5=6
        0x06, // g13hp7=6
        0x00, 0x00 // gain_offset = 0
    };
    sendCommand(setRssiCal, 13);

    // 15. Configure PA (Opcode 0x0215) and Output Power (Opcode 0x0211)
    // Sub-GHz HF: PA Selection (0x01 = HP PA), regPaSupply 0x01 (VBAT), Duty cycle 0x04, hpMax 0x07
    uint8_t setPa[6] = {0x02, 0x15, 0x01, 0x01, 0x04, 0x07};
    sendCommand(setPa, 6);

    uint8_t setTxParams[4] = {
        0x02, 0x11,
        static_cast<uint8_t>(_config.txPowerDbm),
        0x04 // Ramp time 48 µs
    };
    sendCommand(setTxParams, 4);

    // 16. Configure LoRa Modulation Parameters (Opcode 0x020F: SF, BW, CR, LDRO)
    uint8_t bwParam = 0x05; // Default 250 kHz
    if (_config.bandwidthKHz <= 62.5f) bwParam = 0x03;
    else if (_config.bandwidthKHz <= 125.0f) bwParam = 0x04;
    else if (_config.bandwidthKHz <= 250.0f) bwParam = 0x05;
    else bwParam = 0x06; // 500 kHz

    uint8_t crParam = (_config.codingRate >= 5) ? (_config.codingRate - 4) : 0x01; // 4/5=1, 4/6=2, 4/7=3, 4/8=4
    uint8_t ldroParam = (_config.spreadingFactor >= 11) ? 0x01 : 0x00;

    uint8_t setModParams[6] = {
        0x02, 0x0F,
        _config.spreadingFactor,
        bwParam,
        crParam,
        ldroParam
    };
    sendCommand(setModParams, 6);

    // 17. Configure Default LoRa Packet Parameters (Opcode 0x0210)
    // Preamble 8, Explicit Header (0x00), Max Length 255, CRC Off (0x00, explicit header indicates CRC), Standard IQ (0x00)
    uint8_t setPktParamsInit[8] = {
        0x02, 0x10,
        0x00, static_cast<uint8_t>(_config.preambleLength > 0 ? _config.preambleLength : 8),
        0x00, // Explicit header
        0xFF, // Max payload 255
        0x00, // CRC off (explicit header carried)
        0x00  // Standard IQ
    };
    sendCommand(setPktParamsInit, 8);

    // 18. Set LoRa Sync Word
    // Essential for LR1121: Opcode 0x022B (SetLoRaSyncWord) with 0x12 (Private) or 0x34 (Public)
    uint8_t syncVal = static_cast<uint8_t>(_config.syncWord > 0 ? _config.syncWord : 0x12);
    uint8_t setSyncWordVal[3] = {0x02, 0x2B, syncVal};
    sendCommand(setSyncWordVal, 3);

    // Also send legacy Opcode 0x0208 (SetLoRaPublicNetwork) for compatibility
    uint8_t netType = (_config.syncWord == 0x34) ? 0x01 : 0x00;
    uint8_t setSyncWordNet[3] = {0x02, 0x08, netType};
    sendCommand(setSyncWordNet, 3);

    // Enable Rx Boosted mode for high sensitivity (Opcode 0x0227)
    uint8_t setRxBoosted[3] = {0x02, 0x27, 0x01};
    sendCommand(setRxBoosted, 3);

    // 19. Configure IRQ on DIO9 (GPIO 38) (Opcode 0x0113)
    // IRQ Mask: Bit 2 = TxDone (0x04), Bit 3 = RxDone (0x08),
    //           Bit 6 = HeaderErr (0x40), Bit 7 = CrcErr (0x80), Bit 10 = Timeout (0x400)
    // Total mask for DIO9 (irq1): 0x000004CC
    uint8_t setIrq[10] = {
        0x01, 0x13,
        0x00, 0x00, 0x04, 0xCC, // Route reception & completion flags to DIO9 (irq1)
        0x00, 0x00, 0x00, 0x00  // No irq2
    };
    sendCommand(setIrq, 10);

    // Clear all IRQs (Opcode 0x0114)
    uint8_t clrIrq[6] = {0x01, 0x14, 0xFF, 0xFF, 0xFF, 0xFF};
    sendCommand(clrIrq, 6);

    // Configure GPIO 38 as input with pullup (as specified in Waveshare driver DEV_GPIO_INT)
    gpio_config_t irq_conf = {};
    irq_conf.intr_type = GPIO_INTR_POSEDGE;
    irq_conf.mode = GPIO_MODE_INPUT;
    irq_conf.pin_bit_mask = (1ULL << _pins.irqPin);
    irq_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
    irq_conf.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&irq_conf);

    _initialized = true;
    ESP_LOGI(TAG, "Semtech LR1121 initialized at %.2f MHz (SF%d, BW%.0f kHz, SyncWord: 0x%02X)",
             _config.frequencyMHz, _config.spreadingFactor, _config.bandwidthKHz, _config.syncWord);
    return true;
}

bool Lr1121LoRaModem::transmitAsync(const uint8_t* buffer, size_t length) {
    if (!_initialized || length == 0 || length > 255) {
        return false;
    }
    forceStandby();

    // 1. Write packet bytes into LR1121 TX buffer (Opcode 0x0109)
    writeBuffer(0x00, buffer, length);

    // 2. Set Packet Params (Opcode 0x0210): Preamble 8, Explicit Header (0x00), Length, CRC On (0x01), Standard IQ (0x00)
    uint8_t setPktParams[8] = {
        0x02, 0x10,
        0x00, static_cast<uint8_t>(_config.preambleLength > 0 ? _config.preambleLength : 8),
        0x00,       // Explicit header
        static_cast<uint8_t>(length),
        0x01,       // CRC enabled for transmission
        0x00        // Invert IQ disabled
    };
    sendCommand(setPktParams, 8);

    // 3. Clear IRQs (Opcode 0x0114)
    uint8_t clrIrq[6] = {0x01, 0x14, 0xFF, 0xFF, 0xFF, 0xFF};
    sendCommand(clrIrq, 6);

    // 4. Trigger TX with timeout 0 (Opcode 0x020A: infinite until TxDone)
    _currentAction = Action::TX_IN_PROGRESS;
    uint8_t setTx[5] = {0x02, 0x0A, 0x00, 0x00, 0x00};
    sendCommand(setTx, 5);
    return true;
}

void Lr1121LoRaModem::startReceive() {
    if (!_initialized) return;
    forceStandby();

    // 1. Set Packet Params (Opcode 0x0210): Max payload 255, Explicit Header, CRC Off, Standard IQ
    // In LoRa explicit header mode, the incoming header carries the CRC present flag.
    // Official Waveshare driver sets LR11XX_RADIO_LORA_CRC_OFF (0x00) for RX.
    uint8_t setPktParams[8] = {
        0x02, 0x10,
        0x00, static_cast<uint8_t>(_config.preambleLength > 0 ? _config.preambleLength : 8),
        0x00,       // Explicit header
        0xFF,       // Max length 255
        0x00,       // CRC off (explicit header carries CRC flag)
        0x00        // Standard IQ
    };
    sendCommand(setPktParams, 8);

    // 2. Clear RX buffer pointer (Opcode 0x010B)
    uint8_t clrRxBuf[2] = {0x01, 0x0B};
    sendCommand(clrRxBuf, 2);

    // 3. Re-arm IRQ on DIO9 (GPIO 38): TxDone, RxDone, HeaderErr, CrcErr, Timeout (0x000004CC)
    uint8_t setIrq[10] = {
        0x01, 0x13,
        0x00, 0x00, 0x04, 0xCC,
        0x00, 0x00, 0x00, 0x00
    };
    sendCommand(setIrq, 10);

    // 4. Clear all pending IRQs (Opcode 0x0114)
    uint8_t clrIrq[6] = {0x01, 0x14, 0xFF, 0xFF, 0xFF, 0xFF};
    sendCommand(clrIrq, 6);

    // 5. Trigger continuous RX (Opcode 0x0209: timeout 0xFFFFFF = RX_CONTINUOUS)
    _currentAction = Action::RX_IN_PROGRESS;
    uint8_t setRx[5] = {0x02, 0x09, 0xFF, 0xFF, 0xFF};
    sendCommand(setRx, 5);
    ESP_LOGI(TAG, "LR1121 listening for LoRa packets (Continuous RX, Timeout=0xFFFFFF)...");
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

    // Send 6 bytes of NOP (0x00) with CS LOW to read Stat1, Stat2, Irq3, Irq2, Irq1, Irq0
    waitOnBusy();
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 0);
    uint8_t txDummy[6] = {0};
    uint8_t rxStatus[6] = {0};
    spi_transaction_t t = {};
    t.length = 48;
    t.tx_buffer = txDummy;
    t.rx_buffer = rxStatus;
    spi_device_transmit(_spiHandle, &t);
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 1);
    waitOnBusy();

    uint32_t irq = (static_cast<uint32_t>(rxStatus[2]) << 24) |
                   (static_cast<uint32_t>(rxStatus[3]) << 16) |
                   (static_cast<uint32_t>(rxStatus[4]) << 8)  |
                   static_cast<uint32_t>(rxStatus[5]);

    if (irq == 0) {
        return;
    }

    // Clear active IRQs (Opcode 0x0114)
    uint8_t clrIrq[6] = {0x01, 0x14, rxStatus[2], rxStatus[3], rxStatus[4], rxStatus[5]};
    sendCommand(clrIrq, 6);

    ESP_LOGI(TAG, "LR1121 IRQ: 0x%08lX (Stat1: 0x%02X, Stat2: 0x%02X)",
             static_cast<unsigned long>(irq), rxStatus[0], rxStatus[1]);

    // Bit 2: TxDone
    if (irq & (1 << 2)) {
        _currentAction = Action::IDLE;
        if (_callback) {
            _callback->onTxDone();
        }
    }

    // Bit 3: RxDone
    if (irq & (1 << 3)) {
        _currentAction = Action::IDLE;

        // Query RX Buffer Status: Opcode 0x0203 (returns len, offset)
        uint8_t getRxStatus[2] = {0x02, 0x03};
        uint8_t rxBufStatus[2] = {0};
        readCommand(getRxStatus, 2, rxBufStatus, 2);
        _lastRxLength = rxBufStatus[0];
        _lastRxOffset = rxBufStatus[1];

        // Query Packet Status (RSSI and SNR): Opcode 0x0204 (returns rssi, snr, signalRssi)
        uint8_t getPktStatus[2] = {0x02, 0x04};
        uint8_t pktStatus[3] = {0};
        readCommand(getPktStatus, 2, pktStatus, 3);
        _cachedRssi = -static_cast<float>(pktStatus[0] >> 1);
        _cachedSnr  = static_cast<float>(((static_cast<int8_t>(pktStatus[1])) + 2) >> 2);

        ESP_LOGI(TAG, "RxDone: len=%u, offset=%u, RSSI=%.1f dBm, SNR=%.1f dB",
                 static_cast<unsigned>(_lastRxLength), static_cast<unsigned>(_lastRxOffset),
                 _cachedRssi, _cachedSnr);

        if (_callback) {
            _callback->onRxDone(_lastRxLength);
        }
    }

    if (irq & (1 << 7)) {
        ESP_LOGW(TAG, "LoRa CRC Error");
        if (_currentAction == Action::RX_IN_PROGRESS) {
            startReceive();
        }
    }

    if (irq & (1 << 6)) {
        ESP_LOGW(TAG, "LoRa Header Error");
        if (_currentAction == Action::RX_IN_PROGRESS) {
            startReceive();
        }
    }

    if (irq & (1 << 4)) {
        ESP_LOGI(TAG, "LoRa Preamble Detected");
    }

    if (irq & (1 << 10)) {
        ESP_LOGW(TAG, "LoRa Timeout");
        if (_currentAction == Action::RX_IN_PROGRESS) {
            startReceive();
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

void Lr1121LoRaModem::logDiagnostics() {
    if (!_initialized) return;

    waitOnBusy();
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 0);
    uint8_t txDummy[6] = {0};
    uint8_t rxStatus[6] = {0};
    spi_transaction_t t = {};
    t.length = 48;
    t.tx_buffer = txDummy;
    t.rx_buffer = rxStatus;
    spi_device_transmit(_spiHandle, &t);
    gpio_set_level(static_cast<gpio_num_t>(_pins.csPin), 1);
    waitOnBusy();

    uint8_t stat1 = rxStatus[0];
    uint8_t stat2 = rxStatus[1];
    uint8_t chipMode = (stat2 & 0x0E) >> 1; // 1=StandbyRC, 2=StandbyXOSC, 3=FS, 4=RX, 5=TX
    uint32_t irq = (static_cast<uint32_t>(rxStatus[2]) << 24) |
                   (static_cast<uint32_t>(rxStatus[3]) << 16) |
                   (static_cast<uint32_t>(rxStatus[4]) << 8)  |
                   static_cast<uint32_t>(rxStatus[5]);

    // Query Packet Type (Opcode 0x0202)
    uint8_t getPktType[2] = {0x02, 0x02};
    uint8_t pktType = 0xFF;
    readCommand(getPktType, 2, &pktType, 1);

    // Query Instantaneous RSSI (Opcode 0x0205)
    uint8_t getRssi[2] = {0x02, 0x05};
    uint8_t rawRssi = 0;
    readCommand(getRssi, 2, &rawRssi, 1);
    float instRssi = -static_cast<float>(rawRssi) / 2.0f;

    const char* modeStr = "UNKNOWN";
    if (chipMode == 0) modeStr = "SLEEP";
    else if (chipMode == 1) modeStr = "STDBY_RC";
    else if (chipMode == 2) modeStr = "STDBY_XOSC";
    else if (chipMode == 3) modeStr = "FS";
    else if (chipMode == 4) modeStr = "RX";
    else if (chipMode == 5) modeStr = "TX";

    ESP_LOGI(TAG, "[LR1121 Diag] Mode: %s (%d), PktType: %s (0x%02X), Stat1: 0x%02X, IRQ: 0x%08lX, InstRSSI: %.1f dBm",
             modeStr, chipMode, (pktType == 2 ? "LoRa" : (pktType == 1 ? "GFSK" : "NONE")),
             pktType, stat1, static_cast<unsigned long>(irq), instRssi);

}

bool Lr1121LoRaModem::reconfigure(float freqMHz, uint8_t sf, float bwKHz, uint8_t cr) {
    setStandby(0x01);
    if (freqMHz > 0 && freqMHz != _config.frequencyMHz) {
        _config.frequencyMHz = freqMHz;
        uint32_t freqHz = static_cast<uint32_t>(freqMHz * 1000000.0f);
        uint8_t setFreq[6] = {
            0x02, 0x0B,
            static_cast<uint8_t>((freqHz >> 24) & 0xFF),
            static_cast<uint8_t>((freqHz >> 16) & 0xFF),
            static_cast<uint8_t>((freqHz >> 8) & 0xFF),
            static_cast<uint8_t>(freqHz & 0xFF)
        };
        sendCommand(setFreq, 6);
    }
    bool modChanged = false;
    if (sf >= 6 && sf <= 12 && sf != _config.spreadingFactor) {
        _config.spreadingFactor = sf;
        modChanged = true;
    }
    if (bwKHz > 0 && bwKHz != _config.bandwidthKHz) {
        _config.bandwidthKHz = bwKHz;
        modChanged = true;
    }
    if (cr >= 5 && cr <= 8 && cr != _config.codingRate) {
        _config.codingRate = cr;
        modChanged = true;
    }
    if (modChanged) {
        uint8_t bwParam = 0x05; // 250 kHz
        if (_config.bandwidthKHz <= 62.5f) bwParam = 0x03;
        else if (_config.bandwidthKHz <= 125.0f) bwParam = 0x04;
        else if (_config.bandwidthKHz <= 250.0f) bwParam = 0x05;
        else bwParam = 0x06; // 500 kHz

        uint8_t crParam = 0x01; // CR 4/5
        if (_config.codingRate == 6) crParam = 0x02;
        else if (_config.codingRate == 7) crParam = 0x03;
        else if (_config.codingRate >= 8) crParam = 0x04;

        uint8_t ldroParam = (_config.spreadingFactor >= 11) ? 0x01 : 0x00;

        uint8_t setModParams[6] = {
            0x02, 0x0F,
            _config.spreadingFactor,
            bwParam,
            crParam,
            ldroParam
        };
        sendCommand(setModParams, 6);
    }
    return true;
}

bool Lr1121LoRaModem::isChannelClear() {
    uint8_t getRssi[2] = {0x02, 0x05};
    uint8_t rawRssi = 0;
    readCommand(getRssi, 2, &rawRssi, 1);
    float instRssi = -static_cast<float>(rawRssi) / 2.0f;
    return (instRssi < -95.0f);
}

} // namespace lora
} // namespace muon

#endif // ESP_PLATFORM || CONFIG_TOOLCHAIN_ESP_IDF
