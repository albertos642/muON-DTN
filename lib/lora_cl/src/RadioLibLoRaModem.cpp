/**
 * @file RadioLibLoRaModem.cpp
 * @brief Hardware driver implementation wrapping RadioLib transceiver routines.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include "muon/lora/RadioLibLoRaModem.h"

#if defined(ARDUINO)
#include "muon/lora/LoRaDutyCycleTokenBucket.h"
#include "muon/common/Logger.h"

extern "C" {
__attribute__((weak)) void gggSpiLock() {}
__attribute__((weak)) void gggSpiUnlock() {}
}

namespace muon {
namespace lora {

RadioLibLoRaModem::RadioLibLoRaModem(uint32_t csPin, uint32_t dio0Pin, uint32_t resetPin, uint32_t dio1Pin)
    : _module(csPin, dio0Pin, resetPin, dio1Pin),
      _radio(&_module),
      _callback(nullptr),
      _currentAction(Action::IDLE),
      _lastConfig{},
      _cachedRssi(-120.0f),
      _cachedSnr(0.0f) {}

bool RadioLibLoRaModem::begin(const LoRaConfig& config, IModemCallback* callback) {
    _callback = callback;
    _lastConfig = config;

    gggSpiLock();
    int state = _radio.begin(
        config.frequencyMHz,
        config.bandwidthKHz,
        config.spreadingFactor,
        config.codingRate,
        config.syncWord > 0 ? config.syncWord : 0x12,
        config.txPowerDbm,
        config.preambleLength > 0 ? config.preambleLength : 8,
        0
    );

    if (state != RADIOLIB_ERR_NONE) {
        gggSpiUnlock();
        return false;
    }

    _radio.setCrcFiltering(true);
    gggSpiUnlock();
    return true;
}

bool RadioLibLoRaModem::transmitAsync(const uint8_t* buffer, size_t length) {
    if (length > getMTU()) {
        return false;
    }

    MUON_LOG_STR("[Radio] SX1276 startTransmit: len=");
    MUON_LOG_U32(length);
    MUON_LOG_STR(" B, freq=");
    MUON_LOG_FLOAT(_lastConfig.frequencyMHz, 1);
    MUON_LOG_STR(" MHz, SF=");
    MUON_LOG_U32(_lastConfig.spreadingFactor);
    MUON_LOG_LN("");

    gggSpiLock();
    _radio.standby();
    _radio.finishTransmit();

    _currentAction = Action::TX_IN_PROGRESS;
    int state = _radio.startTransmit(const_cast<uint8_t*>(buffer), length);
    if (state != RADIOLIB_ERR_NONE) {
        MUON_LOG_STR("[Radio] ERROR: startTransmit failed, state=");
        MUON_LOG_I32(state);
        MUON_LOG_LN("");
        _currentAction = Action::IDLE;
        gggSpiUnlock();
        return false;
    }
    gggSpiUnlock();

    return true;
}

void RadioLibLoRaModem::startReceive() {
    gggSpiLock();
    _currentAction = Action::RX_IN_PROGRESS;
    _radio.startReceive();
    gggSpiUnlock();
}

void RadioLibLoRaModem::forceStandby() {
    gggSpiLock();
    _currentAction = Action::IDLE;
    _radio.standby();
    _radio.finishTransmit();
    gggSpiUnlock();
}

size_t RadioLibLoRaModem::receive(uint8_t* buffer, size_t maxLength) {
    gggSpiLock();
    size_t length = _radio.getPacketLength();
    if (length == 0 || length > maxLength) {
        gggSpiUnlock();
        return 0;
    }

    // Cache packet signal metrics immediately while modem is in RX/Standby
    _cachedRssi = _radio.getRSSI();
    _cachedSnr = _radio.getSNR();

    int state = _radio.readData(buffer, length);
    gggSpiUnlock();
    if (state == RADIOLIB_ERR_NONE) {
        return length;
    }
    return 0;
}

void RadioLibLoRaModem::handleInterrupt() {
    if (_callback == nullptr) {
        return;
    }

    if (_currentAction == Action::TX_IN_PROGRESS) {
        gggSpiLock();
        _currentAction = Action::IDLE;
        _radio.finishTransmit();
        gggSpiUnlock();
        MUON_LOG_LN("[Radio] SX1276 DIO0 IRQ: TxDone (finishTransmit completed)");
        _callback->onTxDone();
    } else {
        gggSpiLock();
        size_t len = _radio.getPacketLength();
        if (len > 0) {
            _currentAction = Action::IDLE;
            gggSpiUnlock();
            MUON_LOG_STR("[Radio] SX1276 DIO0 IRQ: RxDone, packet len=");
            MUON_LOG_U32(len);
            MUON_LOG_LN(" B");
            _callback->onRxDone(len);
        } else {
            // Spurious IRQ or 0-length packet: re-arm RX immediately so modem is never stranded in IDLE!
            if (_currentAction != Action::TX_IN_PROGRESS) {
                _currentAction = Action::RX_IN_PROGRESS;
                _radio.startReceive();
            }
            gggSpiUnlock();
        }
    }
}

uint32_t RadioLibLoRaModem::getTimeOnAirMs(size_t packetLength) const {
    size_t toaUs = _radio.getTimeOnAir(packetLength);
    if (toaUs > 0) {
        return (uint32_t)((toaUs + 999) / 1000);
    }
    return LoRaDutyCycleTokenBucket::calculateAnalyticalToAMs(_lastConfig, packetLength);
}

bool RadioLibLoRaModem::reconfigure(float freqMHz, uint8_t sf, float bwKHz, uint8_t cr) {
    gggSpiLock();
    _radio.standby();
    if (freqMHz > 0 && freqMHz != _lastConfig.frequencyMHz) {
        _radio.setFrequency(freqMHz);
        _lastConfig.frequencyMHz = freqMHz;
    }
    if (sf >= 6 && sf <= 12 && sf != _lastConfig.spreadingFactor) {
        _radio.setSpreadingFactor(sf);
        _lastConfig.spreadingFactor = sf;
    }
    if (bwKHz > 0 && bwKHz != _lastConfig.bandwidthKHz) {
        _radio.setBandwidth(bwKHz);
        _lastConfig.bandwidthKHz = bwKHz;
    }
    if (cr >= 5 && cr <= 8 && cr != _lastConfig.codingRate) {
        _radio.setCodingRate(cr);
        _lastConfig.codingRate = cr;
    }
    gggSpiUnlock();
    return true;
}

bool RadioLibLoRaModem::isChannelClear() {
    gggSpiLock();
    _radio.standby();
    int16_t state = _radio.scanChannel();
    gggSpiUnlock();
    return (state == RADIOLIB_CHANNEL_FREE);
}

} // namespace lora
} // namespace muon

#endif // ARDUINO || !TARGET_NATIVE
