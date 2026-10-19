/**
 * @file MtcpDialect.h
 * @brief Minimal TCP Convergence Layer (draft-ietf-dtn-mtcpcl / ud3tn / STCP) dialect.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_TCPCL_MTCP_DIALECT_H
#define MUON_TCPCL_MTCP_DIALECT_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include <muon/tcpcl/ITcpDialect.h>
#include <muon/tcpcl/TcpclFraming.h>

namespace muon {
namespace tcpcl {

/**
 * @brief Dialect implementation for Minimal TCP (mTCPCL) and Simple TCP (STCP).
 * Framing: [Length: 32-bit BE (4 octets)] + [Bundle Payload: Length octets]
 * Keepalive: Length == 0 (0x00000000)
 */
class MtcpDialect : public ITcpDialect {
public:
    enum class State : uint8_t {
        CLOSED,
        ESTABLISHED,
        ENDING,
        TERMINATED
    };

    static constexpr uint16_t DEFAULT_KEEPALIVE_SEC = 30;

private:
    State _state;
    bool _isStcp; // true for STCP mode, false for mTCPCL

    uint16_t _keepaliveSec;
    uint32_t _lastTxTimeMs;
    uint32_t _lastRxTimeMs;

    // Outgoing transfer state
    bool _txActive;
    ggg::hal::StorageHandle_t _txBundleHandle;
    size_t _txBundleSize;
    size_t _txOffset;
    bool _headerSent;

    // Incoming RX state
    enum class RxPhase : uint8_t {
        LENGTH_PREFIX,
        BUNDLE_PAYLOAD
    };

    RxPhase _rxPhase;
    uint8_t _lenBuf[4];
    size_t _lenBufAccumulated;
    uint32_t _expectedPayloadLen;
    size_t _payloadAccumulated;

    ggg::hal::StorageHandle_t _rxBundleHandle;
    bool _storageWriteActive;

public:
    MtcpDialect(bool isStcp = false, uint16_t keepaliveSec = DEFAULT_KEEPALIVE_SEC);

    TcpDialectType getType() const override {
        return _isStcp ? TcpDialectType::STCP : TcpDialectType::MTCP;
    }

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
};

} // namespace tcpcl
} // namespace muon

#endif // MUON_TCPCL_MTCP_DIALECT_H
