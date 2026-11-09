/**
 * @file TcpclV3Dialect.h
 * @brief TCPCLv3 (IETF RFC 7242) dialect implementation.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_TCPCL_TCPCL_V3_DIALECT_H
#define MUON_TCPCL_TCPCL_V3_DIALECT_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include <muon/tcpcl/ITcpDialect.h>
#include <muon/tcpcl/TcpclFraming.h>

namespace muon {
namespace tcpcl {

/**
 * @brief Dialect implementation for TCPCLv3 (RFC 7242).
 * Fully streaming, zero-malloc, compatible with ud3tn, DTNME, and ibrdtn.
 */
class TcpclV3Dialect : public ITcpDialect {
public:
    enum class State : uint8_t {
        CLOSED,
        WAIT_CONTACT_HDR,
        ESTABLISHED,
        ENDING,
        TERMINATED
    };

    static constexpr size_t DEFAULT_SEGMENT_MRU = 2048;
    static constexpr uint16_t DEFAULT_KEEPALIVE_SEC = 30;

private:
    State _state;
    bool _isActiveRole;

    char _localNodeId[32];
    char _peerNodeId[32];

    uint16_t _keepaliveSec;
    uint32_t _lastTxTimeMs;
    uint32_t _lastRxTimeMs;

    // Outgoing transfer state
    bool _txActive;
    ggg::hal::StorageHandle_t _txBundleHandle;
    size_t _txBundleSize;
    size_t _txOffset;

    // Incoming RX accumulator and FSM
    enum class RxPhase : uint8_t {
        CONTACT_MAGIC,
        CONTACT_VERSION,
        CONTACT_FLAGS,
        CONTACT_KEEPALIVE,
        CONTACT_EID_LEN,
        CONTACT_EID_STR,
        MSG_HEADER,
        MSG_SDNV_LEN,
        DATA_PAYLOAD,
        ACK_SDNV_LEN,
        SHUTDOWN_REASON
    };

    RxPhase _rxPhase;
    uint8_t _rxHeaderByte;
    uint8_t _rxFlags;
    uint16_t _peerKeepalive;
    uint64_t _rxExpectedLen;
    size_t _rxAccumulated;

    // SDNV decode buffer
    uint8_t _sdnvBuf[10];
    size_t _sdnvBufLen;

    // Stream-to-storage active writing
    bool _storageWriteActive;
    ggg::hal::StorageHandle_t _rxBundleHandle;

public:
    TcpclV3Dialect(const char* localNodeId = "ipn:0.0",
                   uint16_t keepaliveSec = DEFAULT_KEEPALIVE_SEC);

    TcpDialectType getType() const override { return TcpDialectType::TCPCL_V3; }

    void reset() override;

    void onConnected(bool isActive, uint8_t* txBuf, size_t maxTxLen, size_t& txLen) override;

    bool processRxBytes(const uint8_t* rxData,
                        size_t rxLen,
                        ggg::hal::IStorage* storage,
                        uint8_t* txBuf,
                        size_t maxTxLen,
                        size_t& txLen,
                        ggg::hal::StorageHandle_t& completedBundle) override;

    bool startBundleTransfer(ggg::hal::IStorage* storage,
                             ggg::hal::StorageHandle_t handle) override;

    bool getNextSegment(ggg::hal::IStorage* storage,
                        uint8_t* txBuf,
                        size_t maxTxLen,
                        size_t& segmentLen,
                        bool& isLastSegment) override;

    void checkKeepalive(uint32_t nowMs, uint8_t* txBuf, size_t maxTxLen, size_t& txLen) override;

    void terminate(SessTermReason reason, uint8_t* txBuf, size_t maxTxLen, size_t& txLen) override;

    bool isEstablished() const override { return _state == State::ESTABLISHED; }
    bool isEnding() const override { return _state == State::ENDING; }
    bool isClosed() const override { return _state == State::CLOSED || _state == State::TERMINATED; }
    bool isTransferInProgress() const override { return _txActive; }

    const char* getPeerNodeId() const { return _peerNodeId; }
};

} // namespace tcpcl
} // namespace muon

#endif // MUON_TCPCL_TCPCL_V3_DIALECT_H
