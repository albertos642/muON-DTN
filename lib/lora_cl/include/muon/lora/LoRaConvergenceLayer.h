/**
 * @file LoRaConvergenceLayer.h
 * @brief LoRa Convergence Layer implementing segmentation, Block-ACK, and reassembly.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_LORA_CONVERGENCE_LAYER_H
#define MUON_LORA_CONVERGENCE_LAYER_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include <muon/clm/IConvergenceLayer.h>
#include <muon/bpa/MuonEvents.h>
#include <ggg/system/SystemBus.h>
#include <ggg/hal/IStorage.h>

#include "LoRaFraming.h"
#include "ILoRaModem.h"
#include "LoRaDutyCycleTokenBucket.h"

namespace muon {
namespace lora {

typedef uint32_t (*LoRaTimeProviderFn)();

struct NodeModulationProfile {
    uint32_t destNode;
    float    freqMHz;
    uint8_t  sf;
    float    bwKHz;
    uint8_t  cr;
};

struct LoRaPeerAddrEntry {
    uint32_t nodeNbr;
    uint16_t loraAddr;
    bool     active;
};

class LoRaConvergenceLayer : public clm::IConvergenceLayer, public IModemCallback {
public:
    enum class TxState {
        IDLE,
        SENDING_SEGMENT,
        WAIT_ACK
    };

    enum class RxState {
        IDLE,
        RECEIVING
    };

private:
    uint8_t _linkId;
    ILoRaModem* _modem;
    ggg::hal::IStorage* _storage;
    LoRaConfig _config;
    LoRaDutyCycleTokenBucket _tokenBucket;
    bool _dutyCycleEnabled;

    uint32_t _reassemblyTimeoutMs;
    uint32_t _ackTimeoutMs;

    LoRaTimeProviderFn _timeProvider;
    uint32_t _internalTickMs;

    // Buffer space (Modem MTU up to 255)
    uint8_t _txBuffer[255];
    uint8_t _rxBuffer[255];

    // Session generator
    uint8_t _sessionSeq;

    // TX state machine
    TxState _txState;
    ggg::hal::StorageHandle_t _txBundleHandle;
    size_t _txTotalBytes;
    uint16_t _txTotalSegments;
    uint16_t _txCurrentSegment;
    uint8_t _txQos;
    uint8_t _txSessionId;
    uint32_t _txDestNode;
    uint32_t _txAckStartTimeMs;
    uint32_t _txSegmentStartTimeMs;
    uint8_t  _lastRejectReason;
    uint16_t _lastRejectWaitSec;

    // LoRaCLv2 Physical Addressing
    uint16_t _localLoRaAddr;
    static constexpr size_t MAX_PEER_ADDRS = 8;
    LoRaPeerAddrEntry _peerAddrs[MAX_PEER_ADDRS];
    size_t _peerAddrCount;

    // Modulation Profile Table (Orthogonal channels)
    static constexpr size_t MAX_MOD_PROFILES = 4;
    NodeModulationProfile _modProfiles[MAX_MOD_PROFILES];
    size_t _modProfilesCount;
    bool   _isReconfigured;

    // RX state machine
    RxState _rxState;
    ggg::hal::StorageHandle_t _rxBundleHandle;
    uint8_t _rxSessionId;
    uint8_t _rxServiceClass;
    uint16_t _rxTotalSegments;
    uint16_t _rxSegmentsReceivedCount;
    uint32_t _rxStartTimeMs;
    uint32_t _rxSegmentBitmask[8]; // 256 bits for segment tracking

    // Pending control frame flag (e.g. ACK/REFUSE in transmission)
    bool     _sendingControlFrame;
    uint32_t _controlFrameStartTimeMs;
    uint8_t  _ctrlBuffer[6];
    ggg::hal::StorageHandle_t _pendingRxBundleHandle;

    // ACK Backoff / Jitter to prevent packet collision
    bool     _pendingAck;
    uint8_t  _pendingAckSession;
    uint32_t _pendingAckDeadlineMs;
    uint32_t _ackBackoffMinMs;
    uint32_t _ackBackoffMaxMs;

    int16_t  _lastRssi;
    int8_t   _lastSnr;

    uint32_t getNowMs();
    void sendNextSegment();
    void sendControlFrameNow(uint8_t type, uint8_t sc, uint8_t sessionId, uint8_t reasonCode = 0);
    void sendAck(uint8_t sessionId);
    void sendRefuse(uint8_t sessionId, uint8_t reasonCode, uint8_t sc);
    void sendReject(uint8_t sessionId, uint8_t reasonCode);

public:
    LoRaConvergenceLayer(uint8_t linkId,
                         ILoRaModem* modem,
                         ggg::hal::IStorage* storage,
                         const LoRaConfig& config,
                         bool dutyCycleEnabled = true,
                         uint32_t reassemblyTimeoutMs = 5000,
                         uint32_t ackTimeoutMs = 3000);

    bool begin();

    void setLocalAddress(uint16_t addr) { _localLoRaAddr = addr; }
    uint16_t getLocalAddress() const { return _localLoRaAddr; }
    bool addPeerAddress(uint32_t nodeNbr, uint16_t loraAddr);
    uint16_t resolvePeerAddress(uint32_t destNode) const;

    bool addModulationProfile(uint32_t destNode, float freqMHz, uint8_t sf, float bwKHz, uint8_t cr);
    const NodeModulationProfile* findModulationProfile(uint32_t destNode) const;
    void setAckBackoffRange(uint32_t minMs, uint32_t maxMs) {
        _ackBackoffMinMs = minMs;
        _ackBackoffMaxMs = maxMs;
    }

    void setTimeProvider(LoRaTimeProviderFn fn) {
        _timeProvider = fn;
    }

    void setDutyCycleEnabled(bool enabled) {
        _dutyCycleEnabled = enabled;
    }

    LoRaDutyCycleTokenBucket& getTokenBucket() {
        return _tokenBucket;
    }

    TxState getTxState() const { return _txState; }
    RxState getRxState() const { return _rxState; }
    int16_t getLastRssi() const { return _lastRssi; }
    int8_t  getLastSnr() const { return _lastSnr; }

    // IConvergenceLayer interface
    uint8_t getLinkId() const override;
    bool transmitBundle(ggg::hal::StorageHandle_t bundleHandle, uint8_t qos, uint32_t destNode = 0) override;
    uint8_t getLastTxRejectReason() const override { return _lastRejectReason; }
    uint16_t getLastTxRejectWaitSec() const override { return _lastRejectWaitSec; }
    void tick() override;

    // IModemCallback interface
    void onTxDone() override;
    void onRxDone(size_t length) override;
};

} // namespace lora
} // namespace muon

#endif // MUON_LORA_CONVERGENCE_LAYER_H
