/**
 * @file TcpclV4Dialect.h
 * @brief TCPCLv4 (IETF RFC 9174) dialect implementation.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_TCPCL_TCPCL_V4_DIALECT_H
#define MUON_TCPCL_TCPCL_V4_DIALECT_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include <muon/tcpcl/ITcpDialect.h>
#include <muon/tcpcl/TcpclFraming.h>

namespace muon {
namespace tcpcl {

/**
 * @brief Dialect implementation for TCPCLv4 (RFC 9174).
 * Fully streaming, zero-malloc, supports both active and passive roles.
 */
class TcpclV4Dialect : public ITcpDialect {
public:
    enum class State : uint8_t {
        CLOSED,
        WAIT_CONTACT_HDR,
        WAIT_SESS_INIT,
        ESTABLISHED,
        ENDING,
        TERMINATED
    };

    static constexpr size_t DEFAULT_SEGMENT_MRU = 2048;
    static constexpr size_t DEFAULT_TRANSFER_MRU = 65536;
    static constexpr uint16_t DEFAULT_KEEPALIVE_SEC = 30;

private:
    State _state;
    bool _isActiveRole;

    char _localNodeId[32];
    char _peerNodeId[32];

    uint16_t _localKeepaliveSec;
    uint16_t _peerKeepaliveSec;
    uint16_t _negotiatedKeepaliveSec;

    uint64_t _localSegmentMru;
    uint64_t _peerSegmentMru;
    uint64_t _localTransferMru;
    uint64_t _peerTransferMru;

    uint32_t _lastTxTimeMs;
    uint32_t _lastRxTimeMs;

    // Outgoing transfer state
    bool _txActive;
    ggg::hal::StorageHandle_t _txBundleHandle;
    uint64_t _txTransferId;
    size_t _txBundleSize;
    size_t _txOffset;

    // Incoming RX accumulator and FSM
    enum class RxPhase : uint8_t {
        CONTACT_HDR,
        MSG_TYPE,
        SESS_INIT_FIXED,
        SESS_INIT_NODE_ID,
        SESS_INIT_EXT,
        XFER_SEG_FIXED,
        XFER_SEG_EXT,
        XFER_SEG_PAYLOAD,
        XFER_ACK,
        XFER_REFUSE,
        SESS_TERM,
        MSG_REJECT
    };

    RxPhase _rxPhase;
    uint8_t _accumBuf[64];
    size_t _accumLen;
    size_t _neededLen;

    // Current incoming segment state
    uint8_t _rxSegFlags;
    uint64_t _rxSegTransferId;
    uint64_t _rxSegDataLen;
    uint64_t _rxSegBytesRemaining;
    uint64_t _rxTotalBytesAcked;
    ggg::hal::StorageHandle_t _rxStorageHandle;

    bool feedAccumulator(const uint8_t*& src, size_t& srcLen, size_t targetLen);
    void buildSessInitMsg(uint8_t* txBuf, size_t maxTxLen, size_t& txLen);

public:
    TcpclV4Dialect(const char* localNodeId = "ipn:2.0",
                   uint16_t keepaliveSec = DEFAULT_KEEPALIVE_SEC,
                   uint64_t segmentMru = DEFAULT_SEGMENT_MRU,
                   uint64_t transferMru = DEFAULT_TRANSFER_MRU);

    TcpDialectType getType() const override {
        return TcpDialectType::TCPCL_V4;
    }

    void setLocalNodeId(const char* nodeId);
    void setLocalParameters(uint16_t keepaliveSec, uint64_t segmentMru, uint64_t transferMru);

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

    State getState() const { return _state; }
    const char* getPeerNodeId() const { return _peerNodeId; }
    uint64_t getPeerSegmentMru() const { return _peerSegmentMru; }
    uint16_t getNegotiatedKeepalive() const { return _negotiatedKeepaliveSec; }
};

} // namespace tcpcl
} // namespace muon

#endif // MUON_TCPCL_TCPCL_V4_DIALECT_H
